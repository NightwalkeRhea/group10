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

#include "tt_trace.h"
#include <stddef.h>

__attribute__((weak)) void vTTMetricsDrain(void)
{
}

static TT_TraceEvent tt_trace_buf[TT_TRACE_LEN];
static volatile uint16_t tt_trace_head = 0;
static volatile uint16_t tt_trace_tail = 0;
static TT_TraceSinkFn tt_sink = NULL;   //  trace-sink callback pointer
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
/* Fast event capture in ring buffer */
void vTTTraceLog(TT_TraceEventType event, uint16_t task_id, uint16_t info)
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

void vTTTraceLogFromISR(TT_TraceEventType event, uint16_t task_id, uint16_t info)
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

uint8_t ucTTTraceGet(TT_TraceEvent *out_event)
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

void vTTTraceClear(void)
{
    taskENTER_CRITICAL();
    tt_trace_head = 0;
    tt_trace_tail = 0;
    taskEXIT_CRITICAL();
}

/* Configure optional sink used by the drain task. */
void vTTTraceSetSink(TT_TraceSinkFn sink_fn, void *context)
{
    taskENTER_CRITICAL();
    tt_sink = sink_fn;
    tt_sink_ctx = context;
    taskEXIT_CRITICAL();
}

/* Returns a uint8_t that is 1 if the global tt_sink pointer is non-NULL and 0 otherwise. 
 * The check is performed inside a critical section (taskENTER_CRITICAL/taskEXIT_CRITICAL)
 * as part of the sink-introspection API for safe default sink behavior. */
uint8_t ucTTTraceHasSink(void)
{
    uint8_t has_sink;

    taskENTER_CRITICAL();
    has_sink = (tt_sink != NULL) ? 1u : 0u;
    taskEXIT_CRITICAL();

    return has_sink;
}

/* Low-priority drain task that forwards records to the configured sink. */
void vTTTraceDrainTask(void *arg)
{
    (void)arg;

    for (;;)
    {
        TT_TraceEvent ev;
        uint8_t had_event = ucTTTraceGet(&ev);

        if (had_event != 0u)
        {
            if ((TT_TraceEventType)ev.event == TT_TRACE_METRICS_MARKER)
            {
                /* Keep metrics aligned with the trace timeline. */
                vTTMetricsDrain();
            }
            else if (tt_sink != NULL)
            {
                tt_sink(&ev, tt_sink_ctx);
            }
        }
        else
        {
            vTTMetricsDrain();
            vTaskDelay((TickType_t)TT_TRACE_DRAIN_PERIOD_TICKS);
        }
    }
}


/* NOTE FOR THE TEAMMATES: 
Keep printf() for QEMU/testing only.
For deterministic runs, 
use a compile-time switch and emit compact binary records (or very small fixed-format text) instead of full printf.
*/
