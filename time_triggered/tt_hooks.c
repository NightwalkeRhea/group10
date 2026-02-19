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
#include "tt_error_handling.h"

#include <stdio.h>

/* Scheduler hook helpers:
 * - default error hook forwarding
 * - trace event-to-string formatting
 * - default printable trace sink */

/* =========================
 *  FreeRTOS error hook
 * ========================= */
/* Weak default error hook used by the scheduler.
 * Current behavior: store the error in the shared error module.
 * Can be overridden by the application to add custom handling. */
__attribute__((weak)) void vTTErrorHook(TT_ErrorCode code, uint16_t task_id, TickType_t tick)
{
    vTTRaiseErrorFromISR(code, task_id, tick, 0u);
}

/* Map a trace event enum to a compact printable name. */
static const char *prvTraceEventName(TT_TraceEventType event)
{
    switch (event)
    {
        case TT_TRACE_TASK_RELEASED:
            return "RELEASED";
        case TT_TRACE_TASK_START:
            return "START";
        case TT_TRACE_TASK_COMPLETED:
            return "COMPLETED";
        case TT_TRACE_DEADLINE_MISS:
            return "DEADLINE_MISS";
        case TT_TRACE_FORCED_TERMINATION:
            return "FORCED_TERMINATION";
        case TT_TRACE_IDLE_START:
            return "IDLE_START";
        case TT_TRACE_IDLE_END:
            return "IDLE_END";
        default:
            return "UNKNOWN";
    }
}

/* Map forced-termination reason code to printable text. */
static const char *prvTerminationReasonName(uint16_t reason)
{
    switch ((TT_TerminationReason)reason)
    {
        case TT_TERM_DEADLINE_MISS:
            return "DEADLINE_MISS";
        case TT_TERM_FRAME_BOUNDARY:
            return "FRAME_BOUNDARY";
        case TT_TERM_PREEMPTED_BY_HRT:
            return "PREEMPTED_BY_HRT";
        case TT_TERM_NONE:
        default:
            return "NONE";
    }
}

static TickType_t xTraceBaseTick = 0u;
static uint8_t ucTraceBaseSet = 0u;

/* Convert absolute tick to display-relative tick.
 * First call lazily sets the base tick. */
static TickType_t prvTraceDisplayTick(TickType_t tick)
{
    if (ucTraceBaseSet == 0u)
    {
        xTraceBaseTick = tick;
        ucTraceBaseSet = 1u;
    }

    return (tick - xTraceBaseTick);
}

#if ( TT_TRACE_MODE == TT_TRACE_MODE_PRINTF_DRAIN )
#ifndef TT_TRACE_TICK_FORMAT
    #define TT_TRACE_TICK_FORMAT (0u)
#endif

/* Print common tick prefix with tick.xxx precision. */
static void prvTracePrintTickPrefixWithSubtick(const TT_TraceEvent *event)
{
    printf("[ tick:%u.%03u ] ",
           (unsigned)prvTraceDisplayTick(event->tick),
           (unsigned)event->tick_percentage);
}

/* Print common tick prefix with tick-only precision. */
static void prvTracePrintTickPrefixTickOnly(const TT_TraceEvent *event)
{
    printf("[ tick:%u ] ",
           (unsigned)prvTraceDisplayTick(event->tick));
}

/* Select tick prefix format:
 * - TT_TRACE_TICK_FORMAT=0 -> tick.xxx
 * - TT_TRACE_TICK_FORMAT=1 -> tick
 * Any other value falls back to tick.xxx. */
static void prvTracePrintPrefix(const TT_TraceEvent *event)
{
#if ( TT_TRACE_TICK_FORMAT == 1u )
    prvTracePrintTickPrefixTickOnly(event);
#else
    prvTracePrintTickPrefixWithSubtick(event);
#endif
}
#endif

/* Set/refresh the trace display base tick.
 * Used to keep output easy to read around runtime transitions. */
void vTTTraceResetBase(TickType_t xBaseTick)
{
    taskENTER_CRITICAL();
    xTraceBaseTick = xBaseTick;
    ucTraceBaseSet = 1u;
    taskEXIT_CRITICAL();
}

/* Optional trace export hook.
 * Called by the trace drain task to emit a human-readable log line.
 * In print mode it emits one line per event; otherwise it is a no-op. */
void vTTTraceEmit(const TT_TraceEvent *event)
{
#if ( TT_TRACE_MODE == TT_TRACE_MODE_PRINTF_DRAIN )
    TT_TraceEventType type;
    const char *task_name;

    if (event == NULL)
    {
        return;
    }

    type = (TT_TraceEventType)event->event;
    task_name = ((type == TT_TRACE_IDLE_START) || (type == TT_TRACE_IDLE_END)) ?
                "IDLE" :
                pcTTGetTaskName(event->task_id);

    if (type == TT_TRACE_FORCED_TERMINATION)
    {
        prvTracePrintPrefix(event);
        printf("task=%s %s reason=%s\n",
               task_name,
               prvTraceEventName(type),
               prvTerminationReasonName(event->info));
    }
    else if (type == TT_TRACE_DEADLINE_MISS)
    {
        prvTracePrintPrefix(event);
        printf("task=%s %s deadline_tick=%u\n",
               task_name,
               prvTraceEventName(type),
               (unsigned)event->info);
    }
    else
    {
        prvTracePrintPrefix(event);
        printf("task=%s %s\n",
               task_name,
               prvTraceEventName(type));
    }
#else
    (void)event;
#endif
}
