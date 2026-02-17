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

#include "tt_trace.h"
#include <stddef.h>

__attribute__((weak)) void vTTMetricsDrain(void)
{
}

static volatile uint32_t SystemSystickReload; /* For cycle-to-time conversion in trace. */

static TT_TraceEvent tt_trace_buf[TT_TRACE_LEN];
static volatile uint16_t tt_trace_head = 0;
static volatile uint16_t tt_trace_tail = 0;
/* Optional trace sink called by the drain task. */
static TT_TraceSinkFn tt_sink = NULL;
static void *tt_sink_ctx = NULL;

#ifndef TT_TRACE_DRAIN_PERIOD_TICKS
    /* Drain period (ticks) when no event is immediately available. */
    #define TT_TRACE_DRAIN_PERIOD_TICKS    ( 5u )
#endif

void vSetSystemSystickReload(uint32_t reload)
{
    taskENTER_CRITICAL();
    SystemSystickReload = (uint32_t)reload;
    taskEXIT_CRITICAL();
}

/* Return next ring-buffer index with wrap-around. */
static inline uint16_t tt_trace_next(uint16_t v)
{
    return (uint16_t)((v + 1u) % TT_TRACE_LEN);
}

/* Push one event; on overflow the oldest element is discarded. */
static void tt_trace_push(TT_TraceEvent ev)
{
    uint16_t next = tt_trace_next(tt_trace_head);
    if (next == tt_trace_tail)
    {
        tt_trace_tail = tt_trace_next(tt_trace_tail);
    }
    tt_trace_buf[tt_trace_head] = ev;
    tt_trace_head = next;
}


uint16_t xSysTickPercentage(void)
{
    uint32_t val;

    taskENTER_CRITICAL();
    val   = SysTick->VAL;            // Current SysTick counter (counts down)
    taskEXIT_CRITICAL();

    val = ((SystemSystickReload - val)*1000)/SystemSystickReload;
    return (uint16_t)val;
}


uint16_t xSysTickPercentageFromISR(void)
{
    uint32_t val;

    //UBaseType_t saved = taskENTER_CRITICAL_FROM_ISR();
    val   = SysTick->VAL; //most likely atomic on Cortex-M  
    //taskEXIT_CRITICAL_FROM_ISR(saved);
    val = ((SystemSystickReload - val)*1000)/SystemSystickReload;
    return (uint16_t)val;
}

/* Log one trace event from task context. */
void vTTTraceLog(TT_TraceEventType event, uint16_t task_id, uint16_t info)
{
    TT_TraceEvent ev;
    ev.tick_percentage = xSysTickPercentage(); /* DWT->CYCCNT is not reliable in task context due to preemption. */
    ev.tick = xTaskGetTickCount();
    ev.task_id = task_id;
    ev.event = (uint8_t)event;
    ev.info = info;

    taskENTER_CRITICAL();
    tt_trace_push(ev);
    taskEXIT_CRITICAL();
}

/* Log one trace event from ISR context. */
void vTTTraceLogFromISR(TT_TraceEventType event, uint16_t task_id, uint16_t info)
{
    TT_TraceEvent ev;
    ev.tick_percentage = xSysTickPercentageFromISR();
    ev.tick = xTaskGetTickCountFromISR();
    ev.task_id = task_id;
    ev.event = (uint8_t)event;
    ev.info = info;

    UBaseType_t saved = taskENTER_CRITICAL_FROM_ISR();
    tt_trace_push(ev);
    taskEXIT_CRITICAL_FROM_ISR(saved);
}

/* Pop one event from the ring buffer. Returns 1 on success, 0 if empty. */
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

/* Remove all pending trace events. */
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

/* Return 1 if a sink is configured, 0 otherwise. */
uint8_t ucTTTraceHasSink(void)
{
    uint8_t has_sink;

    taskENTER_CRITICAL();
    has_sink = (tt_sink != NULL) ? 1u : 0u;
    taskEXIT_CRITICAL();

    return has_sink;
}

/* Drain task: forwards events to sink and keeps metrics draining active. */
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
