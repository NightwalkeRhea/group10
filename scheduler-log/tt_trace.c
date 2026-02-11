#include "tt_trace.h"
#include <stddef.h>

static TT_TraceEvent tt_trace_buf[TT_TRACE_LEN];
static volatile uint16_t tt_trace_head = 0;
static volatile uint16_t tt_trace_tail = 0;
static TT_TraceSinkFn tt_sink = NULL;
static void *tt_sink_ctx = NULL;

#ifndef TT_TRACE_DRAIN_PERIOD_TICKS
    /* To specify how often we want to drain */
    #define TT_TRACE_DRAIN_PERIOD_TICKS    ( 5u ) 
#endif

/* helper that returns the next trace index */
static inline uint16_t tt_trace_next(uint16_t v)
{
    return (uint16_t)((v + 1u) % TT_TRACE_LEN);
}

static void tt_trace_push(TT_TraceEvent ev)
{
    uint16_t next = tt_trace_next(tt_trace_head);
    if (next == tt_trace_tail)
    {
        tt_trace_tail = tt_trace_next(tt_trace_tail); // drop oldest
    }
    tt_trace_buf[tt_trace_head] = ev;
    tt_trace_head = next;
}

void TT_TraceLog(TT_TraceEventType event, uint16_t task_id, uint16_t info)
{
    TT_TraceEvent ev;
    ev.tick = xTaskGetTickCount();
    ev.task_id = task_id;
    ev.event = (uint8_t)event;
    ev.info = info;

    taskENTER_CRITICAL();
    tt_trace_push(ev);
    taskEXIT_CRITICAL();
}

void TT_TraceLogFromISR(TT_TraceEventType event, uint16_t task_id, uint16_t info)
{
    TT_TraceEvent ev;
    ev.tick = xTaskGetTickCountFromISR();
    ev.task_id = task_id;
    ev.event = (uint8_t)event;
    ev.info = info;

    UBaseType_t saved = taskENTER_CRITICAL_FROM_ISR();
    tt_trace_push(ev);
    taskEXIT_CRITICAL_FROM_ISR(saved);
}

uint8_t TT_TraceGet(TT_TraceEvent *out_event)
{
    if (out_event == NULL)
    {
        return 0u;
    }

    taskENTER_CRITICAL();
    if (tt_trace_head == tt_trace_tail)
    {
        taskEXIT_CRITICAL();
        return 0u;
    }

    *out_event = tt_trace_buf[tt_trace_tail];
    tt_trace_tail = tt_trace_next(tt_trace_tail);
    taskEXIT_CRITICAL();
    return 1u;
}

void TT_TraceClear(void)
{
    taskENTER_CRITICAL();
    tt_trace_head = 0;
    tt_trace_tail = 0;
    taskEXIT_CRITICAL();
}

/* NEW: Low priority sink task for periodic export. */
void TT_TraceSetSink(TT_TraceSinkFn sink_fn, void *context)
{
    taskENTER_CRITICAL();
    tt_sink = sink_fn;
    tt_sink_ctx = context;
    taskEXIT_CRITICAL();
}

/* NEW: Low priority drain task for periodic printing. */
void vTT_TraceDrainTask(void *arg)
{
    (void)arg;

    for (;;)
    {
        TT_TraceEvent ev;
        uint8_t had_event = TT_TraceGet(&ev);

        if ((had_event != 0u) && (tt_sink != NULL))
        {
            tt_sink(&ev, tt_sink_ctx);
        }
        else
        {
            vTaskDelay((TickType_t)TT_TRACE_DRAIN_PERIOD_TICKS);
        }
    }
}
