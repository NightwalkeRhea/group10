/*
 * FreeRTOS V202212.00
 * Copyright (C) 2020 Amazon.com, Inc. or its affiliates. All Rights Reserved.
 *
 * SPDX-License-Identifier: MIT
 *
 * https://www.FreeRTOS.org
 * https://github.com/FreeRTOS
 *
 */

#include "tt_scheduler.h"
#include "tt_config.h"
#include "tt_error_handling.h"
#include "tt_trace.h"

#include "FreeRTOS.h"
#include "task.h"

#include "core_cm3.h"

#include <stdio.h>
#include <string.h>

/* =========================
 *  Trace hooks (keep your module if you have it)
 * ========================= */
__attribute__((weak)) void vTTTraceLog(TT_TraceEventType ev, uint16_t task_id, uint16_t info)
{
    (void)ev;
    (void)task_id;
    (void)info;
}

__attribute__((weak)) void vTTTraceLogFromISR(TT_TraceEventType ev, uint16_t task_id, uint16_t info)
{
    (void)ev;
    (void)task_id;
    (void)info;
}

/* Optional sink registration/drain hooks are weak so scheduler can build
 * even when the trace module is not linked yet. */
__attribute__((weak)) void vTTTraceSetSink(TT_TraceSinkFn sink_fn, void *context)
{
    (void)sink_fn;
    (void)context;
}

__attribute__((weak)) uint8_t ucTTTraceHasSink(void)
{
    return 0u;
}

__attribute__((weak)) void vTTTraceDrainTask(void *pvParameters)
{
    (void)pvParameters;

    for (;;)
    {
        vTaskDelay(1u);
    }
}

/* Users can override this hook to print/forward trace records. */
__attribute__((weak)) void vTTTraceEmit(const TT_TraceEvent *event)
{
    (void)event;
}

__attribute__((weak)) void vTTTraceResetBase(TickType_t xBaseTick)
{
    (void)xBaseTick;
}

/* =========================
 *  Internal types
 * ========================= */
typedef enum
{
    RT_INACTIVE = 0,
    RT_RUNNING,
    RT_DONE,
    //TODO: add a ready state? 
    RT_KILLED
} TT_RunState;

typedef struct
{
    TaskHandle_t handle;
    TT_RunState state;
    TT_TaskType xTaskType;

    TickType_t start_tick; /* cached from cfg.ulStartUs */
    TickType_t end_tick;   /* cached from cfg.ulEndUs   */

    uint32_t run_start_cycle;
    uint8_t run_timing_active;
    uint8_t last_release_minor_frame;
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

typedef struct
{
    uint32_t runtime_cycles;
    uint16_t release_count;
    uint8_t jitter_samples;
    uint8_t last_minor_frame;
    TickType_t jitter_last_ticks;
    TickType_t jitter_max_ticks;
} TT_TaskMetricsFrame;

typedef struct
{
    uint32_t frame_index;
    TickType_t start_tick;
    TickType_t end_tick;
    uint32_t start_cycle;
    uint32_t scheduler_cycles;
    uint32_t total_cycles;
    TickType_t max_jitter_ticks;
} TT_FrameMetrics;

/* =========================
 *  Static scheduler state
 * ========================= */
static TT_Scheduler tt;
static TT_TaskCfg tt_cfg_copy[TT_MAX_TASKS];
static TT_TaskRt tt_rt[TT_MAX_TASKS];
static StaticTask_t tt_task_tcbs[TT_MAX_TASKS];
static StackType_t tt_task_stacks[TT_MAX_TASKS][TT_TASK_STACK_WORDS];
static uint16_t tt_task_ids[TT_MAX_TASKS];

/* Pending terminations bitset (set in ISR, executed by cleanup task) */
static volatile uint32_t tt_kill_mask[(TT_MAX_TASKS + 31u) / 32u];



/* Trace drain task objects (static for deterministic allocation). */
static StaticTask_t tt_trace_drain_tcb;
static StackType_t tt_trace_drain_stack[TT_TRACE_DRAIN_TASK_STACK_WORDS];
static TaskHandle_t tt_trace_drain_handle = NULL;

static TT_TaskMetricsFrame tt_metrics_active[TT_MAX_TASKS];
static TT_TaskMetricsFrame tt_metrics_report[TT_MAX_TASKS];
static TT_FrameMetrics tt_frame_active;
static TT_FrameMetrics tt_frame_report;
static volatile uint8_t tt_metrics_report_pending = 0u;
static volatile uint32_t tt_metrics_reports_dropped = 0u;
static TT_RuntimeMetricsSummary tt_metrics_summary;
static volatile uint8_t tt_metrics_summary_valid = 0u;
static uint8_t tt_cycles_enabled = 0u;
static volatile uint8_t tt_metrics_print_enabled = 1u;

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

static uint32_t tt_us_to_cycles(uint32_t us)
{
    uint64_t num = (uint64_t)us * (uint64_t)configCPU_CLOCK_HZ;
    return (uint32_t)(num / 1000000ull);
}

static uint32_t tt_cycles_to_us(uint32_t cycles)
{
    if (configCPU_CLOCK_HZ == 0u)
    {
        return 0u;
    }

    return (uint32_t)(((uint64_t)cycles * 1000000ull) / (uint64_t)configCPU_CLOCK_HZ);
}

static uint32_t tt_percent_x100(uint32_t part, uint32_t whole)
{
    if (whole == 0u)
    {
        return 0u;
    }

    return (uint32_t)(((uint64_t)part * 10000ull) / (uint64_t)whole);
}

static uint32_t tt_cycle_now_task(void)
{
    if (tt_cycles_enabled != 0u)
    {
        return DWT->CYCCNT;
    }

    {
        TickType_t tick_a = xTaskGetTickCount();
        uint32_t load = SysTick->LOAD + 1u;
        uint32_t val = SysTick->VAL;
        TickType_t tick_b = xTaskGetTickCount();

        if (load == 0u)
        {
            return (uint32_t)tick_b * tt_us_to_cycles((uint32_t)(1000000u / configTICK_RATE_HZ));
        }

        if (tick_b != tick_a)
        {
            val = SysTick->VAL;
            tick_a = tick_b;
        }

        return ((uint32_t)tick_a * load) + (load - val);
    }
}

static uint32_t tt_cycle_from_tick_isr(TickType_t tick)
{
    if (tt_cycles_enabled != 0u)
    {
        return DWT->CYCCNT;
    }

    {
        uint32_t load = SysTick->LOAD + 1u;
        uint32_t val = SysTick->VAL;

        if (load == 0u)
        {
            return (uint32_t)tick * tt_us_to_cycles((uint32_t)(1000000u / configTICK_RATE_HZ));
        }

        return ((uint32_t)tick * load) + (load - val);
    }
}

static uint16_t tt_count_hrt_tasks(void);

static void tt_enable_cycle_counter(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0u;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    tt_cycles_enabled = ((DWT->CTRL & DWT_CTRL_CYCCNTENA_Msk) != 0u) ? 1u : 0u;
}

static void tt_metrics_reset_all(void)
{
    memset(tt_metrics_active, 0, sizeof(tt_metrics_active));
    memset(tt_metrics_report, 0, sizeof(tt_metrics_report));
    memset(&tt_frame_active, 0, sizeof(tt_frame_active));
    memset(&tt_frame_report, 0, sizeof(tt_frame_report));
    memset(&tt_metrics_summary, 0, sizeof(tt_metrics_summary));
    tt_metrics_report_pending = 0u;
    tt_metrics_reports_dropped = 0u;
    tt_metrics_summary_valid = 0u;
}

static void tt_metrics_record_runtime_stop(uint16_t idx, uint32_t end_cycle)
{
    if ((idx >= tt.task_count) || (tt.rt[idx].run_timing_active == 0u))
    {
        return;
    }

    tt_metrics_active[idx].runtime_cycles += (end_cycle - tt.rt[idx].run_start_cycle);
    tt.rt[idx].run_timing_active = 0u;
}

static void tt_metrics_record_release_from_isr(uint16_t idx,
                                               TickType_t now,
                                               uint8_t sf,
                                               uint32_t release_cycle)
{
    TT_TaskMetricsFrame *m = &tt_metrics_active[idx];

    m->release_count++;
    m->last_minor_frame = sf;
    tt.rt[idx].last_release_minor_frame = sf;
    tt.rt[idx].run_start_cycle = release_cycle;
    tt.rt[idx].run_timing_active = 1u;

    if (tt.rt[idx].xTaskType == TT_HRT)
    {
        TickType_t expected = tt.major_start_tick + tt.rt[idx].start_tick;
        TickType_t jitter = (now >= expected) ? (now - expected) : (expected - now);

        m->jitter_last_ticks = jitter;
        m->jitter_samples++;
        if ((m->jitter_samples == 1u) || (jitter > m->jitter_max_ticks))
        {
            m->jitter_max_ticks = jitter;
        }
        if (jitter > tt_frame_active.max_jitter_ticks)
        {
            tt_frame_active.max_jitter_ticks = jitter;
        }
        if (jitter > (TickType_t)TT_MAX_RELEASE_JITTER_TICKS)
        {
            vTTErrorHook(TT_ERR_RT_RELEASE_JITTER, idx, now);
        }
    }
}

static uint8_t tt_metrics_should_report_frame(uint32_t frame_index)
{
    uint32_t period = (uint32_t)TT_METRICS_REPORT_EVERY_FRAMES;

    if (period == 0u)
    {
        period = 1u;
    }

    return ((frame_index % period) == 0u) ? 1u : 0u;
}

static void tt_metrics_finalize_frame_from_isr(TickType_t frame_end_tick, uint32_t frame_end_cycle)
{
    uint16_t hrt_count;

    tt_frame_active.end_tick = frame_end_tick;
    tt_frame_active.total_cycles = frame_end_cycle - tt_frame_active.start_cycle;
    hrt_count = tt_count_hrt_tasks();

    tt_metrics_summary.frame_index = tt_frame_active.frame_index;
    tt_metrics_summary.cpu_overhead_x100 =
        tt_percent_x100(tt_frame_active.scheduler_cycles, tt_frame_active.total_cycles);
    tt_metrics_summary.max_jitter_ticks = tt_frame_active.max_jitter_ticks;
    tt_metrics_summary.task_count = tt.task_count;
    tt_metrics_summary.hrt_count = hrt_count;
    tt_metrics_summary_valid = 1u;

    if (tt_metrics_should_report_frame(tt_frame_active.frame_index) != 0u)
    {
        if (tt_metrics_report_pending != 0u)
        {
            tt_metrics_reports_dropped++;
        }

        memcpy(&tt_frame_report, &tt_frame_active, sizeof(tt_frame_report));
        memcpy(tt_metrics_report, tt_metrics_active, sizeof(tt_metrics_report));
        tt_metrics_report_pending = 1u;
    }

    memset(tt_metrics_active, 0, sizeof(tt_metrics_active));
    tt_frame_active.frame_index++;
    tt_frame_active.start_tick = frame_end_tick;
    tt_frame_active.end_tick = frame_end_tick;
    tt_frame_active.start_cycle = frame_end_cycle;
    tt_frame_active.scheduler_cycles = 0u;
    tt_frame_active.total_cycles = 0u;
    tt_frame_active.max_jitter_ticks = 0u;
}

static uint16_t tt_count_hrt_tasks(void)
{
    uint16_t count = 0u;

    for (uint16_t i = 0u; i < tt.task_count; i++)
    {
        if (tt.rt[i].xTaskType == TT_HRT)
        {
            count++;
        }
    }

    return count;
}

static BaseType_t tt_fail_cfg(TT_ErrorCode code, uint16_t task_id, TT_ErrorCode *out_error)
{
    if (out_error != NULL)
    {
        *out_error = code;
    }

    vTTErrorHook(code, task_id, xTaskGetTickCount());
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
/* clears the bit for idx in the tt_kill_mask array by indexing the 32-bit word at tt_kill_mask[idx >> 5] 
 * and ANDing it with the complement of 1u << (idx & 31u), effectively clearing the corresponding bit. */
static inline void tt_kill_clear(uint16_t idx) { tt_kill_mask[idx >> 5] &= ~(1u << (idx & 31u)); }

/* Find runtime id */
static uint16_t tt_id_from_handle(TaskHandle_t h)
{
    for (uint16_t i = 0; i < tt.task_count; i++)
    {
        if (tt.rt[i].handle == h)
            return i;
    }
    vTTErrorHook(TT_ERR_INVALID_HANDLE, 0u, xTaskGetTickCount());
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
 * Override vTTTraceEmit() to choose UART/SEGGER/file output policy. */
static void prvTTTraceSink(const TT_TraceEvent *event, void *context)
{
    (void)context;
    vTTTraceEmit(event);
}

static void tt_worker_task(void *pvParameters);
static BaseType_t prvTTReleaseTaskFromISR(uint16_t idx,
                                          uint8_t sf,
                                          BaseType_t *pxHigherPriorityTaskWoken);
/* wrapper to create task statically using TT task xTaskType -> FreeRTOS priority mapping. */
static TaskHandle_t xTTCreateTaskStatic(TaskFunction_t pxTaskCode,
                                         const char *const pcName,
                                         const uint32_t ulStackDepth,
                                         void *const pvParameters,
                                         TT_TaskType xTaskType,
                                         StackType_t *const puxStackBuffer,
                                         StaticTask_t *const pxTaskBuffer)
{
    UBaseType_t uxPriority;
    if (xTaskType == TT_HRT){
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

static void tt_worker_task(void *pvParameters)
{
    const uint16_t idx = *(const uint16_t *)pvParameters;

    configASSERT(idx < TT_MAX_TASKS);

    for (;;)
    {
        (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        if ((tt.configured == 0u) || (idx >= tt.task_count))
        {
            continue;
        }

        /* Release got cancelled before execution. */
        if (tt_kill_is_set(idx) != 0u)
        {
            tt_kill_clear(idx);
            tt.rt[idx].state = RT_INACTIVE;
            continue;
        }

        vTTTraceLog(TT_TRACE_TASK_START, idx, 0u);
        tt.cfg[idx].pxTaskCode(tt.cfg[idx].pvParameters);

        /* Safety: if a task function returns without explicitly parking, do it here. */
        if ((tt.rt[idx].state == RT_RUNNING) || (tt.rt[idx].state == RT_KILLED))
        {
            vTTMarkDone(idx);
        }
    }
}

static BaseType_t prvTTReleaseTaskFromISR(uint16_t idx, uint8_t sf, BaseType_t *pxHigherPriorityTaskWoken)
{
    TickType_t now = xTaskGetTickCountFromISR();
    uint32_t release_cycle = tt_cycle_from_tick_isr(now);

    if (idx >= tt.task_count)
    {
        return pdFAIL;
    }

    if (tt.rt[idx].handle == NULL)
    {
        vTTErrorHook(TT_ERR_INVALID_HANDLE, idx, xTaskGetTickCountFromISR());
        return pdFAIL;
    }

    tt.running_task_idx = (int16_t)idx;
    tt.rt[idx].state = RT_RUNNING;
    tt_kill_clear(idx);
    tt_metrics_record_release_from_isr(idx, now, sf, release_cycle);

    vTTTraceLogFromISR(TT_TRACE_TASK_RELEASED, idx, 0u);
    if (tt.idle != 0u)
    {
        vTTTraceLogFromISR(TT_TRACE_IDLE_END, 0u, 0u);
        tt.idle = 0u;
    }

    vTaskNotifyGiveFromISR(tt.rt[idx].handle, pxHigherPriorityTaskWoken);
    return pdPASS;
}

/* =========================
 * Public API used by tasks
 * ========================= */
uint16_t usTTGetMyId(void) { return tt_id_from_handle(xTaskGetCurrentTaskHandle()); }

uint8_t ucTTKillRequested(uint16_t id) { return tt_kill_is_set(id); }

/* Job completed: clear kill flag, mark DONE, emit completion event. */
void vTTMarkDone(uint16_t id)
{
    uint32_t end_cycle;
    uint8_t should_log_completed = 1u;

    if (id >= tt.task_count)
    {
        vTTErrorHook(TT_ERR_INVALID_HANDLE, id, xTaskGetTickCount());
        return;
    }

    end_cycle = tt_cycle_now_task();

    taskENTER_CRITICAL();
    tt_metrics_record_runtime_stop(id, end_cycle);
    if ((tt.rt[id].state == RT_KILLED) || (tt_kill_is_set(id) != 0u))
    {
        tt_kill_clear(id);
        tt.rt[id].state = RT_INACTIVE;
        should_log_completed = 0u;
    }
    else
    {
        tt_kill_clear(id);
        tt.rt[id].state = RT_DONE;
    }
    taskEXIT_CRITICAL();

    if (should_log_completed != 0u)
    {
        vTTTraceLog(TT_TRACE_TASK_COMPLETED, id, 0u);
    }
}

/* In persistent static mode this marks a job completion and returns to the
 * worker wrapper, which will block until the next release notification. */
void vTTMarkDoneAndPark(uint16_t id)
{
    vTTMarkDone(id);
}

void vTTMetricsDrain(void)
{
#if (TT_TRACE_MODE == TT_TRACE_MODE_PRINTF_DRAIN)
    TT_FrameMetrics frame;
    TT_TaskMetricsFrame task_metrics[TT_MAX_TASKS];
    TT_TaskType task_types[TT_MAX_TASKS];
    uint16_t task_count;
    uint16_t hrt_count;
    uint32_t frame_overhead_x100;
    uint32_t frame_overhead_pct_whole;
    uint32_t frame_overhead_pct_frac;
    uint8_t report_ready = 0u;

    if (tt_metrics_print_enabled == 0u)
    {
        taskENTER_CRITICAL();
        tt_metrics_report_pending = 0u;
        taskEXIT_CRITICAL();
        return;
    }

    taskENTER_CRITICAL();
    if (tt_metrics_report_pending != 0u)
    {
        frame = tt_frame_report;
        memcpy(task_metrics, tt_metrics_report, sizeof(task_metrics));
        task_count = tt.task_count;
        for (uint16_t i = 0u; i < task_count; i++)
        {
            task_types[i] = tt.rt[i].xTaskType;
        }
        tt_metrics_report_pending = 0u;
        report_ready = 1u;
    }
    taskEXIT_CRITICAL();

    if (report_ready == 0u)
    {
        return;
    }

    if (task_count < (uint16_t)TT_METRICS_MIN_TASKS_TO_PRINT)
    {
        return;
    }

    hrt_count = tt_count_hrt_tasks();
    frame_overhead_x100 = tt_percent_x100(frame.scheduler_cycles, frame.total_cycles);
    frame_overhead_pct_whole = frame_overhead_x100 / 100u;
    frame_overhead_pct_frac = frame_overhead_x100 % 100u;

    printf("[TT_FRAME_METRIC] frame=%u tick_start=%u tick_end=%u sched_us=%u total_us=%u cpu_overhead_pct=%u.%02u\n",
           (unsigned)frame.frame_index,
           (unsigned)frame.start_tick,
           (unsigned)frame.end_tick,
           (unsigned)tt_cycles_to_us(frame.scheduler_cycles),
            (unsigned)tt_cycles_to_us(frame.total_cycles),
           (unsigned)frame_overhead_pct_whole,
           (unsigned)frame_overhead_pct_frac);

    for (uint16_t i = 0u; i < task_count; i++)
    {
        TT_TaskMetricsFrame *m = &task_metrics[i];
        uint32_t runtime_us = tt_cycles_to_us(m->runtime_cycles);
        const char *jitter_status;

        if (task_types[i] == TT_HRT)
        {
            jitter_status = (m->jitter_samples == 0u) ? "NO_SAMPLE" :
                            (m->jitter_max_ticks <= (TickType_t)TT_MAX_RELEASE_JITTER_TICKS) ? "PASS" :
                            "FAIL";

            printf("[TT_TASK_METRIC] frame=%u minor=%u task=%u type=HRT runs=%u runtime_us=%u jitter_ticks=%u status=%s\n",
                   (unsigned)frame.frame_index,
                   (unsigned)m->last_minor_frame,
                   (unsigned)i,
                   (unsigned)m->release_count,
                   (unsigned)runtime_us,
                   (unsigned)m->jitter_max_ticks,
                   jitter_status);
        }
        else
        {
            printf("[TT_TASK_METRIC] frame=%u minor=%u task=%u type=SRT runs=%u runtime_us=%u jitter_ticks=NA status=PASS\n",
                   (unsigned)frame.frame_index,
                   (unsigned)m->last_minor_frame,
                   (unsigned)i,
                   (unsigned)m->release_count,
                   (unsigned)runtime_us);
        }
    }

    printf("[TT_REQ] frame=%u release_jitter_le_%u_tick=%s max_jitter_ticks=%u\n",
           (unsigned)frame.frame_index,
           (unsigned)TT_MAX_RELEASE_JITTER_TICKS,
           (frame.max_jitter_ticks <= (TickType_t)TT_MAX_RELEASE_JITTER_TICKS) ? "PASS" : "FAIL",
           (unsigned)frame.max_jitter_ticks);

    if (task_count <= (uint16_t)TT_CPU_OVERHEAD_TASK_LIMIT)
    {
        printf("[TT_REQ] frame=%u cpu_overhead_le_%u_pct=%s value_pct=%u.%02u tasks=%u hrt=%u\n",
               (unsigned)frame.frame_index,
               (unsigned)TT_CPU_OVERHEAD_MAX_PCT,
               ((frame_overhead_x100 / 100u) <= (uint32_t)TT_CPU_OVERHEAD_MAX_PCT) ? "PASS" : "FAIL",
               (unsigned)frame_overhead_pct_whole,
               (unsigned)frame_overhead_pct_frac,
               (unsigned)task_count,
               (unsigned)hrt_count);
    }
    else
    {
        printf("[TT_REQ] frame=%u cpu_overhead_le_%u_pct=NOT_APPLICABLE tasks=%u limit=%u hrt=%u\n",
               (unsigned)frame.frame_index,
               (unsigned)TT_CPU_OVERHEAD_MAX_PCT,
               (unsigned)task_count,
               (unsigned)TT_CPU_OVERHEAD_TASK_LIMIT,
               (unsigned)hrt_count);
    }

    if (tt_metrics_reports_dropped != 0u)
    {
        printf("[TT_REQ] frame=%u metrics_reports_dropped=%u\n",
               (unsigned)frame.frame_index,
               (unsigned)tt_metrics_reports_dropped);
    }
#else
    return;
#endif
}

BaseType_t xTTGetLatestMetricsSummary(TT_RuntimeMetricsSummary *out_summary)
{
    BaseType_t rc = pdFAIL;

    if (out_summary == NULL)
    {
        return pdFAIL;
    }

    taskENTER_CRITICAL();
    if (tt_metrics_summary_valid != 0u)
    {
        *out_summary = tt_metrics_summary;
        rc = pdPASS;
    }
    taskEXIT_CRITICAL();

    return rc;
}

void vTTSetMetricsPrintEnabled(uint8_t ucEnable)
{
    taskENTER_CRITICAL();
    tt_metrics_print_enabled = (ucEnable != 0u) ? 1u : 0u;
    if (tt_metrics_print_enabled == 0u)
    {
        tt_metrics_report_pending = 0u;
    }
    taskEXIT_CRITICAL();
}

const char *pcTTGetTaskName(uint16_t id)
{
    const char *name = "UNKNOWN";

    taskENTER_CRITICAL();
    if ((tt.configured != 0u) &&
        (tt.cfg != NULL) &&
        (id < tt.task_count) &&
        (tt.cfg[id].pcTaskName != NULL))
    {
        name = tt.cfg[id].pcTaskName;
    }
    taskEXIT_CRITICAL();

    return name;
}



/* =========================
 * Configure scheduler
 * ========================= */
BaseType_t xTTConfigureScheduler(const TT_TaskCfg *cfg, uint16_t task_count, TT_ErrorCode *out_error)
{
    TaskHandle_t saved_handles[TT_MAX_TASKS];
    uint8_t hrt_count_per_sf[TT_SUBFRAME_COUNT];
    uint16_t srt_count = 0u;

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
        if (cfg[i].xTaskType == TT_HRT)
        {
            if (cfg[i].usSubframeId >= TT_SUBFRAME_COUNT)
            {
                return tt_fail_cfg(TT_ERR_CFG_SUBFRAME_ID, i, out_error);
            }

            if (cfg[i].ulEndUs <= cfg[i].ulStartUs)
            {
                return tt_fail_cfg(TT_ERR_CFG_TIME_ORDER, i, out_error);
            }

            if (cfg[i].ulEndUs > TT_MAJOR_US)
            {
                return tt_fail_cfg(TT_ERR_CFG_TIME_BOUNDS, i, out_error);
            }

            hrt_count_per_sf[cfg[i].usSubframeId]++;
            if (hrt_count_per_sf[cfg[i].usSubframeId] > TT_MAX_HRT_PER_SUBFRAME)
            {
                return tt_fail_cfg(TT_ERR_CFG_TOO_MANY_HRT_IN_SUBFRAME, i, out_error);
            }
        }
        else
        {
            srt_count++;
            if (srt_count > TT_MAX_SRT)
            {
                return tt_fail_cfg(TT_ERR_CFG_TOO_MANY_SRT, i, out_error);
            }
        }
    }

    taskENTER_CRITICAL();

    tt.configured = 0u;
    tt.running_task_idx = -1;

    for (uint16_t i = 0u; i < TT_MAX_TASKS; i++)
    {
        saved_handles[i] = tt_rt[i].handle;
    }

    memset(&tt, 0, sizeof(tt));
    memset(tt_rt, 0, sizeof(tt_rt));
    for (uint16_t i = 0u; i < TT_MAX_TASKS; i++)
    {
        tt_rt[i].handle = saved_handles[i];
    }
    memset((void *)tt_kill_mask, 0, sizeof(tt_kill_mask));
    tt_metrics_reset_all();

    /* Keep an internal copy: caller may pass stack-allocated configs. */
    (void)memcpy(tt_cfg_copy, cfg, ((size_t)task_count) * sizeof(TT_TaskCfg));
    tt.cfg = tt_cfg_copy;
    tt.rt = tt_rt;
    tt.task_count = task_count;
    tt.running_task_idx = -1;
    tt.idle = 1u;

    for (uint16_t i = 0; i < task_count; i++)
    {
        tt.rt[i].state = RT_INACTIVE;
        tt.rt[i].xTaskType = tt.cfg[i].xTaskType;
        tt.rt[i].run_timing_active = 0u;

        tt.rt[i].start_tick = tt_us_to_ticks(tt.cfg[i].ulStartUs);
        tt.rt[i].end_tick = tt_us_to_ticks(tt.cfg[i].ulEndUs);

        if (tt.cfg[i].xTaskType == TT_HRT)
        {
            TT_SubframeHrtList *L = &tt.table.hrt[tt.cfg[i].usSubframeId];
            L->task_idx[L->count++] = (uint8_t)i;
        }
        else
        {
            tt.srt.task_idx[tt.srt.count++] = (uint8_t)i;
        }
    }

    for (uint8_t sf = 0; sf < TT_SUBFRAME_COUNT; sf++)
    {
        if (tt.table.hrt[sf].count > 1u)
        {
            tt_sort_subframe_list(sf);
        }

        /* Enforce non-overlapping HRT slots inside each subframe. */
        TickType_t prev_end = 0u;
        uint8_t has_prev = 0u;
        TT_SubframeHrtList *L = &tt.table.hrt[sf];
        for (uint8_t p = 0u; p < L->count; p++)
        {
            uint16_t idx = (uint16_t)L->task_idx[p];
            if ((has_prev != 0u) && (tt.rt[idx].start_tick < prev_end))
            {
                taskEXIT_CRITICAL();
                return tt_fail_cfg(TT_ERR_CFG_TIME_ORDER, idx, out_error);
            }
            prev_end = tt.rt[idx].end_tick;
            has_prev = 1u;
        }

        tt.cursor.next_hrt_pos[sf] = 0u;
    }

    tt.srt.srt_pos = 0u;
    tt.configured = 1u;
    taskEXIT_CRITICAL();
    return pdPASS;
}

void vTTConfigureScheduler(const TT_TaskCfg *cfg, uint16_t task_count)
{
    (void)xTTConfigureScheduler(cfg, task_count, NULL);
}

/* vTTStart initializes and starts the TT environment:
 * it verifies configuration, ensures persistent static workers exist,
 * ensures the trace drain task exists, and resets per-frame cursors. */
void vTTStart(void)
{
    if (tt.configured == 0u)
    {
        vTTErrorHook(TT_ERR_RT_NOT_CONFIGURED, 0u, xTaskGetTickCount());
        return;
    }

    tt_enable_cycle_counter();
    tt_metrics_reset_all();

    /* Persistent static tasks are created once and then released by notification. */
    for (uint16_t i = 0u; i < tt.task_count; i++)
    {
        tt.rt[i].state = RT_INACTIVE;
        tt_kill_clear(i);
        tt.rt[i].run_timing_active = 0u;
        tt.rt[i].last_release_minor_frame = 0u;

        if (tt.rt[i].handle == NULL)
        {
            tt_task_ids[i] = i;
            tt.rt[i].handle =
                xTTCreateTaskStatic(tt_worker_task,
                                     tt.cfg[i].pcTaskName,
                                     TT_TASK_STACK_WORDS,
                                     &tt_task_ids[i],
                                     tt.rt[i].xTaskType,
                                     tt_task_stacks[i],
                                     &tt_task_tcbs[i]);
            configASSERT(tt.rt[i].handle != NULL);
        }

        /* Keep priorities aligned with configured task xTaskType across reconfigurations. */
        if (tt.rt[i].xTaskType == TT_HRT)
        {
            vTaskPrioritySet(tt.rt[i].handle, TT_HRT_PRIORITY);
        }
        else
        {
            vTaskPrioritySet(tt.rt[i].handle, TT_SRT_PRIORITY);
        }
    }

    if (ucTTTraceHasSink() == 0u)
    {
        vTTTraceSetSink(prvTTTraceSink, NULL);
    }

    /* Create trace drain task once.
     * The scheduler writes events into an in-memory ring; this task drains
     * the ring periodically and forwards records via vTTTraceEmit(). */
    if (tt_trace_drain_handle == NULL)
    {
        tt_trace_drain_handle =
            xTaskCreateStatic(vTTTraceDrainTask, "TT_TRACE", TT_TRACE_DRAIN_TASK_STACK_WORDS,
                              NULL, TT_TRACE_DRAIN_PRIORITY, tt_trace_drain_stack,
                              &tt_trace_drain_tcb);
        configASSERT(tt_trace_drain_handle != NULL);
    }

    /* Initialize timeline */
    tt.major_start_tick = xTaskGetTickCount();
    tt.running_task_idx = -1;
    tt.idle = 1u;

    tt_frame_active.frame_index = 0u;
    tt_frame_active.start_tick = tt.major_start_tick;
    tt_frame_active.end_tick = tt.major_start_tick;
    tt_frame_active.start_cycle = tt_cycle_now_task();
    tt_frame_active.scheduler_cycles = 0u;
    tt_frame_active.total_cycles = 0u;
    tt_frame_active.max_jitter_ticks = 0u;

    for (uint8_t sf = 0; sf < TT_SUBFRAME_COUNT; sf++)
    {
        tt.cursor.next_hrt_pos[sf] = 0u;
    }
    tt.srt.srt_pos = 0u;
    /* First release happens on the first tick ISR after start, so offset
     * display base by one tick to keep traces starting at 0. */
    vTTTraceResetBase(tt.major_start_tick + 1u);
}

static inline void prvTTAccumulateSchedulerCyclesFromISR(TickType_t xNow, uint32_t ulSchedBeginCycle)
{
    tt_frame_active.scheduler_cycles += (tt_cycle_from_tick_isr(xNow) - ulSchedBeginCycle);
}

static BaseType_t prvTTHandleMajorFrameBoundaryFromISR(TickType_t xNow, uint32_t ulSchedBeginCycle)
{
    if (tt.running_task_idx >= 0)
    {
        uint16_t idx = (uint16_t)tt.running_task_idx;

        if (tt.rt[idx].state == RT_DONE)
        {
            /* Task already completed before frame edge; do not emit a false kill. */
            tt.running_task_idx = -1;
            if (tt.rt[idx].xTaskType == TT_SRT)
            {
                tt_srt_advance();
            }
        }
        else
        {
            tt_metrics_record_runtime_stop(idx, tt_cycle_from_tick_isr(xNow));
            tt_kill_set(idx);
            tt.rt[idx].state = RT_KILLED;
            vTTTraceLogFromISR(TT_TRACE_FORCED_TERMINATION, idx, TT_TERM_FRAME_BOUNDARY);

            if (tt.rt[idx].xTaskType == TT_SRT)
            {
                tt_srt_advance();
            }
        }
    }

    for (uint16_t i = 0u; i < tt.task_count; i++)
    {
        if ((int16_t)i == tt.running_task_idx)
        {
            continue;
        }

        tt.rt[i].state = RT_INACTIVE;
        tt_kill_clear(i);
        tt.rt[i].run_timing_active = 0u;
    }

    prvTTAccumulateSchedulerCyclesFromISR(xNow, ulSchedBeginCycle);
    tt_metrics_finalize_frame_from_isr(xNow, tt_cycle_from_tick_isr(xNow));

    tt.major_start_tick = xNow;
    tt.running_task_idx = -1;

    for (uint8_t sf = 0u; sf < TT_SUBFRAME_COUNT; sf++)
    {
        tt.cursor.next_hrt_pos[sf] = 0u;
    }
    tt.srt.srt_pos = 0u;

    if (tt.idle == 0u)
    {
        vTTTraceLogFromISR(TT_TRACE_IDLE_START, 0u, 0u);
        tt.idle = 1u;
    }

    if (tt_metrics_report_pending != 0u)
    {
        vTTTraceLogFromISR(TT_TRACE_METRICS_MARKER, 0u, 0u);
    }

    return pdTRUE;
}

static void prvTTHandleRunningTaskStateFromISR(TickType_t xNow)
{
    if (tt.running_task_idx < 0)
    {
        return;
    }

    uint16_t idx = (uint16_t)tt.running_task_idx;

    if (tt.rt[idx].xTaskType == TT_HRT)
    {
        TickType_t xEndAbs = tt.major_start_tick + tt.rt[idx].end_tick;

        if ((tt.rt[idx].state == RT_RUNNING) && (xNow >= xEndAbs))
        {
            tt_metrics_record_runtime_stop(idx, tt_cycle_from_tick_isr(xNow));
            tt_kill_set(idx);
            tt.rt[idx].state = RT_KILLED;
            vTTTraceLogFromISR(TT_TRACE_DEADLINE_MISS, idx, (uint16_t)tt.rt[idx].end_tick);
            vTTTraceLogFromISR(TT_TRACE_FORCED_TERMINATION, idx, TT_TERM_DEADLINE_MISS);
            vTTErrorHook(TT_ERR_RT_DEADLINE_MISS, idx, xNow);
            tt.running_task_idx = -1;
            return;
        }
    }

    if (tt.rt[idx].state == RT_DONE)
    {
        tt.running_task_idx = -1;
        if (tt.rt[idx].xTaskType == TT_SRT)
        {
            tt_srt_advance();
        }
    }
}

static BaseType_t prvTTTryDispatchHrtFromISR(uint8_t sf, TickType_t xNow, uint32_t ulSchedBeginCycle)
{
    TT_SubframeHrtList *list = &tt.table.hrt[sf];
    uint8_t pos = tt.cursor.next_hrt_pos[sf];
    uint8_t cpu_busy = (tt.running_task_idx >= 0) ? 1u : 0u;

    if (pos >= list->count)
    {
        return pdFALSE;
    }

    uint16_t idx = (uint16_t)list->task_idx[pos];
    TickType_t xStartAbs = tt.major_start_tick + tt.rt[idx].start_tick;

    if ((xNow >= xStartAbs) && (tt.running_task_idx >= 0))
    {
        uint16_t running_idx = (uint16_t)tt.running_task_idx;

        if (tt.rt[running_idx].xTaskType == TT_SRT)
        {
            tt_metrics_record_runtime_stop(running_idx, tt_cycle_from_tick_isr(xNow));
            tt_kill_set(running_idx);
            tt.rt[running_idx].state = RT_KILLED;
            vTTTraceLogFromISR(TT_TRACE_FORCED_TERMINATION, running_idx, TT_TERM_PREEMPTED_BY_HRT);
            tt.running_task_idx = -1;
            tt_srt_advance();
        }
    }

    cpu_busy = (tt.running_task_idx >= 0) ? 1u : 0u;
    if ((xNow < xStartAbs) || (cpu_busy != 0u))
    {
        return pdFALSE;
    }

    {
        BaseType_t xHigherPriorityTaskWoken = pdFALSE;
        tt.cursor.next_hrt_pos[sf] = (uint8_t)(pos + 1u);
        if (prvTTReleaseTaskFromISR(idx, sf, &xHigherPriorityTaskWoken) == pdPASS)
        {
            portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
        }
    }

    prvTTAccumulateSchedulerCyclesFromISR(xNow, ulSchedBeginCycle);
    return pdTRUE;
}

static void prvTTTryDispatchSrtFromISR(uint8_t sf, TickType_t xNow)
{
    (void)sf;

    if ((tt.running_task_idx >= 0) || (tt.srt.count == 0u))
    {
        if ((tt.running_task_idx < 0) && (tt.idle == 0u))
        {
            vTTTraceLogFromISR(TT_TRACE_IDLE_START, 0u, 0u);
            tt.idle = 1u;
        }
        return;
    }

    uint16_t idx = (uint16_t)tt.srt.task_idx[tt.srt.srt_pos];
    if (tt.rt[idx].state == RT_KILLED)
    {
        return;
    }

    {
        BaseType_t xHigherPriorityTaskWoken = pdFALSE;
        if (prvTTReleaseTaskFromISR(idx, sf, &xHigherPriorityTaskWoken) == pdPASS)
        {
            portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
        }
    }

    (void)xNow;
}

/* =========================
 * Tick hook: scheduling core (ISR context)
 * ========================= */
void vTTTickHook(void)
{
    TickType_t xNow = xTaskGetTickCountFromISR();
    uint32_t ulSchedBeginCycle = tt_cycle_from_tick_isr(xNow);

    if (tt.configured == 0u)
    {
        return;
    }

    {
        TickType_t xDelta = xNow - tt.major_start_tick;
        TickType_t xMajorLen = tt_major_ticks();
        TickType_t xSubframeLen = tt_subframe_ticks();

        if ((xMajorLen == 0u) || (xSubframeLen == 0u))
        {
            vTTErrorHook(TT_ERR_CFG_TIME_BOUNDS, 0u, xNow);
            prvTTAccumulateSchedulerCyclesFromISR(xNow, ulSchedBeginCycle);
            return;
        }

        if (xDelta >= xMajorLen)
        {
            (void)prvTTHandleMajorFrameBoundaryFromISR(xNow, ulSchedBeginCycle);
            return;
        }

        {
            uint8_t sf = (uint8_t)(xDelta / xSubframeLen);
            if (sf >= TT_SUBFRAME_COUNT)
            {
                sf = (TT_SUBFRAME_COUNT - 1u);
            }

            prvTTHandleRunningTaskStateFromISR(xNow);

            if (prvTTTryDispatchHrtFromISR(sf, xNow, ulSchedBeginCycle) == pdTRUE)
            {
                return;
            }

            prvTTTryDispatchSrtFromISR(sf, xNow);
        }
    }

    prvTTAccumulateSchedulerCyclesFromISR(xNow, ulSchedBeginCycle);
}
