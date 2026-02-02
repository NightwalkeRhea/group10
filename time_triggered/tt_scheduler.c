#include "tt_scheduler.h"
#include "FreeRTOS.h"
#include "scheduler-log/tt_trace.h"
#include "task.h"
#include "tt_config.h"
#include "tt_tasks.h"

#include <string.h>

/* =========================
 *  Internal types (private)
 * ========================= */
typedef enum
{
    RT_INACTIVE = 0,
    RT_READY,
    RT_RUNNING,
    RT_DONE,
    RT_KILLED
} TT_RunState;

typedef struct
{
    TaskHandle_t handle;
    TT_RunState state;

    // tcb and array for each task needed for static creation //////////////////
    StaticTask_t tcb;
    StackType_t stack[TT_HRT_STACK_WORDS];

    TickType_t start_tick; /* cached from cfg.start_us */
    TickType_t end_tick;   /* cached from cfg.end_us */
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
    uint8_t current_subframe;

    int16_t running_task_idx; /* -1 if none */
    uint8_t idle;
} TT_Scheduler;

/* =========================
 *  Static scheduler state
 * ========================= */

static TT_Scheduler tt;
static TT_TaskRt tt_rt[TT_MAX_TASKS]; // array of structs for each task at run time

/* Per-task param storage (stable pointers) */
static uint16_t tt_task_param_idx[TT_MAX_TASKS];

/* Cleanup task objects (static) */
// static StaticTask_t tt_cleanup_tcb;                               // tcb storage for that task
// static StackType_t tt_cleanup_stack[TT_CLEANUP_TASK_STACK_WORDS]; // stack buffer for that task
//  static TaskHandle_t tt_cleanup_handle = NULL;                     // task handle

/* Pending deletions bitset (simple + deterministic) */
static volatile uint32_t tt_kill_mask[(TT_MAX_TASKS + 31u) / 32u];

void vTask1(void *arg);

// HELPERS

/* Convert microseconds to ticks (rounded down). */
static TickType_t tt_us_to_ticks(uint32_t us)
{
    /* ticks = us * configTICK_RATE_HZ / 1_000_000 */
    /* Use 64-bit to avoid overflow. */
    uint64_t num = (uint64_t)us * (uint64_t)configTICK_RATE_HZ;
    return (TickType_t)(num / 1000000ull);
}

/* Convert major/subframe to ticks (must be consistent) */
static TickType_t tt_major_ticks(void) { return tt_us_to_ticks(TT_MAJOR_US); }
static TickType_t tt_subframe_ticks(void) { return tt_us_to_ticks(TT_SUBFRAME_US); }

/* sort HRT slots by start tick, enforces deterministic behavior*/
static void tt_sort_subframe_list(uint8_t sf)
{
    TT_SubframeHrtList *L = &tt.table.hrt[sf];

    /* insertion sort on indices by tt.rt[idx].start_tick (small N) */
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

// safe deletion helpers
static inline void tt_kill_set(uint16_t idx)
{
    tt_kill_mask[idx >> 5] |= (1u << (idx & 31u)); // mark a task for deletion
}

static inline uint8_t tt_kill_is_set(uint16_t idx)
{
    return (tt_kill_mask[idx >> 5] & (1u << (idx & 31u)))
               ? 1u
               : 0u; // checks f task is marked, returns 1 if set, 0 if clear
}

static inline void tt_kill_clear(uint16_t idx)
{
    tt_kill_mask[idx >> 5] &= ~(1u << (idx & 31u)); // removes deletion mark
}

static uint16_t tt_id_from_handle(TaskHandle_t h)
{
    for (uint16_t i = 0; i < tt.task_count; i++)
    {
        if (tt.rt[i].handle == h)
            return i;
    }
    vTT_ErrorHook(TT_ERR_INVALID_HANDLE, 0u, xTaskGetTickCount());
    configASSERT(!"TT: handle not found");
    return 0;
}

static inline void tt_srt_advance(void)
{
    if (tt.srt.count == 0u)
    {
        tt.srt.srt_pos = 0u;
        return;
    }
    tt.srt.srt_pos = (uint8_t)((tt.srt.srt_pos + 1u) % tt.srt.count);
}

/* public API */
/* derive other tables from table defined at compile time (TT_TaskCfg) */
uint16_t vTT_GetMyId(void)
{
    TaskHandle_t me = xTaskGetCurrentTaskHandle();
    return tt_id_from_handle(me);
}

uint8_t vTT_KillRequested(uint16_t id) { return tt_kill_is_set(id); }

void vTT_MarkDone(uint16_t id)
{
    tt_kill_clear(id);         // in case a kill was pending
    tt.rt[id].state = RT_DONE; // tells tick hook CPU is free
    TT_TraceLog(TT_TRACE_TASK_END, id, 0u);
    vTaskSuspend(NULL); // suspend until next release
}

void vTT_ConfigureScheduler(const TT_TaskCfg *cfg, uint16_t task_count)
{
    configASSERT(cfg != NULL);
    configASSERT(task_count > 0);
    configASSERT(task_count <= TT_MAX_TASKS);
    configASSERT(TT_SUBFRAME_COUNT > 0);

    memset(&tt, 0, sizeof(tt));
    memset(tt_rt, 0, sizeof(tt_rt));
    memset((void *)tt_kill_mask, 0, sizeof(tt_kill_mask));

    tt.cfg = cfg;
    tt.rt = tt_rt;
    tt.task_count = task_count;
    tt.running_task_idx = -1;

    /* Precompute tick values and build tables */
    for (uint16_t i = 0; i < task_count; i++)
    {
        tt.rt[i].handle = NULL;
        tt.rt[i].state = RT_INACTIVE;

        /* Cache time fields in ticks */
        tt.rt[i].start_tick = tt_us_to_ticks(cfg[i].start_us);
        tt.rt[i].end_tick = tt_us_to_ticks(cfg[i].end_us);

        /* Build dispatch tables */
        if (cfg[i].type == TT_HRT)
        {
            configASSERT(cfg[i].subframe_id < TT_SUBFRAME_COUNT);

            TT_SubframeHrtList *L = &tt.table.hrt[cfg[i].subframe_id];
            configASSERT(L->count < TT_MAX_HRT_PER_SUBFRAME);

            L->task_idx[L->count++] = (uint8_t)i;
        }
        else
        {
            /* SRT */
            configASSERT(tt.srt.count < TT_MAX_SRT);
            tt.srt.task_idx[tt.srt.count++] = (uint8_t)i;
        }

        /* Stable per-task index pointer */
        tt_task_param_idx[i] = i;
    }

    /* Sort HRT tasks within each subframe by start time */
    for (uint8_t sf = 0; sf < TT_SUBFRAME_COUNT; sf++)
    {
        if (tt.table.hrt[sf].count > 1)
        {
            tt_sort_subframe_list(sf);
        }
        tt.cursor.next_hrt_pos[sf] = 0;
    }

    tt.srt.srt_pos = 0;
}

/* start the scheduler */
void vTT_Start(void)
{

    // create tasks statically
    for (int i = 0; i < tt.task_count; i++)
    {
        UBaseType_t prio = (tt.cfg[i].type == TT_HRT) ? TT_HRT_PRIORITY : TT_SRT_PRIORITY;
        tt.rt[i].handle =
            xTaskCreateStatic(tt.cfg[i].entry, tt.cfg[i].task_name, TT_HRT_STACK_WORDS,
                              tt.cfg[i].arg, prio, tt.rt[i].stack, &tt.rt[i].tcb);
        configASSERT(tt.rt[i].handle != NULL);
        vTaskSuspend(tt.rt[i].handle); // we suspend them and then we follow the
                                       // schedulingwe planned to do
        tt.rt[i].state = RT_INACTIVE;  // mark them as inactive
    }
    // initializations: major frame tick, current frame, task id
    // we are at the beginning of the timeline, nobody is currently the
    // scheduled task
    tt.major_start_tick = xTaskGetTickCount();
    tt.current_subframe = 0u;
    tt.running_task_idx = -1;
    tt.idle = 1u;

    // not sure if necessary yet:
    // guarantee clean start in case configure isnt called before start
    for (uint8_t sf = 0; sf < TT_SUBFRAME_COUNT; sf++)
    {
        tt.cursor.next_hrt_pos[sf] = 0;
    }
}
// configUSE_TICK_HOOK=1

void vApplicationTickHook(void) { vTT_TickHook(); }

void vTT_TickHook(void)
{
    TickType_t now = xTaskGetTickCountFromISR();
    TickType_t dt = now - tt.major_start_tick;
    TickType_t major_len = tt_major_ticks();
    TickType_t sf_len = tt_subframe_ticks();

    // configuration error: tick rate too low for configured timing
    if (major_len == 0 || sf_len == 0)
    {
        vTT_ErrorHook(TT_ERR_CONFIG, 0u, now);
        return;
    }

    if (dt >= major_len)
    {
        // end of major frame (rollover), reset everything to do with positional
        // variables
        tt.major_start_tick = now;
        tt.current_subframe = 0; // restarts from its first task in the list

        // mark any running task for cooperative stop at frame boundary
        if (tt.running_task_idx >= 0)
        {
            uint16_t ridx = (uint16_t)tt.running_task_idx;
            tt_kill_set(ridx);
            tt.rt[ridx].state = RT_KILLED;
            TT_TraceLogFromISR(TT_TRACE_FORCED_TERMINATION, ridx, TT_TERM_FRAME_BOUNDARY);
            if (tt.cfg[ridx].type == TT_SRT)
            {
                tt_srt_advance();
            }
        }
        tt.running_task_idx = -1;
        if (tt.idle == 0u)
        {
            TT_TraceLogFromISR(TT_TRACE_IDLE_START, 0u, 0u);
            tt.idle = 1u;
        }

        for (uint8_t sfi = 0; sfi < TT_SUBFRAME_COUNT; sfi++)
        {
            tt.cursor.next_hrt_pos[sfi] = 0;
        }

        // reset SRT fixed order at each major frame
        tt.srt.srt_pos = 0;
        for (uint16_t i = 0; i < tt.task_count; i++)
        {
            if (tt.rt[i].state == RT_DONE || tt.rt[i].state == RT_KILLED)
            {
                tt.rt[i].state = RT_INACTIVE;
            }
        }
        return;
    }
    // compute current subframe
    uint8_t sf = (uint8_t)(dt / sf_len); // example: 20/10 = 2 => 2nd subframe
    if (sf >= TT_SUBFRAME_COUNT)
    {
        sf = (TT_SUBFRAME_COUNT - 1);
    }

    tt.current_subframe = sf;

    // deterministic completion
    if (tt.running_task_idx >= 0)
    {
        uint16_t ridx = (uint16_t)tt.running_task_idx;

        // deadline miss is only enforced for HRT tasks
        if (tt.cfg[ridx].type == TT_HRT)
        {
            TickType_t end_abs = tt.major_start_tick + tt.rt[ridx].end_tick;
            // deadline miss: task running past its deadline
            if ((tt.rt[ridx].state == RT_RUNNING) && (now >= end_abs))
            {
                // cooperative termination since it cannot be safely deleted
                // from ISR context (tick hook)
                tt_kill_set(ridx); // mark as killed: SAFE
                tt.rt[ridx].state = RT_KILLED;
                TT_TraceLogFromISR(TT_TRACE_DEADLINE_MISS, ridx, (uint16_t)tt.rt[ridx].end_tick);
                TT_TraceLogFromISR(TT_TRACE_FORCED_TERMINATION, ridx, 0u);
                tt.running_task_idx = -1;
            }
        }

        if (tt.rt[ridx].state == RT_DONE)
        {
            tt.rt[ridx].state = RT_INACTIVE;
            tt.running_task_idx = -1;
            if (tt.cfg[ridx].type == TT_SRT)
            {
                tt_srt_advance();
            }
        }
    }

    // Preempt SRT immediately if an HRT is due
    TT_SubframeHrtList *list = &tt.table.hrt[sf];
    uint8_t pos = tt.cursor.next_hrt_pos[sf];
    if (pos < list->count)
    {
        uint16_t idx = (uint16_t)list->task_idx[pos];
        TickType_t start_abs = tt.major_start_tick + tt.rt[idx].start_tick;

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

        // Dispatch HRT when due and CPU is available
        if (now >= start_abs && tt.running_task_idx < 0)
        {
            // advance cursor to next task in this subframe
            tt.cursor.next_hrt_pos[sf] = (uint8_t)(pos + 1u);

            // mark it as running and resume task
            tt.running_task_idx = (int16_t)idx;
            tt.rt[idx].state = RT_RUNNING;
            tt_kill_clear(idx); // clear it from previous frame
            TT_TraceLogFromISR(TT_TRACE_TASK_START, idx, 0u);
            if (tt.idle != 0u)
            {
                TT_TraceLogFromISR(TT_TRACE_IDLE_END, 0u, 0u);
                tt.idle = 0u;
            }
            // context switch
            BaseType_t xHigherPriorityTaskWoken = pdFALSE;
            xHigherPriorityTaskWoken = xTaskResumeFromISR(tt.rt[idx].handle);
            if (xHigherPriorityTaskWoken == pdTRUE)
            {
                portYIELD_FROM_ISR();
            }
        }
    }

    // No HRT pending/running: use slack for SRT in fixed compile-time order
    if (tt.running_task_idx < 0 && tt.srt.count > 0)
    {
        uint16_t idx = (uint16_t)tt.srt.task_idx[tt.srt.srt_pos];

        /* Skip SRT tasks that are marked killed and wait for them to self-park.
         */
        if (tt.rt[idx].state == RT_KILLED)
        {
            return;
        }

        tt.running_task_idx = (int16_t)idx;
        tt.rt[idx].state = RT_RUNNING;
        tt_kill_clear(idx);
        TT_TraceLogFromISR(TT_TRACE_TASK_START, idx, 0u);
        if (tt.idle != 0u)
        {
            TT_TraceLogFromISR(TT_TRACE_IDLE_END, 0u, 0u);
            tt.idle = 0u;
        }

        BaseType_t xHigherPriorityTaskWoken = pdFALSE;
        xHigherPriorityTaskWoken = xTaskResumeFromISR(tt.rt[idx].handle);
        if (xHigherPriorityTaskWoken == pdTRUE)
        {
            portYIELD_FROM_ISR();
        }
    }
    else if (tt.running_task_idx < 0 && tt.idle == 0u)
    {
        TT_TraceLogFromISR(TT_TRACE_IDLE_START, 0u, 0u);
        tt.idle = 1u;
    }
}

// /* Tick hook: called from vApplicationTickHook() */
// void vTT_TickHook(void)
// {
//     const TickType_t now = xTaskGetTickCountFromISR();
//     const TickType_t major_len = tt_major_ticks();
//     const TickType_t sf_len    = tt_subframe_ticks();

//     if (major_len == 0 || sf_len == 0)
//     {
//         /* Misconfiguration: tick rate too low for your chosen us values */
//         return;
//     }

//     /* Compute time within major frame */
//     TickType_t dt = now - tt.major_start_tick;

//     /* New major frame boundary */
//     if (dt >= major_len)
//     {
//         /* Move start forward by whole frames (handles drift) */
//         TickType_t frames = dt / major_len;
//         tt.major_start_tick += frames * major_len;
//         dt = now - tt.major_start_tick;

//         /* Reset per-frame cursors */
//         for (uint8_t sf = 0; sf < TT_SUBFRAME_COUNT; sf++)
//             tt.cursor.next_hrt_pos[sf] = 0;

//         tt.srt.rr_pos = 0;
//         tt.running_task_idx = -1;
//     }

//     /* Compute current subframe */
//     uint8_t sf = (uint8_t)(dt / sf_len);
//     if (sf >= TT_SUBFRAME_COUNT) sf = (uint8_t)(TT_SUBFRAME_COUNT - 1u);
//     tt.current_subframe = sf;

//     /* Enforce deadline of currently running HRT task (kill if overrun) */
//     if (tt.running_task_idx >= 0)
//     {
//         uint16_t idx = (uint16_t)tt.running_task_idx;
//         if (tt.cfg[idx].type == TT_HRT && tt.rt[idx].state == RT_RUNNING)
//         {
//             TickType_t deadline_abs = tt.major_start_tick +
//             tt.rt[idx].end_tick; if (now >= deadline_abs)
//             {
//                 /* Overrun: suspend immediately, schedule deletion */
//                 (void)vTaskSuspendFromISR(tt.rt[idx].handle);
//                 tt.rt[idx].state = RT_KILLED;
//                 tt_mark_pending_delete(idx);
//                 tt.running_task_idx = -1;
//             }
//         }
//     }

//     /* Try to dispatch next HRT task for this subframe if due */
//     TT_SubframeHrtList *L = &tt.table.hrt[sf];
//     uint8_t pos = tt.cursor.next_hrt_pos[sf];

//     if (pos < L->count)
//     {
//         uint16_t idx = (uint16_t)L->task_idx[pos];
//         TickType_t start_abs = tt.major_start_tick + tt.rt[idx].start_tick;

//         /* Start when we reach start time and CPU is “available” */
//         if (now >= start_abs && tt.running_task_idx < 0)
//         {
//             tt.cursor.next_hrt_pos[sf] = (uint8_t)(pos + 1u);

//             /* Activate task */
//             tt.rt[idx].state = RT_READY;
//             (void)vTaskResumeFromISR(tt.rt[idx].handle);
//             tt.running_task_idx = (int16_t)idx;

//             /* If resumed task causes immediate context switch */
//             /* Note: FreeRTOS tick hook cannot directly call
//             portYIELD_FROM_ISR
//                unless your port supports it from here. Usually ok to rely on
//                the kernel tick ISR handling yield decisions. */
//         }

//         /* If HRT not due yet, do nothing. */
//         return;
//     }

//     /* No HRT pending in this subframe.
//        Use slack for SRT only if nothing is currently running. */
//     if (tt.running_task_idx < 0 && tt.srt.count > 0)
//     {
//         uint16_t idx = (uint16_t)tt.srt.task_idx[tt.srt.rr_pos];
//         tt.srt.rr_pos = (uint8_t)((tt.srt.rr_pos + 1u) % tt.srt.count);

//         /* If it was done/killed previously, delete and skip next ticks */
//         if (tt.rt[idx].state == RT_DONE || tt.rt[idx].state == RT_KILLED)
//         {
//             tt_mark_pending_delete(idx);
//             return;
//         }

//         /* Resume SRT task */
//         tt.rt[idx].state = RT_READY;
//         (void)vTaskResumeFromISR(tt.rt[idx].handle);
//         tt.running_task_idx = (int16_t)idx;
//     }
// }
// */
