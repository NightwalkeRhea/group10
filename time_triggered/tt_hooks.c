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

/* =========================
 *  FreeRTOS hook functions
 * ========================= */

__attribute__((weak)) void vTT_ErrorHook(TT_ErrorCode code, uint16_t task_id, TickType_t tick)
{
    TT_RaiseErrorFromISR(code, task_id, tick, 0u);
}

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

static TickType_t prvTraceDisplayTick(TickType_t tick)
{
    if (ucTraceBaseSet == 0u)
    {
        xTraceBaseTick = tick;
        ucTraceBaseSet = 1u;
    }

    return (tick - xTraceBaseTick);
}

void vTT_TraceResetBase(TickType_t xBaseTick)
{
    taskENTER_CRITICAL();
    xTraceBaseTick = xBaseTick;
    ucTraceBaseSet = 1u;
    taskEXIT_CRITICAL();
}

/* Optional trace export hook.
 * Called by the trace drain task to emit a human-readable log line. */
void vTT_TraceEmit(const TT_TraceEvent *event)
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
                pcTT_GetTaskName(event->task_id);

    if (type == TT_TRACE_FORCED_TERMINATION)
    {
        printf("[ %u ] task=%s %s reason=%s\n",
               (unsigned)prvTraceDisplayTick(event->tick),
               task_name,
               prvTraceEventName(type),
               prvTerminationReasonName(event->info));
    }
    else if (type == TT_TRACE_DEADLINE_MISS)
    {
        printf("[ %u ] task=%s %s deadline_tick=%u\n",
               (unsigned)prvTraceDisplayTick(event->tick),
               task_name,
               prvTraceEventName(type),
               (unsigned)event->info);
    }
    else
    {
        printf("[ %u ] task=%s %s\n",
               (unsigned)prvTraceDisplayTick(event->tick),
               task_name,
               prvTraceEventName(type));
    }
#else
    (void)event;
#endif
}
