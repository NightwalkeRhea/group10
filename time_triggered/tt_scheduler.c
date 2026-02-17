/*
 * Precise Timeline Scheduler for FreeRTOS
 * Operating Systems for Embedded Systems
 * Politecnico di Torino
 *
 * Copyright (C) 2026 Group 10
 *
 * SPDX-License-Identifier: MIT
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#include "tt_scheduler.h"
#include "tt_config.h"
#include "tt_error_handling.h"
#include "tt_trace.h"

#include "FreeRTOS.h"
#include "task.h"
#include "tt_trace.h"

#include "core_cm3.h"

#include <stdio.h>
#include <string.h>

/* =========================
 * Scheduler overview (read this first)
 * =========================
 * This is a time-triggered (TT) scheduler built on top of FreeRTOS.
 *
 * Key concepts:
 * - A "major frame" lasts TT_MAJOR_US microseconds and repeats forever.
 * - Each major frame is split into TT_SUBFRAME_COUNT subframes.
 * - HRT tasks (hard real-time) have fixed start/end windows within a subframe.
 * - SRT tasks (soft real-time) run round-robin only when no HRT is running.
 *
 * How it runs:
 * - Each TT task has a persistent worker task that sleeps on a notification.
 * - The tick hook (vTTTickHook) decides what to release each tick.
 * - Releasing a task = notify its worker, which runs the user function.
 * - Tasks should call vTTMarkDone() on completion for lowest handoff latency.
 * - Worker wrapper enforces vTTMarkDone() as a safety fallback on return.
 * - Overruns are forced off at deadline (HRT) or at major-frame boundary.
 *
 * Safety/metrics:
 * - If a task overruns its window, it is marked KILLED and cleaned up.
 * - Runtime and jitter metrics are tracked per frame for reporting.
 */

/* =========================
 *  Trace hooks 
 * ========================= */
/* Default trace logging hook (task context).
 * Purpose: record scheduler events outside ISRs.
 * Inputs: event type + task id + extra info.
 * Side effects: none in weak default; override to forward to your transport. */
__attribute__((weak)) void vTTTraceLog(TT_TraceEventType ev, uint16_t task_id, uint16_t info)
{
    (void)ev;
    (void)task_id;
    (void)info;
}

/* Default ISR-safe trace logging hook (interrupt context).
 * Purpose: record scheduler events that happen inside ISRs.
 * Inputs: event type + task id + extra info.
 * Side effects: none in weak default; override with an ISR-safe logger. */
__attribute__((weak)) void vTTTraceLogFromISR(TT_TraceEventType ev, uint16_t task_id, uint16_t info)
{
    (void)ev;
    (void)task_id;
    (void)info;
}

/* Optional sink registration/drain hooks are weak so scheduler can build
 * even when the trace module is not linked yet. */
/* Register a trace sink callback and context for trace emission.
 * Purpose: allow scheduler to emit trace records without knowing transport.
 * Inputs: sink function pointer + opaque context.
 * Side effects: none in weak default; override to store the sink. */
__attribute__((weak)) void vTTTraceSetSink(TT_TraceSinkFn sink_fn, void *context)
{
    (void)sink_fn;
    (void)context;
}

/* Indicate whether a trace sink is registered.
 * Purpose: let scheduler decide if it must install a default sink.
 * Returns: non-zero if a sink exists.
 * Side effects: none in weak default (returns 0). */
__attribute__((weak)) uint8_t ucTTTraceHasSink(void) { return 0u; }

/* Default trace drain task.
 * Purpose: placeholder task that keeps the scheduler linkable without trace.
 * Inputs: unused task parameters.
 * Behavior: delays forever; override to drain a trace ring buffer. */
__attribute__((weak)) void vTTTraceDrainTask(void *pvParameters)
{
    (void)pvParameters;

    for (;;)
    {
        vTaskDelay(1u);
    }
}

/* Users can override this hook to print/forward trace records. */
/* Emit a single trace record to the configured transport.
 * Purpose: final hop for trace records (UART/SEGGER/file, etc.).
 * Inputs: pointer to trace event.
 * Side effects: none in weak default (drops event). */
__attribute__((weak)) void vTTTraceEmit(const TT_TraceEvent *event) { (void)event; }

/* Reset trace time base so timestamps start at a known reference.
 * Purpose: align trace timestamps to a chosen tick.
 * Inputs: base tick to subtract from future timestamps.
 * Side effects: none in weak default (no-op). */
__attribute__((weak)) void vTTTraceResetBase(TickType_t xBaseTick) { (void)xBaseTick; }

/* =========================
 *  Internal types
 * ========================= */
typedef enum
{
    /* Task has no pending release in current major frame. */
    RT_INACTIVE = 0,
    /* Task was released and is expected to be running. */
    RT_RUNNING,
    /* Task finished and called vTTMarkDone(). */
    RT_DONE,
    /* Task exceeded its window or was preempted and forced to stop. */
    RT_KILLED
} TT_RunState;

typedef struct
{
    TaskHandle_t handle;
    TT_RunState state;
    TT_TaskType xTaskType;

    /* Cached, tick-based scheduling window computed from cfg. */
    TickType_t start_tick; /* cached from cfg.ulStartUs */
    TickType_t end_tick;   /* cached from cfg.ulEndUs   */

    /* Cycle counter snapshot when a job is released (for runtime stats). */
    uint32_t run_start_cycle;
    /* Guard to avoid double-counting runtime cycles. */
    uint8_t run_timing_active;
    /* For metrics: last minor frame when this task was released. */
    uint8_t last_release_minor_frame;
} TT_TaskRt;

typedef struct
{
    uint8_t count;
    uint8_t task_idx[TT_MAX_HRT_PER_SUBFRAME];
} TT_SubframeHrtList;

typedef struct
{
    /* HRT tasks released in each subframe, sorted by start time. */
    TT_SubframeHrtList hrt[TT_SUBFRAME_COUNT];
} TT_TimelineTable;

typedef struct
{
    /* Next position to release inside each subframe list. */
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
    /* Immutable configuration copied from user input. */
    const TT_TaskCfg *cfg;
    /* Runtime mirror of task state. */
    TT_TaskRt *rt;
    uint16_t task_count;

    TT_TimelineTable table;
    TT_FrameCursor cursor;
    TT_SrtRing srt;

    /* Tick when the current major frame started. */
    TickType_t major_start_tick;

    /* Index of currently running task, or -1 if idle. */
    int16_t running_task_idx; /* -1 if none */
    uint8_t idle;
    uint8_t configured;
} TT_Scheduler;

typedef struct
{
    /* Accumulated cycles for the task in the current frame. */
    uint32_t runtime_cycles;
    uint16_t release_count;
    uint8_t jitter_samples;
    uint8_t last_minor_frame;
    TickType_t jitter_last_ticks;
    TickType_t jitter_max_ticks;
} TT_TaskMetricsFrame;

typedef struct
{
    /* Per-major-frame scheduler metrics. */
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
/* Convert microseconds to RTOS ticks.
 * Inputs: time in microseconds.
 * Returns: number of OS ticks (truncated).
 * Notes: integer math for deterministic embedded behavior. */
static TickType_t tt_us_to_ticks(uint32_t us)
{
    /* Convert microseconds to FreeRTOS ticks with integer math. */
    uint64_t num = (uint64_t)us * (uint64_t)configTICK_RATE_HZ;
    return (TickType_t)(num / 1000000ull);
}

/* Get major frame duration in ticks.
 * Returns: tt_us_to_ticks(TT_MAJOR_US). */
static TickType_t tt_major_ticks(void) { return tt_us_to_ticks(TT_MAJOR_US); }

/* Get subframe duration in ticks.
 * Returns: tt_us_to_ticks(TT_SUBFRAME_US). */
static TickType_t tt_subframe_ticks(void) { return tt_us_to_ticks(TT_SUBFRAME_US); }

/* Convert microseconds to CPU cycles.
 * Inputs: time in microseconds.
 * Returns: cycles at configCPU_CLOCK_HZ. */
static uint32_t tt_us_to_cycles(uint32_t us)
{
    /* Convert microseconds to CPU cycles using configured clock. */
    uint64_t num = (uint64_t)us * (uint64_t)configCPU_CLOCK_HZ;
    return (uint32_t)(num / 1000000ull);
}

/* Convert CPU cycles to microseconds (for reporting).
 * Inputs: cycle count.
 * Returns: time in microseconds (truncated). */
static uint32_t tt_cycles_to_us(uint32_t cycles)
{
    /* Convert cycles back to microseconds (used for reporting). */
    if (configCPU_CLOCK_HZ == 0u)
    {
        return 0u;
    }

    return (uint32_t)(((uint64_t)cycles * 1000000ull) / (uint64_t)configCPU_CLOCK_HZ);
}

/* Compute (part/whole) as percentage scaled by 100.
 * Inputs: part and whole.
 * Returns: percent * 100 . */
static uint32_t tt_percent_x100(uint32_t part, uint32_t whole)
{
    /* Return percentage scaled by 100 (e.g., 12.34% => 1234). */
    if (whole == 0u)
    {
        return 0u;
    }

    return (uint32_t)(((uint64_t)part * 10000ull) / (uint64_t)whole);
}

/* Read a cycle counter value in task context.
 * Returns: current cycle count (DWT if enabled, otherwise SysTick-based).
 * Notes: fallback is approximate but monotonic. */
static uint32_t tt_cycle_now_task(void)
{
    /* Obtain a cycle-accurate timestamp in task context. */
    if (tt_cycles_enabled != 0u)
    {
        return DWT->CYCCNT;
    }

    {
        /* Fallback: approximate cycles from SysTick + RTOS tick count. */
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

/* Read a cycle counter value in ISR context.
 * Inputs: current OS tick (from ISR).
 * Returns: current cycle count (DWT if enabled, otherwise SysTick-based). */
static uint32_t tt_cycle_from_tick_isr(TickType_t tick)
{
    /* Obtain a cycle-accurate timestamp in ISR context. */
    if (tt_cycles_enabled != 0u)
    {
        return DWT->CYCCNT;
    }

    {
        /* Fallback: approximate cycles from SysTick load/value. */
        uint32_t load = SysTick->LOAD + 1u;
        uint32_t val = SysTick->VAL;

        if (load == 0u)
        {
            return (uint32_t)tick * tt_us_to_cycles((uint32_t)(1000000u / configTICK_RATE_HZ));
        }

        return ((uint32_t)tick * load) + (load - val);
    }
}

/* Count number of HRT tasks (forward declaration).
 * Returns: number of configured HRT tasks. */
static uint16_t tt_count_hrt_tasks(void);

/* Enable CPU cycle counter for runtime metrics.
 * Purpose: activate DWT->CYCCNT if available.
 * Side effects: sets tt_cycles_enabled based on success. */
static void tt_enable_cycle_counter(void)
{
    /* Enable the Cortex-M DWT cycle counter (if available). */
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0u;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    tt_cycles_enabled = ((DWT->CTRL & DWT_CTRL_CYCCNTENA_Msk) != 0u) ? 1u : 0u;

    vSetSystemSystickReload(SysTick->LOAD + 1u); /* For cycle-to-time conversion in trace. */
}

/* Reset all runtime metrics state for tasks and frames.
 * Purpose: clear per-task/per-frame accumulators and report flags. */
static void tt_metrics_reset_all(void)
{
    /* Reset all per-task and per-frame metrics state. */
    memset(tt_metrics_active, 0, sizeof(tt_metrics_active));
    memset(tt_metrics_report, 0, sizeof(tt_metrics_report));
    memset(&tt_frame_active, 0, sizeof(tt_frame_active));
    memset(&tt_frame_report, 0, sizeof(tt_frame_report));
    memset(&tt_metrics_summary, 0, sizeof(tt_metrics_summary));
    tt_metrics_report_pending = 0u;
    tt_metrics_reports_dropped = 0u;
    tt_metrics_summary_valid = 0u;
}

/* Stop timing for a task and accumulate cycles in the current frame.
 * Inputs: task index and end cycle count.
 * Behavior: no-op if task isn't timing. */
static void tt_metrics_record_runtime_stop(uint16_t idx, uint32_t end_cycle)
{
    /* Stop runtime timing for the task and accumulate cycles. */
    if ((idx >= tt.task_count) || (tt.rt[idx].run_timing_active == 0u))
    {
        return;
    }

    tt_metrics_active[idx].runtime_cycles += (end_cycle - tt.rt[idx].run_start_cycle);
    tt.rt[idx].run_timing_active = 0u;
}

/* Record a task release and update jitter metrics (ISR).
 * Inputs: task index, current tick, subframe id, release cycle.
 * Side effects: updates per-task metrics and starts runtime timing. */
static void tt_metrics_record_release_from_isr(uint16_t idx, TickType_t now, uint8_t sf,
                                               uint32_t release_cycle)
{
    /* Record release and jitter information when a task is dispatched. */
    TT_TaskMetricsFrame *m = &tt_metrics_active[idx];

    m->release_count++;
    m->last_minor_frame = sf;
    tt.rt[idx].last_release_minor_frame = sf;
    tt.rt[idx].run_start_cycle = release_cycle;
    tt.rt[idx].run_timing_active = 1u;

    if (tt.rt[idx].xTaskType == TT_HRT)
    {
        /* Compute absolute jitter based on expected HRT start tick. */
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

/* Decide whether this frame should be reported.
 * Inputs: current frame index.
 * Returns: 1 if this frame should be exported, else 0. */
static uint8_t tt_metrics_should_report_frame(uint32_t frame_index)
{
    /* Decide whether this frame should be exported/printed. */
    uint32_t period = (uint32_t)TT_METRICS_REPORT_EVERY_FRAMES;

    if (period == 0u)
    {
        period = 1u;
    }

    return ((frame_index % period) == 0u) ? 1u : 0u;
}

/* Finalize current frame metrics and prepare next frame (ISR).
 * Inputs: frame end tick and cycle.
 * Side effects: snapshots metrics for reporting and resets accumulators. */
static void tt_metrics_finalize_frame_from_isr(TickType_t frame_end_tick, uint32_t frame_end_cycle)
{
    /* Close the current frame, snapshot metrics, and prepare next frame. */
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
        /* If report slot is still pending, count this as dropped. */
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

/* Count number of HRT tasks in current configuration.
 * Returns: number of HRT tasks used for constraints and metrics. */
static uint16_t tt_count_hrt_tasks(void)
{
    /* Count HRT tasks for reporting and constraints. */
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

/* Report a configuration error to the error hook and return pdFAIL.
 * Inputs: error code + task id + optional out_error pointer.
 * Side effects: calls vTTErrorHook. */
static BaseType_t tt_fail_cfg(TT_ErrorCode code, uint16_t task_id, TT_ErrorCode *out_error)
{
    /* Centralized config error path: report and return pdFAIL. */
    if (out_error != NULL)
    {
        *out_error = code;
    }

    vTTErrorHook(code, task_id, xTaskGetTickCount());
    return pdFAIL;
}

/* Sort HRT tasks within a subframe by start time (stable insertion sort).
 * Inputs: subframe index.
 * Side effects: reorders the per-subframe task list deterministically. */
static void tt_sort_subframe_list(uint8_t sf)
{
    /* Stable insertion sort by start time inside each subframe list. */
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
/* Set the pending-kill bit for a task.
 * Purpose: mark task for termination/cleanup by its worker. */
static inline void tt_kill_set(uint16_t idx) { tt_kill_mask[idx >> 5] |= (1u << (idx & 31u)); }
/* Check whether a pending-kill bit is set for a task.
 * Returns: 1 if kill requested, else 0. */
static inline uint8_t tt_kill_is_set(uint16_t idx)
{
    return (tt_kill_mask[idx >> 5] & (1u << (idx & 31u))) ? 1u : 0u;
}
/* Clear the pending-kill bit for a task after cleanup. */
static inline void tt_kill_clear(uint16_t idx) { tt_kill_mask[idx >> 5] &= ~(1u << (idx & 31u)); }

/* Map a FreeRTOS task handle to its TT task id.
 * Returns: task id if found, otherwise 0 and reports an error. */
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

/* Advance the SRT round-robin cursor to the next SRT task.
 * Side effects: updates tt.srt.srt_pos. */
static inline void tt_srt_advance(void)
{
    if (tt.srt.count == 0u)
    {
        tt.srt.srt_pos = 0u;
        return;
    }
    tt.srt.srt_pos = (uint8_t)((tt.srt.srt_pos + 1u) % tt.srt.count);
}

/* Scheduler-local sink.
 * Purpose: keep scheduler independent from print transport.
 * Behavior: forwards events to vTTTraceEmit(). */
static void prvTTTraceSink(const TT_TraceEvent *event, void *context)
{
    (void)context;
    vTTTraceEmit(event);
}

/* Worker wrapper task for each TT task (forward declaration).
 * Purpose: wait on notifications and run the user task on release. */
static void tt_worker_task(void *pvParameters);
/* Release a task from ISR context (forward declaration).
 * Purpose: mark running, update metrics, notify worker. */
static BaseType_t prvTTReleaseTaskFromISR(uint16_t idx, uint8_t sf,
                                          BaseType_t *pxHigherPriorityTaskWoken);
/* Create a static FreeRTOS task with TT priority mapping.
 * Inputs: task function, name, stack, params, TT task type, buffers.
 * Returns: FreeRTOS task handle with HRT/SRT priority mapping. */
static TaskHandle_t xTTCreateTaskStatic(TaskFunction_t pxTaskCode, const char *const pcName,
                                        const uint32_t ulStackDepth, void *const pvParameters,
                                        TT_TaskType xTaskType, StackType_t *const puxStackBuffer,
                                        StaticTask_t *const pxTaskBuffer)
{
    UBaseType_t uxPriority;
    if (xTaskType == TT_HRT)
    {
        uxPriority = TT_HRT_PRIORITY;
    }
    else
    {
        uxPriority = TT_SRT_PRIORITY;
    }

    return xTaskCreateStatic(pxTaskCode, pcName, ulStackDepth, pvParameters, uxPriority,
                             puxStackBuffer, pxTaskBuffer);
}

/* Worker wrapper: waits for release notification and runs user task.
 * Flow:
 * - Block on notification (released from ISR).
 * - If release was cancelled, clean state and wait again.
 * - Run the user task, then enforce vTTMarkDone() on return. */
static void tt_worker_task(void *pvParameters)
{
    /* Each TT task has a static worker task that blocks on notification. */
    const uint16_t idx = *(const uint16_t *)pvParameters;

    configASSERT(idx < TT_MAX_TASKS);

    for (;;)
    {
        (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        if ((tt.configured == 0u) || (idx >= tt.task_count))
        {
            continue;
        }

        /* Release got cancelled before execution (killed in ISR). */
        if (tt_kill_is_set(idx) != 0u)
        {
            tt_kill_clear(idx);
            tt.rt[idx].state = RT_INACTIVE;
            continue;
        }

        /* Call the user task function. */
        vTTTraceLog(TT_TRACE_TASK_START, idx, 0u);
        tt.cfg[idx].pxTaskCode(tt.cfg[idx].pvParameters);

        /* Safety: if a task function returns without explicitly parking, do it here. */
        if ((tt.rt[idx].state == RT_RUNNING) || (tt.rt[idx].state == RT_KILLED))
        {
            vTTMarkDone(idx);
        }
    }
}

/* Release a task from ISR: mark it running, update metrics, and notify.
 * Inputs: task index, subframe id, pointer to woken flag.
 * Side effects: sets running_task_idx, updates metrics, emits trace.
 * Returns: pdPASS if notification was queued successfully. */
static BaseType_t prvTTReleaseTaskFromISR(uint16_t idx, uint8_t sf,
                                          BaseType_t *pxHigherPriorityTaskWoken)
{
    /* Release a task from ISR: mark running state, record metrics, notify. */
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

    /* Mark running and start timing window. */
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
/* Return TT task id for the currently running task (handle -> id). */
uint16_t usTTGetMyId(void) { return tt_id_from_handle(xTaskGetCurrentTaskHandle()); }

/* Check whether a task has been requested to terminate. */
uint8_t ucTTKillRequested(uint16_t id) { return tt_kill_is_set(id); }

/* Mark a job completed.
 * Inputs: task id (current TT task).
 * Side effects:
 * - Records runtime cycles for metrics.
 * - Moves task state to DONE (or INACTIVE if it was killed).
 * - Emits completion trace if not killed. */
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

    /* Update timing and state atomically. */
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

    /* Emit completion event only if it was not killed. */
    if (should_log_completed != 0u)
    {
        vTTTraceLog(TT_TRACE_TASK_COMPLETED, id, 0u);
    }
}

/* In persistent static mode this marks a job completion and returns to the
 * worker wrapper, which will block until the next release notification. */
void vTTMarkDoneAndPark(uint16_t id)
{
    /* Mark a job done; worker will park until next release. */
    vTTMarkDone(id);
}

/* Drain and print collected metrics (if enabled).
 * Intended to run in a task context to avoid ISR printing. */
void vTTMetricsDrain(void)
{
#if (TT_TRACE_MODE == TT_TRACE_MODE_PRINTF_DRAIN)
    /* Print metrics for the most recent completed frame. */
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

    /* Snapshot shared metrics under a critical section. */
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

    /* If too few tasks, skip printing to reduce noise. */
    if (task_count < (uint16_t)TT_METRICS_MIN_TASKS_TO_PRINT)
    {
        return;
    }

    hrt_count = tt_count_hrt_tasks();
    frame_overhead_x100 = tt_percent_x100(frame.scheduler_cycles, frame.total_cycles);
    frame_overhead_pct_whole = frame_overhead_x100 / 100u;
    frame_overhead_pct_frac = frame_overhead_x100 % 100u;

    printf("[TT_FRAME_METRIC] frame=%u tick_start=%u tick_end=%u sched_us=%u total_us=%u "
           "cpu_overhead_pct=%u.%02u\n",
           (unsigned)frame.frame_index, (unsigned)frame.start_tick, (unsigned)frame.end_tick,
           (unsigned)tt_cycles_to_us(frame.scheduler_cycles),
           (unsigned)tt_cycles_to_us(frame.total_cycles), (unsigned)frame_overhead_pct_whole,
           (unsigned)frame_overhead_pct_frac);

    /* Print per-task runtime/jitter data. */
    for (uint16_t i = 0u; i < task_count; i++)
    {
        TT_TaskMetricsFrame *m = &task_metrics[i];
        uint32_t runtime_us = tt_cycles_to_us(m->runtime_cycles);
        const char *jitter_status;

        if (task_types[i] == TT_HRT)
        {
            jitter_status = (m->jitter_samples == 0u) ? "NO_SAMPLE"
                            : (m->jitter_max_ticks <= (TickType_t)TT_MAX_RELEASE_JITTER_TICKS)
                                ? "PASS"
                                : "FAIL";

            printf("[TT_TASK_METRIC] frame=%u minor=%u task=%u type=HRT runs=%u runtime_us=%u "
                   "jitter_ticks=%u status=%s\n",
                   (unsigned)frame.frame_index, (unsigned)m->last_minor_frame, (unsigned)i,
                   (unsigned)m->release_count, (unsigned)runtime_us, (unsigned)m->jitter_max_ticks,
                   jitter_status);
        }
        else
        {
            printf("[TT_TASK_METRIC] frame=%u minor=%u task=%u type=SRT runs=%u runtime_us=%u "
                   "jitter_ticks=NA status=PASS\n",
                   (unsigned)frame.frame_index, (unsigned)m->last_minor_frame, (unsigned)i,
                   (unsigned)m->release_count, (unsigned)runtime_us);
        }
    }

    /* Print frame-level requirements checks. */
    printf("[TT_REQ] frame=%u release_jitter_le_%u_tick=%s max_jitter_ticks=%u\n",
           (unsigned)frame.frame_index, (unsigned)TT_MAX_RELEASE_JITTER_TICKS,
           (frame.max_jitter_ticks <= (TickType_t)TT_MAX_RELEASE_JITTER_TICKS) ? "PASS" : "FAIL",
           (unsigned)frame.max_jitter_ticks);

    if (task_count <= (uint16_t)TT_CPU_OVERHEAD_TASK_LIMIT)
    {
        printf("[TT_REQ] frame=%u cpu_overhead_le_%u_pct=%s value_pct=%u.%02u tasks=%u hrt=%u\n",
               (unsigned)frame.frame_index, (unsigned)TT_CPU_OVERHEAD_MAX_PCT,
               ((frame_overhead_x100 / 100u) <= (uint32_t)TT_CPU_OVERHEAD_MAX_PCT) ? "PASS"
                                                                                   : "FAIL",
               (unsigned)frame_overhead_pct_whole, (unsigned)frame_overhead_pct_frac,
               (unsigned)task_count, (unsigned)hrt_count);
    }
    else
    {
        printf("[TT_REQ] frame=%u cpu_overhead_le_%u_pct=NOT_APPLICABLE tasks=%u limit=%u hrt=%u\n",
               (unsigned)frame.frame_index, (unsigned)TT_CPU_OVERHEAD_MAX_PCT, (unsigned)task_count,
               (unsigned)TT_CPU_OVERHEAD_TASK_LIMIT, (unsigned)hrt_count);
    }

    if (tt_metrics_reports_dropped != 0u)
    {
        printf("[TT_REQ] frame=%u metrics_reports_dropped=%u\n", (unsigned)frame.frame_index,
               (unsigned)tt_metrics_reports_dropped);
    }
#else
    return;
#endif
}

/* Copy the latest metrics summary if available.
 * Returns pdPASS only when a valid summary exists. */
BaseType_t xTTGetLatestMetricsSummary(TT_RuntimeMetricsSummary *out_summary)
{
    /* Expose a minimal summary for a fast status check. */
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

/* Enable/disable printing of metrics in the drain task.
 * Disabling also clears any pending report. */
void vTTSetMetricsPrintEnabled(uint8_t ucEnable)
{
    /* Enable/disable printf drain at runtime. */
    taskENTER_CRITICAL();
    tt_metrics_print_enabled = (ucEnable != 0u) ? 1u : 0u;
    if (tt_metrics_print_enabled == 0u)
    {
        tt_metrics_report_pending = 0u;
    }
    taskEXIT_CRITICAL();
}

/* Return the configured task name for a TT task id.
 * Returns "UNKNOWN" if not configured or out of range. */
const char *pcTTGetTaskName(uint16_t id)
{
    /* Helper to return a task name or "UNKNOWN". */
    const char *name = "UNKNOWN";

    taskENTER_CRITICAL();
    if ((tt.configured != 0u) && (tt.cfg != NULL) && (id < tt.task_count) &&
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
/* Build the scheduler runtime tables from the user configuration.
 * What it does:
 * - Validates each task (timing bounds, subframe id, max counts).
 * - Builds per-subframe HRT lists and the SRT round-robin ring.
 * - Converts microsecond windows to ticks and checks for overlaps.
 * Goal: guarantee a deterministic timeline before start. */
BaseType_t xTTConfigureScheduler(const TT_TaskCfg *cfg, uint16_t task_count,
                                 TT_ErrorCode *out_error)
{
    /* Validate input configuration and build runtime tables. */
    TaskHandle_t saved_handles[TT_MAX_TASKS];
    uint8_t hrt_count_per_sf[TT_SUBFRAME_COUNT];
    uint16_t srt_count = 0u;

    if (out_error != NULL)
    {
        *out_error = TT_ERR_NONE;
    }

    /* Basic input checks. */
    if (cfg == NULL)
    {
        return tt_fail_cfg(TT_ERR_CFG_NULL, 0u, out_error);
    }

    if ((task_count == 0u) || (task_count > TT_MAX_TASKS))
    {
        return tt_fail_cfg(TT_ERR_CFG_TASK_COUNT, 0u, out_error);
    }

    memset(hrt_count_per_sf, 0, sizeof(hrt_count_per_sf));

    /* Validate each task and count HRT/SRT limits. */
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

    /* Rebuild scheduler state atomically. */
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

    /* Build runtime records and timeline lists. */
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

    /* Sort each subframe by start time and verify no overlaps. */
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

/* Configure scheduler without returning a detailed error code. */
void vTTConfigureScheduler(const TT_TaskCfg *cfg, uint16_t task_count)
{
    /* Convenience wrapper that ignores detailed error codes. */
    (void)xTTConfigureScheduler(cfg, task_count, NULL);
}

/* Start the TT scheduler and initialize the first major frame.
 * What it does:
 * - Creates persistent worker tasks (one per TT task) if missing.
 * - Ensures the trace drain task exists.
 * - Resets runtime metrics and frame cursors.
 * Goal: the tick hook can dispatch tasks after this call. */
void vTTStart(void)
{
    /* Start the scheduler: ensure tasks exist and reset frame state. */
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
            tt.rt[i].handle = xTTCreateTaskStatic(
                tt_worker_task, tt.cfg[i].pcTaskName, TT_TASK_STACK_WORDS, &tt_task_ids[i],
                tt.rt[i].xTaskType, tt_task_stacks[i], &tt_task_tcbs[i]);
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
            xTaskCreateStatic(vTTTraceDrainTask, "TT_TRACE", TT_TRACE_DRAIN_TASK_STACK_WORDS, NULL,
                              TT_TRACE_DRAIN_PRIORITY, tt_trace_drain_stack, &tt_trace_drain_tcb);
        configASSERT(tt_trace_drain_handle != NULL);
    }

    /* Initialize timeline and per-frame metrics. */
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

/* Accumulate scheduling overhead cycles for this frame (ISR).
 * Captures the cost of scheduler logic itself. */
static inline void prvTTAccumulateSchedulerCyclesFromISR(TickType_t xNow,
                                                         uint32_t ulSchedBeginCycle)
{
    /* Accumulate scheduler ISR cost in cycles for this frame. */
    tt_frame_active.scheduler_cycles += (tt_cycle_from_tick_isr(xNow) - ulSchedBeginCycle);
}

/* Handle the major-frame boundary (ISR).
 * What it does:
 * - Forces termination of any task that is still running.
 * - Resets per-task state, cursor positions, and frame metrics.
 * Goal: start each major frame with a clean slate. */
static BaseType_t prvTTHandleMajorFrameBoundaryFromISR(TickType_t xNow, uint32_t ulSchedBeginCycle)
{
    /* Major frame boundary: force-kill unfinished tasks and reset state. */
    if (tt.running_task_idx >= 0)
    {
        uint16_t idx = (uint16_t)tt.running_task_idx;

        if (tt.rt[idx].state == RT_DONE)
        {
            /* Task already completed before frame edge; do not emit a false kill. */
            if (tt.rt[idx].xTaskType == TT_SRT)
            {
                tt_srt_advance();
            }
        }
        else
        {
            /* Force termination and record a deadline miss at frame boundary. */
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

    /* Reset task states for the next major frame.
     * Keep kill-pending tasks untouched until they acknowledge in task context. */
    for (uint16_t i = 0u; i < tt.task_count; i++)
    {
        uint8_t kill_pending = ((tt.rt[i].state == RT_KILLED) || (tt_kill_is_set(i) != 0u)) ? 1u : 0u;

        /* Runtime timing is always closed at boundary handling. */
        tt.rt[i].run_timing_active = 0u;

        if (kill_pending != 0u)
        {
            continue;
        }

        tt.rt[i].state = RT_INACTIVE;
        tt_kill_clear(i);
    }

    prvTTAccumulateSchedulerCyclesFromISR(xNow, ulSchedBeginCycle);
    /* Snapshot metrics and start next frame timing. */
    tt_metrics_finalize_frame_from_isr(xNow, tt_cycle_from_tick_isr(xNow));

    tt.major_start_tick = xNow;
    tt.running_task_idx = -1;

    for (uint8_t sf = 0u; sf < TT_SUBFRAME_COUNT; sf++)
    {
        tt.cursor.next_hrt_pos[sf] = 0u;
    }
    tt.srt.srt_pos = 0u;

    /* Enter idle state if nothing is running. */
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

/* Inspect the currently running task (ISR).
 * What it does:
 * - If an HRT task passed its end time, it is force-killed and reported.
 * - If any task is DONE, clears the running slot and advances SRT.
 * Goal: keep the CPU slot consistent and enforce deadlines. */
static void prvTTHandleRunningTaskStateFromISR(TickType_t xNow)
{
    /* Check the currently running task for deadline and completion. */
    if (tt.running_task_idx < 0)
    {
        return;
    }

    uint16_t idx = (uint16_t)tt.running_task_idx;

    if (tt.rt[idx].xTaskType == TT_HRT)
    {
        TickType_t xEndAbs = tt.major_start_tick + tt.rt[idx].end_tick;

        /* If HRT exceeded its end window, force termination. */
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

    /* If task completed, clear running slot and advance SRT if needed. */
    if (tt.rt[idx].state == RT_DONE)
    {
        tt.running_task_idx = -1;
        if (tt.rt[idx].xTaskType == TT_SRT)
        {
            tt_srt_advance();
        }
    }
}

/* Attempt to dispatch the next HRT task for this subframe (ISR).
 * What it does:
 * - If an SRT is running and an HRT start time has arrived, preempts it.
 * - If CPU is free and start time reached, releases the HRT task.
 * Goal: ensure HRT tasks have strict windows and highest priority. */
static BaseType_t prvTTTryDispatchHrtFromISR(uint8_t sf, TickType_t xNow,
                                             uint32_t ulSchedBeginCycle)
{
    /* Try to dispatch the next HRT task for this subframe. */
    TT_SubframeHrtList *list = &tt.table.hrt[sf];
    uint8_t pos = tt.cursor.next_hrt_pos[sf];
    uint8_t cpu_busy = (tt.running_task_idx >= 0) ? 1u : 0u;

    if (pos >= list->count)
    {
        return pdFALSE;
    }

    uint16_t idx = (uint16_t)list->task_idx[pos];
    TickType_t xStartAbs = tt.major_start_tick + tt.rt[idx].start_tick;

    /* If HRT must start now and an SRT is running, preempt it. */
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
    /* Not yet time or CPU is busy with another HRT. */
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

/* Return 1 if next pending HRT release is too close to start an SRT safely. */
static uint8_t prvTTWithinSrtGuardBand(uint8_t sf, TickType_t xNow)
{
    TickType_t xGuardTicks = (TickType_t)TT_SRT_GUARD_BAND_TICKS;

    if (xGuardTicks == 0u)
    {
        return 0u;
    }

    for (uint8_t sf_idx = sf; sf_idx < TT_SUBFRAME_COUNT; sf_idx++)
    {
        TT_SubframeHrtList *list = &tt.table.hrt[sf_idx];
        uint8_t pos = tt.cursor.next_hrt_pos[sf_idx];

        for (; pos < list->count; pos++)
        {
            uint16_t idx = (uint16_t)list->task_idx[pos];
            TickType_t xStartAbs = tt.major_start_tick + tt.rt[idx].start_tick;

            if (xStartAbs < xNow)
            {
                continue;
            }

            return ((xStartAbs - xNow) < xGuardTicks) ? 1u : 0u;
        }
    }

    return 0u;
}

/* Attempt to dispatch the next SRT task if CPU is idle (ISR).
 * What it does:
 * - If no task is running, releases the next SRT in round-robin order.
 * - If nothing can run, marks the system as idle for trace/metrics.
 * Goal: fill unused CPU time while preserving HRT priority. */
static void prvTTTryDispatchSrtFromISR(uint8_t sf, TickType_t xNow)
{
    /* Try to dispatch the next SRT task if CPU is idle. */
    if ((tt.running_task_idx >= 0) || (tt.srt.count == 0u) ||
        (prvTTWithinSrtGuardBand(sf, xNow) != 0u))
    {
        /* If we just became idle, emit an idle-start trace. */
        if ((tt.running_task_idx < 0) && (tt.idle == 0u))
        {
            vTTTraceLogFromISR(TT_TRACE_IDLE_START, 0u, 0u);
            tt.idle = 1u;
        }
        return;
    }

    /* Find the next runnable SRT; skip killed entries with a bounded scan. */
    for (uint8_t scanned = 0u; scanned < tt.srt.count; scanned++)
    {
        uint16_t idx = (uint16_t)tt.srt.task_idx[tt.srt.srt_pos];
        BaseType_t xHigherPriorityTaskWoken = pdFALSE;

        if (tt.rt[idx].state != RT_KILLED)
        {
            if (prvTTReleaseTaskFromISR(idx, sf, &xHigherPriorityTaskWoken) == pdPASS)
            {
                portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
            }
            return;
        }

        tt_srt_advance();
    }

    /* No runnable SRT found; remain idle. */
    if (tt.idle == 0u)
    {
        vTTTraceLogFromISR(TT_TRACE_IDLE_START, 0u, 0u);
        tt.idle = 1u;
    }
}

/* =========================
 * Tick hook: scheduling core (ISR context)
 * ========================= */
/* Tick hook entry point that drives TT scheduling (ISR).
 * High-level flow:
 * 1) Compute time since major-frame start to find current subframe.
 * 2) If at major-frame boundary, finalize metrics and reset state.
 * 3) Otherwise: update running task state, try HRT, then try SRT.
 * This is the deterministic heartbeat of the scheduler. */
void vTTTickHook(void)
{
    /* Main TT scheduler logic, called from the RTOS tick ISR. */
    TickType_t xNow = xTaskGetTickCountFromISR();
    uint32_t ulSchedBeginCycle = tt_cycle_from_tick_isr(xNow);

    /* If not configured, do nothing. */
    if (tt.configured == 0u)
    {
        return;
    }

    {
        TickType_t xDelta = xNow - tt.major_start_tick;
        TickType_t xMajorLen = tt_major_ticks();
        TickType_t xSubframeLen = tt_subframe_ticks();

        /* Guard against invalid time settings. */
        if ((xMajorLen == 0u) || (xSubframeLen == 0u))
        {
            vTTErrorHook(TT_ERR_CFG_TIME_BOUNDS, 0u, xNow);
            prvTTAccumulateSchedulerCyclesFromISR(xNow, ulSchedBeginCycle);
            return;
        }

        /* Major frame boundary: reset and finalize metrics. */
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

            /* Update running task state and attempt dispatch. */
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
