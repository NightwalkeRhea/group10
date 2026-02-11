#ifndef TT_TRACE_H
#define TT_TRACE_H

#include "FreeRTOS.h"
#include "task.h"
#include "tt_config.h"
#include <stdint.h>

typedef enum
{
    TT_TRACE_TASK_START = 0,
    TT_TRACE_TASK_END,
    TT_TRACE_DEADLINE_MISS,
    TT_TRACE_FORCED_TERMINATION,
    TT_TRACE_IDLE_START,
    TT_TRACE_IDLE_END
} TT_TraceEventType;

typedef enum
{
    TT_TERM_NONE = 0u,
    TT_TERM_FRAME_BOUNDARY = 1u,
    TT_TERM_PREEMPTED_BY_HRT = 2u,
    TT_TERM_DEADLINE_MISS = 3u
} TT_TerminationReason;

typedef struct
{
    TickType_t tick;
    uint16_t task_id;
    uint8_t event;
    uint16_t info;
} TT_TraceEvent;

void TT_TraceLog(TT_TraceEventType event, uint16_t task_id, uint16_t info);
void TT_TraceLogFromISR(TT_TraceEventType event, uint16_t task_id, uint16_t info);

uint8_t TT_TraceGet(TT_TraceEvent *out_event);
void TT_TraceClear(void);

#endif /* TT_TRACE_H */
