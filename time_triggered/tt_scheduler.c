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
__attribute__((weak)) void vTTTraceLog(TT_TraceEventType ev, uint16_t usTaskId, uint16_t usInfo)
{
    (void)ev;
    (void)usTaskId;
    (void)usInfo;
}

/* Default ISR-safe trace logging hook (interrupt context).
 * Purpose: record scheduler events that happen inside ISRs.
 * Inputs: event type + task id + extra info.
 * Side effects: none in weak default; override with an ISR-safe logger. */
__attribute__((weak)) void vTTTraceLogFromISR(TT_TraceEventType ev, uint16_t usTaskId, uint16_t usInfo)
{
    (void)ev;
    (void)usTaskId;
    (void)usInfo;
}

/* Optional sink registration/drain hooks are weak so scheduler can build
 * even when the trace module is not linked yet. */
/* Register a trace sink callback and context for trace emission.
 * Purpose: allow scheduler to emit trace records without knowing transport.
 * Inputs: sink function pointer + opaque context.
 * Side effects: none in weak default; override to store the sink. */
__attribute__((weak)) void vTTTraceSetSink(TT_TraceSinkFn xSinkFn, void *context)
{
    (void)xSinkFn;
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
__attribute__((weak)) void vTTTraceEmit(const TT_TraceEvent *pxEvent) { (void)pxEvent; }

/* Reset trace time base so timestamps start at a known reference.
 * Purpose: align trace timestamps to a chosen tick.
 * Inputs: base tick to subtract from future timestamps.
 * Side effects: none in weak default (no-op). */
__attribute__((weak)) void vTTTraceResetBase(TickType_t xBaseTick) { (void)xBaseTick; }

/* =========================
 *  Internal types
 * ========================= */
typedef enum eTT_RunState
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

typedef struct xTTTaskRt
{
    TaskHandle_t xHandle;
    TT_RunState eState;
    TT_TaskType xTaskType;

    /* Cached, tick-based scheduling window computed from cfg. */
    TickType_t xStartTick; /* cached from cfg.ulStartUs */
    TickType_t xEndTick;   /* cached from cfg.ulEndUs   */

    /* Cycle counter snapshot when a job is released (for runtime stats). */
    uint32_t ulRunStartCycle;
    /* Guard to avoid double-counting runtime cycles. */
    BaseType_t xRunTimingActive;
    /* For metrics: last minor frame when this task was released. */
    uint8_t ucLastReleaseMinorFrame;
} TT_TaskRt_t;

typedef struct xTTSubframeHrtList
{
    uint8_t ucCount;
    uint8_t ucTaskIdx[TT_MAX_HRT_PER_SUBFRAME];
} TT_SubframeHrtList_t;

typedef struct xTTTimelineTable
{
    /* HRT tasks released in each subframe, sorted by start time. */
    TT_SubframeHrtList_t hrt[TT_SUBFRAME_COUNT];
} TT_TimelineTable_t;

typedef struct xTTFrameCursor
{
    /* Next position to release inside each subframe list. */
    uint8_t ucNextHrtPos[TT_SUBFRAME_COUNT];
} TT_FrameCursor_t;

typedef struct xTTSrtRing
{
    uint8_t count;
    uint8_t ucTaskIdx[TT_MAX_SRT];
    uint8_t ucSrtPos;
} TT_SrtRing_t;

typedef struct xTTScheduler
{
    /* Immutable configuration copied from user input. */
    const TT_TaskCfg *cfg;
    /* Runtime mirror of task state. */
    TT_TaskRt_t *xRuntimeTiming;
    uint16_t usTaskCount;

    TT_TimelineTable_t table;
    TT_FrameCursor_t cursor;
    TT_SrtRing_t srt;

    /* Tick when the current major frame started. */
    TickType_t xMajorStartTick;

    /* Index of currently running task, or -1 if idle. */
    int16_t sRunningTaskIdx; /* -1 if none */
    uint8_t idle;
    BaseType_t xConfigured;
} TT_Scheduler_t;

typedef struct xTTTaskMetricsFrame
{
    /* Accumulated cycles for the task in the current frame. */
    uint32_t ulRuntimeCycles;
    uint16_t usReleaseCount;
    uint8_t ucJitterSamples;
    uint8_t ucLastMinorFrame;
    TickType_t xJitterLastTicks;
    TickType_t xJitterMaxTicks;
} TT_TaskMetricsFrame_t;

typedef struct xTTFrameMetrics
{
    /* Per-major-frame scheduler metrics. */
    uint32_t ulFrameIndex;
    TickType_t xStartTick;
    TickType_t xEndTick;
    uint32_t ulStartCycle;
    uint32_t ulSchedulerCycles;
    uint32_t ulTotalCycles;
    TickType_t xMaxJitterTicks;
} TT_FrameMetrics_t;

/* =========================
 *  Static scheduler state
 * ========================= */
static TT_Scheduler_t xScheduler;
static TT_TaskCfg xCfgCopy[TT_MAX_TASKS];
static TT_TaskRt_t xRuntimeTiming[TT_MAX_TASKS];
static StaticTask_t xTaskTcbs[TT_MAX_TASKS];
static StackType_t xTaskStacks[TT_MAX_TASKS][TT_TASK_STACK_WORDS];
static uint16_t usTaskIds[TT_MAX_TASKS];

/* Pending terminations bitset (set in ISR, acknowledged by worker tasks). */
static volatile uint32_t ulKillMask[(TT_MAX_TASKS + 31u) / 32u];

/* Trace drain task objects (static for deterministic allocation). */
static StaticTask_t xTraceDrainTcb;
static StackType_t xTraceDrainStack[TT_TRACE_DRAIN_TASK_STACK_WORDS];
static TaskHandle_t xTraceDrainHandle = NULL;

static TT_TaskMetricsFrame_t xMetricsActive[TT_MAX_TASKS];
static TT_TaskMetricsFrame_t xMetricsReport[TT_MAX_TASKS];
static TT_FrameMetrics_t xFramceActive;
static TT_FrameMetrics_t xFrameReport;
static volatile BaseType_t xMetricsReportPending = pdFALSE;
static volatile uint32_t ulMetricsReportsDroppedCounter = 0u;
static TT_RuntimeMetricsSummary xMetricsSummary;
static volatile BaseType_t xMetricsSummaryValid = pdFALSE;
static BaseType_t xCyckesEnabled = pdFALSE;
static volatile BaseType_t xMetricsPrintEnabled = pdTRUE;

/* =========================
 * Helpers
 * ========================= */
/* Convert microseconds to RTOS ticks using floor quantization.
 * Inputs: time in microseconds.
 * Returns: number of OS ticks.
 * Notes: integer math for deterministic embedded behavior. */
static TickType_t prvUsToTicksFloor(uint32_t us)
{
    uint64_t num = (uint64_t)us * (uint64_t)configTICK_RATE_HZ;
    return (TickType_t)(num / 1000000ull);
}

/* Convert microseconds to RTOS ticks using ceil quantization.
 * Inputs: time in microseconds.
 * Returns: number of OS ticks.
 * Notes: used for task releases/deadlines to avoid shrinking windows. */
static TickType_t prvUsToTicksCeil(uint32_t us)
{
    uint64_t num = (uint64_t)us * (uint64_t)configTICK_RATE_HZ;
    return (TickType_t)((num + 999999ull) / 1000000ull);
}

/* Get major frame duration in ticks.
 * Returns: floor(TT_MAJOR_US in ticks). */
static TickType_t prvMajorTicks(void) { return prvUsToTicksFloor(TT_MAJOR_US); }

/* Get subframe duration in ticks.
 * Returns: floor(TT_SUBFRAME_US in ticks). */
static TickType_t prvSubframeTicks(void) { return prvUsToTicksFloor(TT_SUBFRAME_US); }

/* Convert microseconds to CPU cycles.
 * Inputs: time in microseconds.
 * Returns: cycles at configCPU_CLOCK_HZ. */
static uint32_t prvUsToCycles(uint32_t us)
{
    /* Convert microseconds to CPU cycles using configured clock. */
    // return (uint32_t)tick_b * prvUsToCycles((uint32_t)(1000000u / configTICK_RATE_HZ));
    // return (uint32_t)tick * prvUsToCycles((uint32_t)(1000000u / configTICK_RATE_HZ));
    uint64_t num = (uint64_t)us * (uint64_t)configCPU_CLOCK_HZ;//configTICK_RATE_HZ
    return (uint32_t)(num / 1000000ull);
}

/* Convert CPU cycles to microseconds (for reporting).
 * Inputs: cycle count.
 * Returns: time in microseconds (truncated). */
static uint32_t prvCyclesToUs(uint32_t cycles)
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
static uint32_t prvPercentageX100(uint32_t part, uint32_t whole)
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
static uint32_t prvCurrentCycleTask(void)
{
    /* Obtain a cycle-accurate timestamp in task context. */
    if (xCyckesEnabled)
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
            return (uint32_t)tick_b * prvUsToCycles((uint32_t)(1000000u / configTICK_RATE_HZ));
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
static uint32_t prvTickToCycleFromISR(TickType_t tick)
{
    /* Obtain a cycle-accurate timestamp in ISR context. */
    if (xCyckesEnabled)
    {
        return DWT->CYCCNT;
    }

    {
        /* Fallback: approximate cycles from SysTick load/value. */
        uint32_t load = SysTick->LOAD + 1u;
        uint32_t val = SysTick->VAL;

        if (load == 0u)
        {
            return (uint32_t)tick * prvUsToCycles((uint32_t)(1000000u / configTICK_RATE_HZ));
        }

        return ((uint32_t)tick * load) + (load - val);
    }
}

/* Count number of HRT tasks (forward declaration).
 * Returns: number of configured HRT tasks. */
static uint16_t prvCountHrtTasks(void);

/* Enable CPU cycle counter for runtime metrics.
 * Purpose: activate DWT->CYCCNT if available.
 * Side effects: sets xCyckesEnabled based on success. */
static void prvEnableCycleCounter(void)
{
    /* Enable the Cortex-M DWT cycle counter (if available). */
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0u;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    xCyckesEnabled = ((DWT->CTRL & DWT_CTRL_CYCCNTENA_Msk) != 0u) ? pdTRUE : pdFALSE;

    vSetSystemSystickReload(SysTick->LOAD + 1u); /* For cycle-to-time conversion in trace. */
}

/* Reset all runtime metrics state for tasks and frames.
 * Purpose: clear per-task/per-frame accumulators and report flags. */
static void prvResetAllMetrics(void)
{
    /* Reset all per-task and per-frame metrics state. */
    memset(xMetricsActive, 0, sizeof(xMetricsActive));
    memset(xMetricsReport, 0, sizeof(xMetricsReport));
    memset(&xFramceActive, 0, sizeof(xFramceActive));
    memset(&xFrameReport, 0, sizeof(xFrameReport));
    memset(&xMetricsSummary, 0, sizeof(xMetricsSummary));
    xMetricsReportPending = pdFALSE;
    ulMetricsReportsDroppedCounter = 0u;
    xMetricsSummaryValid = pdFALSE;
}

/* Stop timing for a task and accumulate cycles in the current frame.
 * Inputs: task index and end cycle count.
 * Behavior: no-op if task isn't timing. */
static void prvMetricsRecordRuntimeStop(uint16_t idx, uint32_t end_cycle)
{
    /* Stop runtime timing for the task and accumulate cycles. */
    if ((idx >= xScheduler.usTaskCount) || (xScheduler.xRuntimeTiming[idx].xRunTimingActive == pdFALSE))
    {
        return;
    }

    xMetricsActive[idx].ulRuntimeCycles += (end_cycle - xScheduler.xRuntimeTiming[idx].ulRunStartCycle);
    xScheduler.xRuntimeTiming[idx].xRunTimingActive = pdFALSE;
}

/* Record a task release and update jitter metrics (ISR).
 * Inputs: task index, current tick, subframe id, release cycle.
 * Side effects: updates per-task metrics and starts runtime timing. */
static void prvMetricsRecordReleaseFromISR(uint16_t idx, TickType_t now, uint8_t sf,
                                               uint32_t release_cycle)
{
    /* Record release and jitter information when a task is dispatched. */
    TT_TaskMetricsFrame_t *m = &xMetricsActive[idx];

    m->usReleaseCount++;
    m->ucLastMinorFrame = sf;
    xScheduler.xRuntimeTiming[idx].ucLastReleaseMinorFrame = sf;
    xScheduler.xRuntimeTiming[idx].ulRunStartCycle = release_cycle;
    xScheduler.xRuntimeTiming[idx].xRunTimingActive = pdTRUE;

    if (xScheduler.xRuntimeTiming[idx].xTaskType == TT_HRT)
    {
        /* Compute absolute jitter based on expected HRT start tick. */
        TickType_t expected = xScheduler.xMajorStartTick + xScheduler.xRuntimeTiming[idx].xStartTick;
        TickType_t jitter = (now >= expected) ? (now - expected) : (expected - now);

        m->xJitterLastTicks = jitter;
        m->ucJitterSamples++;
        if ((m->ucJitterSamples == 1u) || (jitter > m->xJitterMaxTicks))
        {
            m->xJitterMaxTicks = jitter;
        }
        if (jitter > xFramceActive.xMaxJitterTicks)
        {
            xFramceActive.xMaxJitterTicks = jitter;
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
static BaseType_t prvMetricsShouldReportFrame(uint32_t ulFrameIndex)
{
    /* Decide whether this frame should be exported/printed. */
    uint32_t period = (uint32_t)xMetricsReport_EVERY_FRAMES;

    if (period == 0u)
    {
        period = 1u;
    }

    return ((ulFrameIndex % period) == 0u) ? pdTRUE : pdFALSE;
}

/* Finalize current frame metrics and prepare next frame (ISR).
 * Inputs: frame end tick and cycle.
 * Side effects: snapshots metrics for reporting and resets accumulators. */
static void prvMetricsFinalizeFrameFromISR(TickType_t frame_xEndTick, uint32_t frame_end_cycle)
{
    /* Close the current frame, snapshot metrics, and prepare next frame. */
    uint16_t usHrtCount;

    xFramceActive.xEndTick = frame_xEndTick;
    xFramceActive.ulTotalCycles = frame_end_cycle - xFramceActive.ulStartCycle;
    usHrtCount = prvCountHrtTasks();

    xMetricsSummary.ulFrameIndex = xFramceActive.ulFrameIndex;
    xMetricsSummary.ulCpuOverheadX100 =
        prvPercentageX100(xFramceActive.ulSchedulerCycles, xFramceActive.ulTotalCycles);
    xMetricsSummary.xMaxJitterTicks = xFramceActive.xMaxJitterTicks;
    xMetricsSummary.usTaskCount = xScheduler.usTaskCount;
    xMetricsSummary.usHrtCount = usHrtCount;
    xMetricsSummaryValid = pdTRUE;

    if (prvMetricsShouldReportFrame(xFramceActive.ulFrameIndex) == pdTRUE)
    {
        /* If report slot is still pending, count this as dropped. */
        if (xMetricsReportPending == pdTRUE)
        {
            ulMetricsReportsDroppedCounter++;
        }

        memcpy(&xFrameReport, &xFramceActive, sizeof(xFrameReport));
        memcpy(xMetricsReport, xMetricsActive, sizeof(xMetricsReport));
        xMetricsReportPending = pdTRUE;
    }

    memset(xMetricsActive, 0, sizeof(xMetricsActive));
    xFramceActive.ulFrameIndex++;
    xFramceActive.xStartTick = frame_xEndTick;
    xFramceActive.xEndTick = frame_xEndTick;
    xFramceActive.ulStartCycle = frame_end_cycle;
    xFramceActive.ulSchedulerCycles = 0u;
    xFramceActive.ulTotalCycles = 0u;
    xFramceActive.xMaxJitterTicks = 0u;
}

/* Count number of HRT tasks in current configuration.
 * Returns: number of HRT tasks used for constraints and metrics. */
static uint16_t prvCountHrtTasks(void)
{
    /* Count HRT tasks for reporting and constraints. */
    uint16_t count = 0u;

    for (uint16_t i = 0u; i < xScheduler.usTaskCount; i++)
    {
        if (xScheduler.xRuntimeTiming[i].xTaskType == TT_HRT)
        {
            count++;
        }
    }

    return count;
}

/* Report a configuration error to the error hook and return pdFAIL.
 * Inputs: error code + task id + optional out_error pointer.
 * Side effects: calls vTTErrorHook. */
static BaseType_t prvFailCfg(TT_ErrorCode code, uint16_t task_id, TT_ErrorCode *out_error)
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
static void prvSortSubframeList(uint8_t sf)
{
    /* Stable insertion sort by start time inside each subframe list. */
    TT_SubframeHrtList_t *L = &xScheduler.table.hrt[sf];

    for (uint8_t i = 1; i < L->ucCount; i++)
    {
        uint8_t key = L->ucTaskIdx[i];
        TickType_t key_start = xScheduler.xRuntimeTiming[key].xStartTick;

        int j = (int)i - 1;
        while (j >= 0)
        {
            uint8_t cur = L->ucTaskIdx[j];
            if (xScheduler.xRuntimeTiming[cur].xStartTick <= key_start)
                break;
            L->ucTaskIdx[j + 1] = cur;
            j--;
        }
        L->ucTaskIdx[j + 1] = key;
    }
}

/* Bitmask ops */
/* Set the pending-kill bit for a task.
 * Purpose: mark task for termination/cleanup by its worker. */
static inline void vKillSet(uint16_t idx) { ulKillMask[idx >> 5] |= (1u << (idx & 31u)); }
/* Check whether a pending-kill bit is set for a task.
 * Returns: 1 if kill requested, else 0. */
static inline BaseType_t xIsKillSet(uint16_t idx)
{
    return (ulKillMask[idx >> 5] & (1u << (idx & 31u))) ? pdTRUE : pdFALSE;
}
/* Clear the pending-kill bit for a task after cleanup. */
static inline void vKillClear(uint16_t idx) { ulKillMask[idx >> 5] &= ~(1u << (idx & 31u)); }

/* Map a FreeRTOS task handle to its TT task id.
 * Returns: task id if found, otherwise 0 and reports an error. */
static uint16_t usIdFromHandle(TaskHandle_t h)
{
    for (uint16_t i = 0; i < xScheduler.usTaskCount; i++)
    {
        if (xScheduler.xRuntimeTiming[i].xHandle == h)
            return i;
    }
    vTTErrorHook(TT_ERR_INVALID_HANDLE, TT_TASK_ID_NA, xTaskGetTickCount());
    return 0;
}

/* Advance the SRT round-robin cursor to the next SRT task.
 * Side effects: updates xScheduler.srt.ucSrtPos. */
static inline void vSrtToNextTask(void)
{
    if (xScheduler.srt.count == 0u)
    {
        xScheduler.srt.ucSrtPos = 0u;
        return;
    }
    xScheduler.srt.ucSrtPos = (uint8_t)((xScheduler.srt.ucSrtPos + 1u) % xScheduler.srt.count);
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
static void prvWorkerTask(void *pvParameters);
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
static void prvWorkerTask(void *pvParameters)
{
    /* Each TT task has a static worker task that blocks on notification. */
    const uint16_t idx = *(const uint16_t *)pvParameters;
    TT_RunState eStateSnapshot;

    configASSERT(idx < TT_MAX_TASKS);

    for (;;)
    {
        (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        taskENTER_CRITICAL();
        if ((xScheduler.xConfigured == pdFALSE) || (idx >= xScheduler.usTaskCount))
        {
            taskEXIT_CRITICAL();
            continue;
        }

        eStateSnapshot = xScheduler.xRuntimeTiming[idx].eState;

        /* Release got cancelled before execution (killed in ISR). */
        if ((xIsKillSet(idx) == pdTRUE) || (eStateSnapshot == RT_KILLED))
        {
            vKillClear(idx);
            xScheduler.xRuntimeTiming[idx].eState = RT_INACTIVE;
            taskEXIT_CRITICAL();
            continue;
        }

        /* Ignore stale notifications from previous configurations/runs.
         * A valid release always sets RT_RUNNING before notifying. */
        if (eStateSnapshot != RT_RUNNING)
        {
            taskEXIT_CRITICAL();
            continue;
        }
        taskEXIT_CRITICAL();

        /* Call the user task function. */
        vTTTraceLog(TT_TRACE_TASK_START, idx, 0u);
        xScheduler.cfg[idx].pxTaskCode(xScheduler.cfg[idx].pvParameters);

        /* Safety: if a task function returns without explicitly calling vTTMarkDone(),
         * finalize it here. */
        if ((xScheduler.xRuntimeTiming[idx].eState == RT_RUNNING) || (xScheduler.xRuntimeTiming[idx].eState == RT_KILLED))
        {
            vTTMarkDone(idx);
        }
    }
}

/* Release a task from ISR: mark it running, update metrics, and notify.
 * Inputs: task index, subframe id, pointer to woken flag.
 * Side effects: sets sRunningTaskIdx, updates metrics, emits trace.
 * Returns: pdPASS if notification was queued successfully. */
static BaseType_t prvTTReleaseTaskFromISR(uint16_t idx, uint8_t sf,
                                          BaseType_t *pxHigherPriorityTaskWoken)
{
    /* Release a task from ISR: mark running state, record metrics, notify. */
    TickType_t now = xTaskGetTickCountFromISR();
    uint32_t release_cycle = prvTickToCycleFromISR(now);

    if (idx >= xScheduler.usTaskCount)
    {
        return pdFAIL;
    }

    if (xScheduler.xRuntimeTiming[idx].xHandle == NULL)
    {
        vTTErrorHook(TT_ERR_INVALID_HANDLE, idx, xTaskGetTickCountFromISR());
        return pdFAIL;
    }

    /* Mark running and start timing window. */
    xScheduler.sRunningTaskIdx = (int16_t)idx;
    xScheduler.xRuntimeTiming[idx].eState = RT_RUNNING;
    vKillClear(idx);
    prvMetricsRecordReleaseFromISR(idx, now, sf, release_cycle);

    vTTTraceLogFromISR(TT_TRACE_TASK_RELEASED, idx, 0u);
    if (xScheduler.idle != 0u)
    {
        vTTTraceLogFromISR(TT_TRACE_IDLE_END, 0u, 0u);
        xScheduler.idle = 0u;
    }

    vTaskNotifyGiveFromISR(xScheduler.xRuntimeTiming[idx].xHandle, pxHigherPriorityTaskWoken);
    return pdPASS;
}

/* =========================
 * Public API used by tasks
 * ========================= */
/* Return TT task id for the currently running task (handle -> id). */
uint16_t usTTGetMyId(void) { return usIdFromHandle(xTaskGetCurrentTaskHandle()); }

/* Check whether a task has been requested to terminate. */
uint8_t ucTTKillRequested(uint16_t id) { return xIsKillSet(id); }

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

    if (id >= xScheduler.usTaskCount)
    {
        vTTErrorHook(TT_ERR_INVALID_HANDLE, id, xTaskGetTickCount());
        return;
    }

    end_cycle = prvCurrentCycleTask();

    /* Update timing and state atomically. */
    taskENTER_CRITICAL();
    prvMetricsRecordRuntimeStop(id, end_cycle);
    if ((xScheduler.xRuntimeTiming[id].eState == RT_KILLED) || (xIsKillSet(id) == pdTRUE))
    {
        vKillClear(id);
        xScheduler.xRuntimeTiming[id].eState = RT_INACTIVE;
        should_log_completed = 0u;
    }
    else
    {
        vKillClear(id);
        xScheduler.xRuntimeTiming[id].eState = RT_DONE;
    }
    taskEXIT_CRITICAL();

    /* Emit completion event only if it was not killed. */
    if (should_log_completed != 0u)
    {
        vTTTraceLog(TT_TRACE_TASK_COMPLETED, id, 0u);
    }
}

/* Drain and print collected metrics (if enabled).
 * Intended to run in a task context to avoid ISR printing. */
void vTTMetricsDrain(void)
{
#if (TT_TRACE_MODE == TT_TRACE_MODE_PRINTF_DRAIN)
    /* Print metrics for the most recent completed frame. */
    TT_FrameMetrics_t frame;
    TT_TaskMetricsFrame_t task_metrics[TT_MAX_TASKS];
    TT_TaskType task_types[TT_MAX_TASKS];
    uint16_t usTaskCount;
    uint16_t usHrtCount;
    uint32_t frame_overhead_x100;
    uint32_t frame_overhead_pct_whole;
    uint32_t frame_overhead_pct_frac;
    uint8_t report_ready = 0u;

    if (xMetricsPrintEnabled == pdFALSE)
    {
        taskENTER_CRITICAL();
        xMetricsReportPending = pdFALSE;
        taskEXIT_CRITICAL();
        return;
    }

    /* Snapshot shared metrics under a critical section. */
    taskENTER_CRITICAL();
    if (xMetricsReportPending == pdTRUE)
    {
        frame = xFrameReport;
        memcpy(task_metrics, xMetricsReport, sizeof(task_metrics));
        usTaskCount = xScheduler.usTaskCount;
        for (uint16_t i = 0u; i < usTaskCount; i++)
        {
            task_types[i] = xScheduler.xRuntimeTiming[i].xTaskType;
        }
        xMetricsReportPending = pdFALSE;
        report_ready = 1u;
    }
    taskEXIT_CRITICAL();

    if (report_ready == 0u)
    {
        return;
    }

    /* If too few tasks, skip printing to reduce noise. */
    if (usTaskCount < (uint16_t)TT_METRICS_MIN_TASKS_TO_PRINT)
    {
        return;
    }

    usHrtCount = prvCountHrtTasks();
    frame_overhead_x100 = prvPercentageX100(frame.ulSchedulerCycles, frame.ulTotalCycles);
    frame_overhead_pct_whole = frame_overhead_x100 / 100u;
    frame_overhead_pct_frac = frame_overhead_x100 % 100u;

    printf("[TT_FRAME_METRIC] frame=%u tick_start=%u tick_end=%u sched_us=%u total_us=%u "
           "cpu_overhead_pct=%u.%02u\n",
           (unsigned)frame.ulFrameIndex, (unsigned)frame.xStartTick, (unsigned)frame.xEndTick,
           (unsigned)prvCyclesToUs(frame.ulSchedulerCycles),
           (unsigned)prvCyclesToUs(frame.ulTotalCycles), (unsigned)frame_overhead_pct_whole,
           (unsigned)frame_overhead_pct_frac);

    /* Print per-task runtime/jitter data. */
    for (uint16_t i = 0u; i < usTaskCount; i++)
    {
        TT_TaskMetricsFrame_t *m = &task_metrics[i];
        uint32_t runtime_us = prvCyclesToUs(m->ulRuntimeCycles);
        const char *jitter_status;

        if (task_types[i] == TT_HRT)
        {
            jitter_status = (m->ucJitterSamples == 0u) ? "NO_SAMPLE"
                            : (m->xJitterMaxTicks <= (TickType_t)TT_MAX_RELEASE_JITTER_TICKS)
                                ? "PASS"
                                : "FAIL";

            printf("[TT_TASK_METRIC] frame=%u minor=%u task=%u type=HRT runs=%u runtime_us=%u "
                   "jitter_ticks=%u status=%s\n",
                   (unsigned)frame.ulFrameIndex, (unsigned)m->ucLastMinorFrame, (unsigned)i,
                   (unsigned)m->usReleaseCount, (unsigned)runtime_us, (unsigned)m->xJitterMaxTicks,
                   jitter_status);
        }
        else
        {
            printf("[TT_TASK_METRIC] frame=%u minor=%u task=%u type=SRT runs=%u runtime_us=%u "
                   "jitter_ticks=NA status=PASS\n",
                   (unsigned)frame.ulFrameIndex, (unsigned)m->ucLastMinorFrame, (unsigned)i,
                   (unsigned)m->usReleaseCount, (unsigned)runtime_us);
        }
    }

    /* Print frame-level requirements checks. */
    printf("[TT_REQ] frame=%u release_jitter_le_%u_tick=%s xMaxJitterTicks=%u\n",
           (unsigned)frame.ulFrameIndex, (unsigned)TT_MAX_RELEASE_JITTER_TICKS,
           (frame.xMaxJitterTicks <= (TickType_t)TT_MAX_RELEASE_JITTER_TICKS) ? "PASS" : "FAIL",
           (unsigned)frame.xMaxJitterTicks);

    if (usTaskCount <= (uint16_t)TT_CPU_OVERHEAD_TASK_LIMIT)
    {
        printf("[TT_REQ] frame=%u cpu_overhead_le_%u_pct=%s value_pct=%u.%02u tasks=%u hrt=%u\n",
               (unsigned)frame.ulFrameIndex, (unsigned)TT_CPU_OVERHEAD_MAX_PCT,
               ((frame_overhead_x100 / 100u) <= (uint32_t)TT_CPU_OVERHEAD_MAX_PCT) ? "PASS"
                                                                                   : "FAIL",
               (unsigned)frame_overhead_pct_whole, (unsigned)frame_overhead_pct_frac,
               (unsigned)usTaskCount, (unsigned)usHrtCount);
    }
    else
    {
        printf("[TT_REQ] frame=%u cpu_overhead_le_%u_pct=NOT_APPLICABLE tasks=%u limit=%u hrt=%u\n",
               (unsigned)frame.ulFrameIndex, (unsigned)TT_CPU_OVERHEAD_MAX_PCT, (unsigned)usTaskCount,
               (unsigned)TT_CPU_OVERHEAD_TASK_LIMIT, (unsigned)usHrtCount);
    }

    if (ulMetricsReportsDroppedCounter != 0u)
    {
        printf("[TT_REQ] frame=%u metrics_reports_dropped=%u\n", (unsigned)frame.ulFrameIndex,
               (unsigned)ulMetricsReportsDroppedCounter);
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
    if (xMetricsSummaryValid == pdTRUE)
    {
        *out_summary = xMetricsSummary;
        rc = pdPASS;
    }
    taskEXIT_CRITICAL();

    return rc;
}

/* Enable/disable printing of metrics in the drain task.
 * Disabling also clears any pending report. */
void vTTSetMetricsPrintEnabled(BaseType_t ucEnable)
{
    /* Enable/disable printf drain at runtime. */
    taskENTER_CRITICAL();
    if(ucEnable == pdTRUE)
    {
        xMetricsPrintEnabled = pdTRUE;
    }
    else
    {
        xMetricsPrintEnabled = pdFALSE;
        xMetricsReportPending = pdFALSE;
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
    if ((xScheduler.xConfigured == pdTRUE) && (xScheduler.cfg != NULL) && (id < xScheduler.usTaskCount) &&
        (xScheduler.cfg[id].pcTaskName != NULL))
    {
        name = xScheduler.cfg[id].pcTaskName;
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
BaseType_t xTTConfigureScheduler(const TT_TaskCfg *cfg, uint16_t usTaskCount,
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
        return prvFailCfg(TT_ERR_CFG_NULL, TT_TASK_ID_NA, out_error);
    }

    if ((usTaskCount == 0u) || (usTaskCount > TT_MAX_TASKS))
    {
        return prvFailCfg(TT_ERR_CFG_TASK_COUNT, TT_TASK_ID_NA, out_error);
    }

    memset(hrt_count_per_sf, 0, sizeof(hrt_count_per_sf));

    /* Validate each task and count HRT/SRT limits. */
    for (uint16_t i = 0u; i < usTaskCount; i++)
    {
        if (cfg[i].xTaskType == TT_HRT)
        {
            if (cfg[i].usSubframeId >= TT_SUBFRAME_COUNT)
            {
                return prvFailCfg(TT_ERR_CFG_SUBFRAME_ID, i, out_error);
            }

            if (cfg[i].ulEndUs <= cfg[i].ulStartUs)
            {
                return prvFailCfg(TT_ERR_CFG_TIME_ORDER, i, out_error);
            }

            if (cfg[i].ulEndUs > TT_MAJOR_US)
            {
                return prvFailCfg(TT_ERR_CFG_TIME_BOUNDS, i, out_error);
            }

            hrt_count_per_sf[cfg[i].usSubframeId]++;
            if (hrt_count_per_sf[cfg[i].usSubframeId] > TT_MAX_HRT_PER_SUBFRAME)
            {
                return prvFailCfg(TT_ERR_CFG_TOO_MANY_HRT_IN_SUBFRAME, i, out_error);
            }
        }
        else
        {
            srt_count++;
            if (srt_count > TT_MAX_SRT)
            {
                return prvFailCfg(TT_ERR_CFG_TOO_MANY_SRT, i, out_error);
            }
        }
    }

    /* Rebuild scheduler state atomically. */
    taskENTER_CRITICAL();

    xScheduler.xConfigured = pdFALSE;
    xScheduler.sRunningTaskIdx = -1;

    for (uint16_t i = 0u; i < TT_MAX_TASKS; i++)
    {
        saved_handles[i] = xRuntimeTiming[i].xHandle;
    }

    memset(&xScheduler, 0, sizeof(xScheduler));
    memset(xRuntimeTiming, 0, sizeof(xRuntimeTiming));
    for (uint16_t i = 0u; i < TT_MAX_TASKS; i++)
    {
        xRuntimeTiming[i].xHandle = saved_handles[i];
    }
    memset((void *)ulKillMask, 0, sizeof(ulKillMask));
    prvResetAllMetrics();

    /* Keep an internal copy: caller may pass stack-allocated configs. */
    (void)memcpy(xCfgCopy, cfg, ((size_t)usTaskCount) * sizeof(TT_TaskCfg));
    xScheduler.cfg = xCfgCopy;
    xScheduler.xRuntimeTiming = xRuntimeTiming;
    xScheduler.usTaskCount = usTaskCount;
    xScheduler.sRunningTaskIdx = -1;
    xScheduler.idle = 1u;

    /* Build runtime records and timeline lists. */
    for (uint16_t i = 0; i < usTaskCount; i++)
    {
        xScheduler.xRuntimeTiming[i].eState = RT_INACTIVE;
        xScheduler.xRuntimeTiming[i].xTaskType = xScheduler.cfg[i].xTaskType;
        xScheduler.xRuntimeTiming[i].xRunTimingActive = pdFALSE;

        xScheduler.xRuntimeTiming[i].xStartTick = prvUsToTicksCeil(xScheduler.cfg[i].ulStartUs);
        xScheduler.xRuntimeTiming[i].xEndTick = prvUsToTicksCeil(xScheduler.cfg[i].ulEndUs);

        /* Reject windows that collapse after tick quantization. */
        if ((xScheduler.cfg[i].xTaskType == TT_HRT) &&
            (xScheduler.xRuntimeTiming[i].xEndTick <= xScheduler.xRuntimeTiming[i].xStartTick))
        {
            taskEXIT_CRITICAL();
            return prvFailCfg(TT_ERR_CFG_TIME_ORDER, i, out_error);
        }

        if (xScheduler.cfg[i].xTaskType == TT_HRT)
        {
            TT_SubframeHrtList_t *L = &xScheduler.table.hrt[xScheduler.cfg[i].usSubframeId];
            L->ucTaskIdx[L->ucCount++] = (uint8_t)i;
        }
        else
        {
            xScheduler.srt.ucTaskIdx[xScheduler.srt.count++] = (uint8_t)i;
        }
    }

    /* Sort each subframe by start time and verify no overlaps. */
    for (uint8_t sf = 0; sf < TT_SUBFRAME_COUNT; sf++)
    {
        if (xScheduler.table.hrt[sf].ucCount > 1u)
        {
            prvSortSubframeList(sf);
        }

        /* Enforce non-overlapping HRT slots inside each subframe. */
        TickType_t prev_end = 0u;
        uint8_t has_prev = 0u;
        TT_SubframeHrtList_t *L = &xScheduler.table.hrt[sf];
        for (uint8_t p = 0u; p < L->ucCount; p++)
        {
            uint16_t idx = (uint16_t)L->ucTaskIdx[p];
            if ((has_prev != 0u) && (xScheduler.xRuntimeTiming[idx].xStartTick < prev_end))
            {
                taskEXIT_CRITICAL();
                return prvFailCfg(TT_ERR_CFG_TIME_ORDER, idx, out_error);
            }
            prev_end = xScheduler.xRuntimeTiming[idx].xEndTick;
            has_prev = 1u;
        }

        xScheduler.cursor.ucNextHrtPos[sf] = 0u;
    }

    xScheduler.srt.ucSrtPos = 0u;
    xScheduler.xConfigured = pdTRUE;
    taskEXIT_CRITICAL();
    return pdPASS;
}

/* Configure scheduler without returning a detailed error code. */
void vTTConfigureScheduler(const TT_TaskCfg *cfg, uint16_t usTaskCount)
{
    /* Convenience wrapper that ignores detailed error codes. */
    (void)xTTConfigureScheduler(cfg, usTaskCount, NULL);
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
    if (xScheduler.xConfigured == pdFALSE)
    {
        vTTErrorHook(TT_ERR_RT_NOT_CONFIGURED, TT_TASK_ID_NA, xTaskGetTickCount());
        return;
    }

    prvEnableCycleCounter();
    prvResetAllMetrics();

    /* Persistent static tasks are created once and then released by notification. */
    for (uint16_t i = 0u; i < xScheduler.usTaskCount; i++)
    {
        xScheduler.xRuntimeTiming[i].eState = RT_INACTIVE;
        vKillClear(i);
        xScheduler.xRuntimeTiming[i].xRunTimingActive = pdFALSE;
        xScheduler.xRuntimeTiming[i].ucLastReleaseMinorFrame = 0u;

        if (xScheduler.xRuntimeTiming[i].xHandle == NULL)
        {
            usTaskIds[i] = i;
            xScheduler.xRuntimeTiming[i].xHandle = xTTCreateTaskStatic(
                prvWorkerTask, xScheduler.cfg[i].pcTaskName, TT_TASK_STACK_WORDS, &usTaskIds[i],
                xScheduler.xRuntimeTiming[i].xTaskType, xTaskStacks[i], &xTaskTcbs[i]);
            configASSERT(xScheduler.xRuntimeTiming[i].xHandle != NULL);
        }

        /* Keep priorities aligned with configured task xTaskType across reconfigurations. */
        if (xScheduler.xRuntimeTiming[i].xTaskType == TT_HRT)
        {
            vTaskPrioritySet(xScheduler.xRuntimeTiming[i].xHandle, TT_HRT_PRIORITY);
        }
        else
        {
            vTaskPrioritySet(xScheduler.xRuntimeTiming[i].xHandle, TT_SRT_PRIORITY);
        }
    }

    if (ucTTTraceHasSink() == 0u)
    {
        vTTTraceSetSink(prvTTTraceSink, NULL);
    }

    /* Create trace drain task once.
     * The scheduler writes events into an in-memory ring; this task drains
     * the ring periodically and forwards records via vTTTraceEmit(). */
    if (xTraceDrainHandle == NULL)
    {
        xTraceDrainHandle =
            xTaskCreateStatic(vTTTraceDrainTask, "TT_TRACE", TT_TRACE_DRAIN_TASK_STACK_WORDS, NULL,
                              TT_TRACE_DRAIN_PRIORITY, xTraceDrainStack, &xTraceDrainTcb);
        configASSERT(xTraceDrainHandle != NULL);
    }

    /* Initialize timeline and per-frame metrics. */
    xScheduler.xMajorStartTick = xTaskGetTickCount();
    xScheduler.sRunningTaskIdx = -1;
    xScheduler.idle = 1u;

    xFramceActive.ulFrameIndex = 0u;
    xFramceActive.xStartTick = xScheduler.xMajorStartTick;
    xFramceActive.xEndTick = xScheduler.xMajorStartTick;
    xFramceActive.ulStartCycle = prvCurrentCycleTask();
    xFramceActive.ulSchedulerCycles = 0u;
    xFramceActive.ulTotalCycles = 0u;
    xFramceActive.xMaxJitterTicks = 0u;

    for (uint8_t sf = 0; sf < TT_SUBFRAME_COUNT; sf++)
    {
        xScheduler.cursor.ucNextHrtPos[sf] = 0u;
    }
    xScheduler.srt.ucSrtPos = 0u;
    /* First release happens on the first tick ISR after start, so offset
     * display base by one tick to keep traces starting at 0. */
    vTTTraceResetBase(xScheduler.xMajorStartTick + 1u);
}

/* Accumulate scheduling overhead cycles for this frame (ISR).
 * Captures the cost of scheduler logic itself. */
static inline void vTTAccumulateSchedulerCyclesFromISR(TickType_t xNow,
                                                         uint32_t ulSchedBeginCycle)
{
    /* Accumulate scheduler ISR cost in cycles for this frame. */
    xFramceActive.ulSchedulerCycles += (prvTickToCycleFromISR(xNow) - ulSchedBeginCycle);
}

/* Handle the major-frame boundary (ISR).
 * What it does:
 * - Forces termination of any task that is still running.
 * - Resets per-task state, cursor positions, and frame metrics.
 * Goal: start each major frame with a clean slate. */
static BaseType_t prvTTHandleMajorFrameBoundaryFromISR(TickType_t xNow, uint32_t ulSchedBeginCycle)
{
    /* Major frame boundary: force-kill unfinished tasks and reset state. */
    if (xScheduler.sRunningTaskIdx >= 0)
    {
        uint16_t idx = (uint16_t)xScheduler.sRunningTaskIdx;

        if (xScheduler.xRuntimeTiming[idx].eState == RT_DONE)
        {
            /* Task already completed before frame edge; do not emit a false kill. */
            if (xScheduler.xRuntimeTiming[idx].xTaskType == TT_SRT)
            {
                vSrtToNextTask();
            }
        }
        else
        {
            /* Force termination at major-frame boundary. */
            prvMetricsRecordRuntimeStop(idx, prvTickToCycleFromISR(xNow));
            vKillSet(idx);
            xScheduler.xRuntimeTiming[idx].eState = RT_KILLED;
            vTTTraceLogFromISR(TT_TRACE_FORCED_TERMINATION, idx, TT_TERM_FRAME_BOUNDARY);

            if (xScheduler.xRuntimeTiming[idx].xTaskType == TT_SRT)
            {
                vSrtToNextTask();
            }
        }
    }

    /* Reset task states for the next major frame.
     * Keep kill-pending tasks untouched until they acknowledge in task context. */
    for (uint16_t i = 0u; i < xScheduler.usTaskCount; i++)
    {
        BaseType_t kill_pending = ((xScheduler.xRuntimeTiming[i].eState == RT_KILLED) || (xIsKillSet(i) == pdTRUE)) ? pdTRUE : pdFALSE;

        /* Runtime timing is always closed at boundary handling. */
        xScheduler.xRuntimeTiming[i].xRunTimingActive = pdFALSE;

        if (kill_pending != pdFALSE)
        {
            continue;
        }

        xScheduler.xRuntimeTiming[i].eState = RT_INACTIVE;
        vKillClear(i);
    }

    vTTAccumulateSchedulerCyclesFromISR(xNow, ulSchedBeginCycle);
    /* Snapshot metrics and start next frame timing. */

    prvMetricsFinalizeFrameFromISR(xNow, prvTickToCycleFromISR(xNow));

    xScheduler.xMajorStartTick = xNow;
    xScheduler.sRunningTaskIdx = -1;

    for (uint8_t sf = 0u; sf < TT_SUBFRAME_COUNT; sf++)
    {
        xScheduler.cursor.ucNextHrtPos[sf] = 0u;
    }
    xScheduler.srt.ucSrtPos = 0u;

    /* Enter idle state if nothing is running. */
    if (xScheduler.idle == 0u)
    {
        vTTTraceLogFromISR(TT_TRACE_IDLE_START, 0u, 0u);
        xScheduler.idle = 1u;
    }

    if (xMetricsReportPending == pdTRUE)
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
    if (xScheduler.sRunningTaskIdx < 0)
    {
        return;
    }

    uint16_t idx = (uint16_t)xScheduler.sRunningTaskIdx;

    if (xScheduler.xRuntimeTiming[idx].xTaskType == TT_HRT)
    {
        TickType_t xEndAbs = xScheduler.xMajorStartTick + xScheduler.xRuntimeTiming[idx].xEndTick;

        /* If HRT exceeded its end window, force termination. */
        if ((xScheduler.xRuntimeTiming[idx].eState == RT_RUNNING) && (xNow >= xEndAbs))
        {
            prvMetricsRecordRuntimeStop(idx, prvTickToCycleFromISR(xNow));
            vKillSet(idx);
            xScheduler.xRuntimeTiming[idx].eState = RT_KILLED;
            vTTTraceLogFromISR(TT_TRACE_DEADLINE_MISS, idx, (uint16_t)xScheduler.xRuntimeTiming[idx].xEndTick);
            vTTTraceLogFromISR(TT_TRACE_FORCED_TERMINATION, idx, TT_TERM_DEADLINE_MISS);
            vTTErrorHook(TT_ERR_RT_DEADLINE_MISS, idx, xNow);
            xScheduler.sRunningTaskIdx = -1;
            return;
        }
    }

    /* If task completed, clear running slot and advance SRT if needed. */
    if (xScheduler.xRuntimeTiming[idx].eState == RT_DONE)
    {
        xScheduler.sRunningTaskIdx = -1;
        if (xScheduler.xRuntimeTiming[idx].xTaskType == TT_SRT)
        {
            vSrtToNextTask();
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
    TT_SubframeHrtList_t *list = &xScheduler.table.hrt[sf];
    uint8_t pos = xScheduler.cursor.ucNextHrtPos[sf];
    BaseType_t cpu_busy = (xScheduler.sRunningTaskIdx >= 0) ? pdTRUE : pdFALSE;

    if (pos >= list->ucCount)
    {
        return pdFALSE; // no task to dispatch
    }

    uint16_t idx = (uint16_t)list->ucTaskIdx[pos];
    TickType_t xStartAbs = xScheduler.xMajorStartTick + xScheduler.xRuntimeTiming[idx].xStartTick;    

    // Preemption: if CPU busy and task start time arrived
    if (cpu_busy && (xNow >= xStartAbs))
    {
        uint16_t running_idx = (uint16_t)xScheduler.sRunningTaskIdx;
        if (xScheduler.xRuntimeTiming[running_idx].xTaskType == TT_SRT)
        {
            prvMetricsRecordRuntimeStop(running_idx, prvTickToCycleFromISR(xNow));
            vKillSet(running_idx);
            xScheduler.xRuntimeTiming[running_idx].eState = RT_KILLED;
            vTTTraceLogFromISR(TT_TRACE_FORCED_TERMINATION, running_idx, TT_TERM_PREEMPTED_BY_HRT);
            xScheduler.sRunningTaskIdx = -1;
            vSrtToNextTask();
        }
    }

    cpu_busy = (xScheduler.sRunningTaskIdx >= 0) ? pdTRUE : pdFALSE;
    // If CPU busy or task start time not reached → do not dispatch
    if (cpu_busy || (xNow < xStartAbs))
    {
        return pdFALSE;
    }

    // Dispatch the task
    {
        BaseType_t xHigherPriorityTaskWoken = pdFALSE;
        xScheduler.cursor.ucNextHrtPos[sf] = (uint8_t)(pos + 1u);
        
        if (prvTTReleaseTaskFromISR(idx, sf, &xHigherPriorityTaskWoken) == pdPASS)
        {
            portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
        }
    }

    vTTAccumulateSchedulerCyclesFromISR(xNow, ulSchedBeginCycle);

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
        TT_SubframeHrtList_t *pxList = &xScheduler.table.hrt[sf_idx];
        uint8_t pos = xScheduler.cursor.ucNextHrtPos[sf_idx];

        for (; pos < pxList->ucCount; pos++)
        {
            uint16_t idx = (uint16_t)pxList->ucTaskIdx[pos];
            TickType_t xStartAbs = xScheduler.xMajorStartTick + xScheduler.xRuntimeTiming[idx].xStartTick;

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
    if ((xScheduler.sRunningTaskIdx >= 0) || (xScheduler.srt.count == 0u) ||
        (prvTTWithinSrtGuardBand(sf, xNow) != 0u))
    {
        /* If we just became idle, emit an idle-start trace. */
        if ((xScheduler.sRunningTaskIdx < 0) && (xScheduler.idle == 0u))
        {
            vTTTraceLogFromISR(TT_TRACE_IDLE_START, 0u, 0u);
            xScheduler.idle = 1u;
        }
        return;
    }

    uint16_t idx = (uint16_t)xScheduler.srt.ucTaskIdx[xScheduler.srt.ucSrtPos];
    if (xScheduler.xRuntimeTiming[idx].eState == RT_KILLED)
    {
        return;
    }

    {
        uint16_t idx = (uint16_t)xScheduler.srt.ucTaskIdx[xScheduler.srt.ucSrtPos];
        BaseType_t xHigherPriorityTaskWoken = pdFALSE;

        if (xScheduler.xRuntimeTiming[idx].eState != RT_KILLED)
        {
            if (prvTTReleaseTaskFromISR(idx, sf, &xHigherPriorityTaskWoken) == pdPASS)
            {
                portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
            }
            return;
        }

        vSrtToNextTask();
    }

    /* No runnable SRT found; remain idle. */
    if (xScheduler.idle == 0u)
    {
        vTTTraceLogFromISR(TT_TRACE_IDLE_START, 0u, 0u);
        xScheduler.idle = 1u;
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
    uint32_t ulSchedBeginCycle = prvTickToCycleFromISR(xNow);

    /* If not configured, do nothing. */
    if (xScheduler.xConfigured == pdFALSE)
    {
        return;
    }

    {
        TickType_t xDelta = xNow - xScheduler.xMajorStartTick;
        TickType_t xMajorLen = prvMajorTicks();
        TickType_t xSubframeLen = prvSubframeTicks();

        /* Guard against invalid time settings. */
        if ((xMajorLen == 0u) || (xSubframeLen == 0u))
        {
            vTTErrorHook(TT_ERR_CFG_TIME_BOUNDS, TT_TASK_ID_NA, xNow);
            vTTAccumulateSchedulerCyclesFromISR(xNow, ulSchedBeginCycle);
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

    vTTAccumulateSchedulerCyclesFromISR(xNow, ulSchedBeginCycle);
}
