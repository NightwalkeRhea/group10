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

#ifndef TT_TRACE_H
#define TT_TRACE_H

#include "FreeRTOS.h"
#include "task.h"
#include "tt_config.h"
#include <stdint.h>

/* Trace output mode constants. */
#define TT_TRACE_MODE_BUFFER_ONLY  ( 0u )
#define TT_TRACE_MODE_PRINTF_DRAIN ( 1u )

#ifndef TT_TRACE_MODE
    #define TT_TRACE_MODE TT_TRACE_MODE_PRINTF_DRAIN
#endif

typedef enum
{
    TT_TRACE_TASK_RELEASED = 1u,
    TT_TRACE_TASK_START,
    TT_TRACE_TASK_COMPLETED,
    TT_TRACE_DEADLINE_MISS,
    TT_TRACE_FORCED_TERMINATION,
    TT_TRACE_IDLE_START,
    TT_TRACE_IDLE_END,
    /* Internal ordering marker used to drain frame metrics at frame boundary. */
    TT_TRACE_METRICS_MARKER
} TT_TraceEventType;

typedef enum
{
    TT_TERM_NONE = 0u,
    TT_TERM_DEADLINE_MISS = 1u,
    TT_TERM_FRAME_BOUNDARY = 2u,
    TT_TERM_PREEMPTED_BY_HRT = 3u
} TT_TerminationReason;

typedef struct
{
    uint16_t tick_percentage; /* 0.0-100.0% of the tick elapsed at event time. */
    TickType_t tick;
    uint16_t task_id;
    uint8_t event;
    uint16_t info;
} TT_TraceEvent;

void vSetSystemSystickReload(uint32_t reload);

/* Log events from task and ISR context. */
void vTTTraceLog(TT_TraceEventType event, uint16_t task_id, uint16_t info);
void vTTTraceLogFromISR(TT_TraceEventType event, uint16_t task_id, uint16_t info);

/* Ring-buffer access helpers. */
uint8_t ucTTTraceGet(TT_TraceEvent *out_event);
void vTTTraceClear(void);

/* Optional sink callback and drain task API. */
typedef void (*TT_TraceSinkFn)(const TT_TraceEvent *event, void *context);
void vTTTraceSetSink(TT_TraceSinkFn sink_fn, void *context);
uint8_t ucTTTraceHasSink(void);
void vTTTraceDrainTask(void *arg);

#endif /* TT_TRACE_H */
