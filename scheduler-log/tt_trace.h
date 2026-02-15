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

#ifndef TT_TRACE_H
#define TT_TRACE_H

#include "FreeRTOS.h"
#include "task.h"
#include "tt_config.h"
#include <stdint.h>

/* Two trace output modes:
 * BUFFER_ONLY: keep events in ring buffer, no formatted printing.
 * PRINTF_DRAIN: drain and format events for QEMU/test visibility. */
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
    TickType_t tick;
    uint16_t task_id;
    uint8_t event;
    uint16_t info;
} TT_TraceEvent;

void vTTTraceLog(TT_TraceEventType event, uint16_t task_id, uint16_t info);
void vTTTraceLogFromISR(TT_TraceEventType event, uint16_t task_id, uint16_t info);

uint8_t ucTTTraceGet(TT_TraceEvent *out_event);
void vTTTraceClear(void);

/* Optional sink callback and low-priority drain task API. */
typedef void (*TT_TraceSinkFn)(const TT_TraceEvent *event, void *context);
void vTTTraceSetSink(TT_TraceSinkFn sink_fn, void *context);
uint8_t ucTTTraceHasSink(void);
void vTTTraceDrainTask(void *arg);

#endif /* TT_TRACE_H */
