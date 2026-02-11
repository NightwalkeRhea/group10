#include "tt_scheduler.h"
#include "tt_error_handling.h"

#include <stdio.h>

/* =========================
 *  FreeRTOS hook functions
 * ========================= */

/* <<< MOVED HERE: error hook stays here */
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

/* Optional trace export hook.
 * Called by the trace drain task to emit a human-readable log line. */
void vTT_TraceEmit(const TT_TraceEvent *event)
{
    TT_TraceEventType type;

    if (event == NULL)
    {
        return;
    }

    type = (TT_TraceEventType)event->event;

    if (type == TT_TRACE_FORCED_TERMINATION)
    {
        printf("[ %lu ] task=%u %s reason=%s\n",
               (unsigned long)event->tick,
               (unsigned)event->task_id,
               prvTraceEventName(type),
               prvTerminationReasonName(event->info));
    }
    else if (type == TT_TRACE_DEADLINE_MISS)
    {
        printf("[ %lu ] task=%u %s deadline_tick=%u\n",
               (unsigned long)event->tick,
               (unsigned)event->task_id,
               prvTraceEventName(type),
               (unsigned)event->info);
    }
    else
    {
        printf("[ %lu ] task=%u %s\n",
               (unsigned long)event->tick,
               (unsigned)event->task_id,
               prvTraceEventName(type));
    }
}

/* <<< CHANGED: tick hook moved OUT of scheduler */
void vApplicationTickHook(void) { vTT_TickHook(); }
