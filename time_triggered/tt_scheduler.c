#include "tt_scheduler.h"
#include "tt_config.h"
#include "tt_error_handling.h"
#include "tt_trace.h"

#include "FreeRTOS.h"
#include "projdefs.h"
#include "task.h"

#include <string.h>

/* =========================
 *  Trace hooks (keep your module if you have it)
 * ========================= */
__attribute__((weak)) void TT_TraceLog(TT_TraceEventType ev, uint16_t task_id, uint16_t info)
{
    (void)ev;
    (void)task_id;
    (void)info;
}

__attribute__((weak)) void TT_TraceLogFromISR(TT_TraceEventType ev, uint16_t task_id, uint16_t info)
{
    (void)ev;
    (void)task_id;
    (void)info;
}

/* Optional sink registration/drain hooks are weak so scheduler can build
 * even when the trace module is not linked yet. */
__attribute__((weak)) void TT_TraceSetSink(TT_TraceSinkFn sink_fn, void *context)
{
    (void)sink_fn;
    (void)context;
}

__attribute__((weak)) void vTT_TraceDrainTask(void *arg)
{
    (void)arg;

    for (;;)
    {
        vTaskDelay(1u);
    }
}

/* Users can override this hook to print/forward trace records. */
__attribute__((weak)) void vTT_TraceEmit(const TT_TraceEvent *event)
{
    (void)event;
}

/* =========================
 *  Internal types
 * ========================= */
typedef enum
{
    RT_INACTIVE = 0,
    RT_RUNNING,
    RT_DONE,
    RT_KILLED
} TT_RunState;

typedef struct
{
    TaskHandle_t handle;
    TT_RunState state;

    TickType_t start_tick; /* cached from cfg.start_us */
    TickType_t end_tick;   /* cached from cfg.end_us   */
} TT_TaskRt;

typedef struct
{
    uint8_t count;
    uint8_t task_idx[TT_MAX_HRT_PER_SUBFRAME];
} TT_SubframeHrtList;

typedef struct
{
    TT_SubframeHrtList hrt[TT_SUBFRAME_COUNT];
} TT_TimelineTable;

typedef struct
{
    uint8_t next_hrt_pos[TT_SUBFRAME_COUNT];
} TT_FrameCursor;

typedef struct
{
    uint8_t count;
    uint8_t task_idx[TT_MAX_SRT];
    uint8_t srt_pos;
} TT_SrtRing;

typedef struct
{
    const TT_TaskCfg *cfg;
    TT_TaskRt *rt;
    uint16_t task_count;

    TT_TimelineTable table;
    TT_FrameCursor cursor;
    TT_SrtRing srt;

    TickType_t major_start_tick;

    int16_t running_task_idx; /* -1 if none */
    uint8_t idle;
    uint8_t configured;
} TT_Scheduler;

/* =========================
 *  Static scheduler state
 * ========================= */
static TT_Scheduler tt;
static TT_TaskRt tt_rt[TT_MAX_TASKS];
static StaticTask_t tt_task_tcbs[TT_MAX_TASKS];
static StackType_t tt_task_stacks[TT_MAX_TASKS][TT_TASK_STACK_WORDS];

/* Pending terminations bitset (set in ISR, executed by cleanup task) */
static volatile uint32_t tt_kill_mask[(TT_MAX_TASKS + 31u) / 32u];

/* <<< NEW: cleanup task objects (static) */
static StaticTask_t tt_cleanup_tcb;
static StackType_t tt_cleanup_stack[TT_CLEANUP_TASK_STACK_WORDS];
static TaskHandle_t tt_cleanup_handle = NULL;

/* Trace drain task objects (static for deterministic allocation). */
static StaticTask_t tt_trace_drain_tcb;
static StackType_t tt_trace_drain_stack[TT_TRACE_DRAIN_TASK_STACK_WORDS];
static TaskHandle_t tt_trace_drain_handle = NULL;

/* =========================
 * Helpers
 * ========================= */
static TickType_t tt_us_to_ticks(uint32_t us)
{
    uint64_t num = (uint64_t)us * (uint64_t)configTICK_RATE_HZ;
    return (TickType_t)(num / 1000000ull);
}

static TickType_t tt_major_ticks(void) { return tt_us_to_ticks(TT_MAJOR_US); }
static TickType_t tt_subframe_ticks(void) { return tt_us_to_ticks(TT_SUBFRAME_US); }

static BaseType_t tt_fail_cfg(TT_ErrorCode code, uint16_t task_id, TT_ErrorCode *out_error)
{
    if (out_error != NULL)
    {
        *out_error = code;
    }

    vTT_ErrorHook(code, task_id, xTaskGetTickCount());
    return pdFAIL;
}

static void tt_sort_subframe_list(uint8_t sf)
{
    TT_SubframeHrtList *L = &tt.table.hrt[sf];

    for (uint8_t i = 1; i < L->count; i++)
    {
        uint8_t key = L->task_idx[i];
        TickType_t key_start = tt.rt[key].start_tick;

        int j = (int)i - 1;
        while (j >= 0)
        {
            uint8_t cur = L->task_idx[j];
            if (tt.rt[cur].start_tick <= key_start)
                break;
            L->task_idx[j + 1] = cur;
            j--;
        }
        L->task_idx[j + 1] = key;
    }
}

/* Bitmask ops */
static inline void tt_kill_set(uint16_t idx) { tt_kill_mask[idx >> 5] |= (1u << (idx & 31u)); }
static inline uint8_t tt_kill_is_set(uint16_t idx)
{
    return (tt_kill_mask[idx >> 5] & (1u << (idx & 31u))) ? 1u : 0u;
}
static inline void tt_kill_clear(uint16_t idx) { tt_kill_mask[idx >> 5] &= ~(1u << (idx & 31u)); }

/* Find runtime id */
static uint16_t tt_id_from_handle(TaskHandle_t h)
{
    for (uint16_t i = 0; i < tt.task_count; i++)
    {
        if (tt.rt[i].handle == h)
            return i;
    }
    vTT_ErrorHook(TT_ERR_INVALID_HANDLE, 0u, xTaskGetTickCount());
    return 0;
}

/* advance SRT */
static inline void tt_srt_advance(void)
{
    if (tt.srt.count == 0u)
    {
        tt.srt.srt_pos = 0u;
        return;
    }
    tt.srt.srt_pos = (uint8_t)((tt.srt.srt_pos + 1u) % tt.srt.count);
}

/* Scheduler-local sink: keep scheduler independent from print transport.
 * Override vTT_TraceEmit() to choose UART/SEGGER/file output policy. */
static void prvTTTraceSink(const TT_TraceEvent *event, void *context)
{
    (void)context;
    vTT_TraceEmit(event);
}

static BaseType_t tt_spawn_task(uint16_t idx, UBaseType_t priority)
/* wrapper to create task statically using TT task type -> FreeRTOS priority mapping. */
static TaskHandle_t xTT_CreateTaskStatic(TaskFunction_t pxTaskCode,
                                         const char *const pcName,
                                         const uint32_t ulStackDepth,
                                         void *const pvParameters,
                                         TT_TaskType type,
                                         StackType_t *const puxStackBuffer,
                                         StaticTask_t *const pxTaskBuffer)
{
    UBaseType_t uxPriority;
    if (type == TT_HRT){
        uxPriority = TT_HRT_PRIORITY;
    }
    else{
        uxPriority = TT_SRT_PRIORITY;
    }

    return xTaskCreateStatic(pxTaskCode,
                             pcName,
                             ulStackDepth,
                             pvParameters,
                             uxPriority,
                             puxStackBuffer,
                             pxTaskBuffer);
}

<<<<<<< Updated upstream
=======
static BaseType_t tt_spawn_task(uint16_t idx, UBaseType_t priority)
/* wrapper to create task statically using TT task type -> FreeRTOS priority mapping. */
static TaskHandle_t xTT_CreateTaskStatic(TaskFunction_t pxTaskCode,
                                         const char *const pcName,
                                         const uint32_t ulStackDepth,
                                         void *const pvParameters,
                                         TT_TaskType type,
                                         StackType_t *const puxStackBuffer,
                                         StaticTask_t *const pxTaskBuffer)
{
    UBaseType_t uxPriority;
    if (type == TT_HRT){
        uxPriority = TT_HRT_PRIORITY;
    }
    else{
        uxPriority = TT_SRT_PRIORITY;
    }

    return xTaskCreateStatic(pxTaskCode,
                             pcName,
                             ulStackDepth,
                             pvParameters,
                             uxPriority,
                             puxStackBuffer,
                             pxTaskBuffer);
}

>>>>>>> Stashed changes
/* Spawn one TT task instance. */
static BaseType_t tt_spawn_task(uint16_t idx, TT_TaskType type)
{
    TaskHandle_t h;

    h = xTT_CreateTaskStatic(tt.cfg[idx].entry,
                             tt.cfg[idx].task_name,
                             TT_TASK_STACK_WORDS,
                             tt.cfg[idx].arg,
                             type,
                             tt_task_stacks[idx],
                             &tt_task_tcbs[idx]);
    if (h == NULL)
    {
        return pdFAIL;
    }

    tt.rt[idx].handle = h;
    return pdPASS;
}

/* =========================
 * Public API used by tasks
 * ========================= */
uint16_t vTT_GetMyId(void) { return tt_id_from_handle(xTaskGetCurrentTaskHandle()); }

uint8_t vTT_KillRequested(uint16_t id) { return tt_kill_is_set(id); }

/* <<< CHANGED: in spawn/terminate model, DONE means "job completed" and task will delete itself */
void vTT_MarkDone(uint16_t id)
{
    tt_kill_clear(id);
    tt.rt[id].state = RT_DONE;
    TT_TraceLog(TT_TRACE_TASK_END, id, 0u);
}

/* <<< CHANGED: in this model, a task ends and terminates (no parking) */
void vTT_MarkDoneAndPark(uint16_t id)
{
    vTT_MarkDone(id);
    vTaskDelete(NULL); /* task terminates */ // <<< CHANGED
}

/* =========================
 * <<< NEW: Cleanup task
 * Deletes tasks that were marked killed/done from ISR context safely.
 * ========================= */
static void vTT_CleanupTask(void *arg)
{
    (void)arg;

    for (;;)
    {
        /* Scan kill mask deterministically */
        for (uint16_t i = 0; i < tt.task_count; i++)
        {
            if (tt_kill_is_set(i))
            {
                TaskHandle_t h = tt.rt[i].handle;
                if (h != NULL)
                {
                    /* Suspend first to stop it ASAP, then delete */
                    vTaskSuspend(h);
                    vTaskDelete(h);
                }

                tt.rt[i].handle = NULL;
                tt.rt[i].state = RT_INACTIVE;
                tt_kill_clear(i);
            }
            else if (tt.rt[i].state == RT_DONE && tt.rt[i].handle != NULL)
            {
                /* If a task forgot to self-delete, cleanup it */
                vTaskDelete(tt.rt[i].handle);
                tt.rt[i].handle = NULL;
                tt.rt[i].state = RT_INACTIVE;
            }
        }

        /* Sleep to reduce overhead; tick jitter requirement still ok */
        vTaskDelay(1);
    }
}

/* =========================
 * Configure scheduler
 * ========================= */
BaseType_t xTT_ConfigureScheduler(const TT_TaskCfg *cfg, uint16_t task_count, TT_ErrorCode *out_error)
{
    uint8_t hrt_count_per_sf[TT_SUBFRAME_COUNT];

    if (out_error != NULL)
    {
        *out_error = TT_ERR_NONE;
    }

    if (cfg == NULL)
    {
        return tt_fail_cfg(TT_ERR_CFG_NULL, 0u, out_error);
    }

    if ((task_count == 0u) || (task_count > TT_MAX_TASKS))
    {
        return tt_fail_cfg(TT_ERR_CFG_TASK_COUNT, 0u, out_error);
    }

    memset(hrt_count_per_sf, 0, sizeof(hrt_count_per_sf));

    for (uint16_t i = 0u; i < task_count; i++)
    {
        if (cfg[i].type == TT_HRT)
        {
            if (cfg[i].subframe_id >= TT_SUBFRAME_COUNT)
            {
                return tt_fail_cfg(TT_ERR_CFG_SUBFRAME_ID, i, out_error);
            }

            if (cfg[i].end_us <= cfg[i].start_us)
            {
                return tt_fail_cfg(TT_ERR_CFG_TIME_ORDER, i, out_error);
            }

            if (cfg[i].end_us > TT_MAJOR_US)
            {
                return tt_fail_cfg(TT_ERR_CFG_TIME_BOUNDS, i, out_error);
            }

            hrt_count_per_sf[cfg[i].subframe_id]++;
            if (hrt_count_per_sf[cfg[i].subframe_id] > TT_MAX_HRT_PER_SUBFRAME)
            {
                return tt_fail_cfg(TT_ERR_CFG_TOO_MANY_HRT_IN_SUBFRAME, i, out_error);
            }
        }
    }

    memset(&tt, 0, sizeof(tt));
    memset(tt_rt, 0, sizeof(tt_rt));
    memset((void *)tt_kill_mask, 0, sizeof(tt_kill_mask));

    tt.cfg = cfg;
    tt.rt = tt_rt;
    tt.task_count = task_count;
    tt.running_task_idx = -1;
    tt.idle = 1u;

    for (uint16_t i = 0; i < task_count; i++)
    {
        tt.rt[i].handle = NULL;
        tt.rt[i].state = RT_INACTIVE;

        tt.rt[i].start_tick = tt_us_to_ticks(cfg[i].start_us);
        tt.rt[i].end_tick = tt_us_to_ticks(cfg[i].end_us);

        if (cfg[i].type == TT_HRT)
        {
            TT_SubframeHrtList *L = &tt.table.hrt[cfg[i].subframe_id];
            L->task_idx[L->count++] = (uint8_t)i;
        }
        else
        {
            if (tt.srt.count >= TT_MAX_SRT)
            {
                return tt_fail_cfg(TT_ERR_CFG_TOO_MANY_SRT, i, out_error);
            }
            tt.srt.task_idx[tt.srt.count++] = (uint8_t)i;
        }
    }

    for (uint8_t sf = 0; sf < TT_SUBFRAME_COUNT; sf++)
    {
        if (tt.table.hrt[sf].count > 1u)
            tt_sort_subframe_list(sf);
        tt.cursor.next_hrt_pos[sf] = 0u;
    }

    tt.srt.srt_pos = 0u;
    tt.configured = 1u;
    return pdPASS;
}

void vTT_ConfigureScheduler(const TT_TaskCfg *cfg, uint16_t task_count)
{
    (void)xTT_ConfigureScheduler(cfg, task_count, NULL);
}

/* =========================
 * Start TT environment
 * ========================= */
void vTT_Start(void)
{
    if (tt.configured == 0u)
    {
        vTT_ErrorHook(TT_ERR_RT_NOT_CONFIGURED, 0u, xTaskGetTickCount());
        return;
    }

    /* <<< NEW: create cleanup task once */
    if (tt_cleanup_handle == NULL)
    {
        tt_cleanup_handle =
            xTaskCreateStatic(vTT_CleanupTask, "TT_CLEAN", TT_CLEANUP_TASK_STACK_WORDS, NULL,
                              TT_CLEANUP_PRIORITY, tt_cleanup_stack, &tt_cleanup_tcb);
        configASSERT(tt_cleanup_handle != NULL);
    }

    /* Create trace drain task once.
     * The scheduler writes events into an in-memory ring; this task drains
     * the ring periodically and forwards records via vTT_TraceEmit(). */
    if (tt_trace_drain_handle == NULL)
    {
        TT_TraceSetSink(prvTTTraceSink, NULL);

        tt_trace_drain_handle =
            xTaskCreateStatic(vTT_TraceDrainTask, "TT_TRACE", TT_TRACE_DRAIN_TASK_STACK_WORDS,
                              NULL, TT_TRACE_DRAIN_PRIORITY, tt_trace_drain_stack,
                              &tt_trace_drain_tcb);
        configASSERT(tt_trace_drain_handle != NULL);
    }

    /* Initialize timeline */
    tt.major_start_tick = xTaskGetTickCount();
    tt.running_task_idx = -1;
    tt.idle = 1u;

    for (uint8_t sf = 0; sf < TT_SUBFRAME_COUNT; sf++)
    {
        tt.cursor.next_hrt_pos[sf] = 0u;
    }
    tt.srt.srt_pos = 0u;

    /* <<< CHANGED: DO NOT create all tasks at boot.
       In spawn/terminate model, tasks are created at their release time. */
}

/* =========================
 * Tick hook: scheduling core (ISR context)
 * ========================= */
void vTT_TickHook(void)
{
    TickType_t now = xTaskGetTickCountFromISR();

    if (tt.configured == 0u)
    {
        vTT_ErrorHook(TT_ERR_RT_NOT_CONFIGURED, 0u, now);
        return;
    }

    TickType_t dt = now - tt.major_start_tick;
    TickType_t major_len = tt_major_ticks();
    TickType_t sf_len = tt_subframe_ticks();

    if (major_len == 0u || sf_len == 0u)
    {
        vTT_ErrorHook(TT_ERR_CFG_TIME_BOUNDS, 0u, now);
        return;
    }

    /* End of major frame: reset + request termination of any running task */
    if (dt >= major_len)
    {
        tt.major_start_tick = now;

        /* kill running task at frame boundary */
        if (tt.running_task_idx >= 0)
        {
            uint16_t ridx = (uint16_t)tt.running_task_idx;
            tt_kill_set(ridx);
            tt.rt[ridx].state = RT_KILLED;
            TT_TraceLogFromISR(TT_TRACE_FORCED_TERMINATION, ridx, TT_TERM_FRAME_BOUNDARY);

            if (tt.cfg[ridx].type == TT_SRT)
                tt_srt_advance();
        }

        tt.running_task_idx = -1;

        for (uint8_t sfi = 0; sfi < TT_SUBFRAME_COUNT; sfi++)
            tt.cursor.next_hrt_pos[sfi] = 0u;

        tt.srt.srt_pos = 0u;

        if (tt.idle == 0u)
        {
            TT_TraceLogFromISR(TT_TRACE_IDLE_START, 0u, 0u);
            tt.idle = 1u;
        }

        return;
    }

    /* Compute subframe */
    uint8_t sf = (uint8_t)(dt / sf_len);
    if (sf >= TT_SUBFRAME_COUNT)
        sf = (TT_SUBFRAME_COUNT - 1u);

    /* Deadline enforcement for running HRT */
    if (tt.running_task_idx >= 0)
    {
        uint16_t ridx = (uint16_t)tt.running_task_idx;

        if (tt.cfg[ridx].type == TT_HRT)
        {
            TickType_t end_abs = tt.major_start_tick + tt.rt[ridx].end_tick;
            if ((tt.rt[ridx].state == RT_RUNNING) && (now >= end_abs))
            {
                tt_kill_set(ridx); /* delete by cleanup */
                tt.rt[ridx].state = RT_KILLED;
                TT_TraceLogFromISR(TT_TRACE_DEADLINE_MISS, ridx, (uint16_t)tt.rt[ridx].end_tick);
                TT_TraceLogFromISR(TT_TRACE_FORCED_TERMINATION, ridx, TT_TERM_DEADLINE_MISS);
                vTT_ErrorHook(TT_ERR_RT_DEADLINE_MISS, ridx, now);
                tt.running_task_idx = -1;
            }
        }

        /* If it finished, free CPU */
        if (tt.rt[ridx].state == RT_DONE)
        {
            tt.running_task_idx = -1;
            if (tt.cfg[ridx].type == TT_SRT)
                tt_srt_advance();
        }
    }

    /* Check next HRT due in this subframe */
    TT_SubframeHrtList *list = &tt.table.hrt[sf];
    uint8_t pos = tt.cursor.next_hrt_pos[sf];

    if (pos < list->count)
    {
        uint16_t idx = (uint16_t)list->task_idx[pos];
        TickType_t start_abs = tt.major_start_tick + tt.rt[idx].start_tick;

        /* If HRT due, preempt SRT */
        if (now >= start_abs && tt.running_task_idx >= 0)
        {
            uint16_t ridx = (uint16_t)tt.running_task_idx;
            if (tt.cfg[ridx].type == TT_SRT)
            {
                tt_kill_set(ridx);
                tt.rt[ridx].state = RT_KILLED;
                TT_TraceLogFromISR(TT_TRACE_FORCED_TERMINATION, ridx, TT_TERM_PREEMPTED_BY_HRT);
                tt.running_task_idx = -1;
                tt_srt_advance();
            }
        }

        /* Dispatch HRT if CPU free */
        if (now >= start_abs && tt.running_task_idx < 0)
        {
            tt.cursor.next_hrt_pos[sf] = (uint8_t)(pos + 1u);

            BaseType_t xHigherPriorityTaskWoken = pdFALSE;
            BaseType_t ok = tt_spawn_task(idx, TT_HRT);
            configASSERT(ok == pdPASS);

            tt.running_task_idx = (int16_t)idx;
            tt.rt[idx].state = RT_RUNNING;
            tt_kill_clear(idx);

            TT_TraceLogFromISR(TT_TRACE_TASK_START, idx, 0u);
            if (tt.idle != 0u)
            {
                TT_TraceLogFromISR(TT_TRACE_IDLE_END, 0u, 0u);
                tt.idle = 0u;
            }

            /* Force immediate switch if needed */
            (void)xHigherPriorityTaskWoken;
            /* In tick hook context, request a context switch after dispatch. */
            portYIELD_FROM_ISR(pdTRUE);
            return;
        }
    }

    /* Slack: spawn SRT if CPU free */
    if (tt.running_task_idx < 0 && tt.srt.count > 0u)
    {
        uint16_t idx = (uint16_t)tt.srt.task_idx[tt.srt.srt_pos];

        if (tt.rt[idx].state == RT_KILLED)
            return;

        BaseType_t ok = tt_spawn_task(idx, TT_SRT);
        configASSERT(ok == pdPASS);

        tt.running_task_idx = (int16_t)idx;
        tt.rt[idx].state = RT_RUNNING;
        tt_kill_clear(idx);

        TT_TraceLogFromISR(TT_TRACE_TASK_START, idx, 0u);
        if (tt.idle != 0u)
        {
            TT_TraceLogFromISR(TT_TRACE_IDLE_END, 0u, 0u);
            tt.idle = 0u;
        }

        portYIELD_FROM_ISR(pdTRUE);
    }
    else if (tt.running_task_idx < 0 && tt.idle == 0u)
    {
        TT_TraceLogFromISR(TT_TRACE_IDLE_START, 0u, 0u);
        tt.idle = 1u;
    }
}
