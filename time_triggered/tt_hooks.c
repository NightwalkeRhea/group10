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
        case TT_TRACE_TASK_START:
            return "START";
        case TT_TRACE_TASK_END:
            return "END";
        case TT_TRACE_DEADLINE_MISS:
            return "DEADLINE_MISS";
        case TT_TRACE_FORCED_TERMINATION:
            return "FORCED_TERMINATION";
        case TT_TRACE_IDLE_START:
            return "IDLE_START";
        case TT_TRACE_IDLE_END:
            return "IDLE_END";
        case TT_TRACE_MAILBOX_WRITE:
            return "MAILBOX_WRITE";
        case TT_TRACE_MAILBOX_READ:
            return "MAILBOX_READ";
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

static TickType_t xTraceStartTicks[TT_MAX_TASKS];

static const char *prvMailboxName(uint16_t mailbox_id)
{
    switch (mailbox_id)
    {
        case 1u:
            return "RAW_INPUT";
        case 2u:
            return "FILTERED_INPUT";
        case 3u:
            return "LOCAL_REQUEST";
        case 4u:
            return "CAN_STATE";
        case 5u:
            return "OUTPUT_COMMAND";
        case 6u:
            return "DIAGNOSTICS";
        default:
            return "UNKNOWN_MBX";
    }
}

static const char *prvTraceTaskName(const TT_TraceEvent *event)
{
    TT_TraceEventType type = (TT_TraceEventType)event->event;

    if ((type == TT_TRACE_IDLE_START) || (type == TT_TRACE_IDLE_END))
    {
        return "IDLE";
    }

    return pcTT_GetTaskName(event->task_id);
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
    task_name = prvTraceTaskName(event);

    if ((type == TT_TRACE_TASK_START) && (event->task_id < TT_MAX_TASKS))
    {
        xTraceStartTicks[event->task_id] = event->tick;
    }

    if (type == TT_TRACE_FORCED_TERMINATION)
    {
        printf("[ %u ] task=%u(%s) %s reason=%s\n",
               (unsigned)event->tick,
               (unsigned)event->task_id,
               task_name,
               prvTraceEventName(type),
               prvTerminationReasonName(event->info));
    }
    else if (type == TT_TRACE_DEADLINE_MISS)
    {
        printf("[ %u ] task=%u(%s) %s deadline_tick=%u\n",
               (unsigned)event->tick,
               (unsigned)event->task_id,
               task_name,
               prvTraceEventName(type),
               (unsigned)event->info);
    }
    else if ((type == TT_TRACE_TASK_END) && (event->task_id < TT_MAX_TASKS))
    {
        TickType_t elapsed = event->tick - xTraceStartTicks[event->task_id];
        printf("[ %u ] task=%u(%s) %s dt=%u ticks\n",
               (unsigned)event->tick,
               (unsigned)event->task_id,
               task_name,
               prvTraceEventName(type),
               (unsigned)elapsed);
    }
    else if (type == TT_TRACE_MAILBOX_WRITE)
    {
        printf("[ %u ] task=%u(%s) %s mbx=%s\n",
               (unsigned)event->tick,
               (unsigned)event->task_id,
               task_name,
               prvTraceEventName(type),
               prvMailboxName(event->info));
    }
    else if (type == TT_TRACE_MAILBOX_READ)
    {
        uint16_t mailbox_id = (uint16_t)(event->info >> 8);
        uint16_t read_ok = (uint16_t)(event->info & 0xffu);

        printf("[ %u ] task=%u(%s) %s mbx=%s result=%s\n",
               (unsigned)event->tick,
               (unsigned)event->task_id,
               task_name,
               prvTraceEventName(type),
               prvMailboxName(mailbox_id),
               (read_ok != 0u) ? "UPDATED" : "NO_UPDATE");
    }
    else
    {
        printf("[ %u ] task=%u(%s) %s\n",
               (unsigned)event->tick,
               (unsigned)event->task_id,
               task_name,
               prvTraceEventName(type));
    }
#else
    (void)event;
#endif
}
