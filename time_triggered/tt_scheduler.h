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

#ifndef TT_SCHEDULER_H
#define TT_SCHEDULER_H

#include "FreeRTOS.h"
#include "task.h"
#include "tt_trace.h"
#include <stdint.h>

/* =========================
 *  Public types
 * ========================= */
typedef enum
{
    TT_HRT = 0,
    TT_SRT = 1
} TT_TaskType;

typedef enum
{
    TT_ERR_NONE = 0,
    TT_ERR_CFG_NULL,
    TT_ERR_CFG_TASK_COUNT,
    TT_ERR_CFG_SUBFRAME_ID,
    TT_ERR_CFG_TIME_ORDER,
    TT_ERR_CFG_TOO_MANY_HRT_IN_SUBFRAME,
    TT_ERR_CFG_TOO_MANY_SRT,
    TT_ERR_CFG_TIME_BOUNDS,
    TT_ERR_RT_NOT_CONFIGURED,
    TT_ERR_RT_DEADLINE_MISS,
    TT_ERR_RT_RELEASE_JITTER,
    TT_ERR_INVALID_HANDLE,
    TT_ERR_COUNT
} TT_ErrorCode;

/* =========================
 *  Task configuration
 * ========================= */
typedef struct
{
    const char *pcTaskName;
    TaskFunction_t pxTaskCode;
    void *pvParameters;

    TT_TaskType xTaskType;

    /* For HRT tasks only */
    uint16_t usSubframeId; /* 0 .. TT_SUBFRAME_COUNT-1 */
    uint32_t ulStartUs;    /* relative to major frame start */
    uint32_t ulEndUs;      /* deadline relative to major frame start */

    /* For SRT tasks, usSubframeId/ulStartUs/ulEndUs are ignored. */
} TT_TaskCfg;

/* =========================
 *  Scheduler API (called by tasks)
 * ========================= */
uint16_t usTTGetMyId(void);
uint8_t ucTTKillRequested(uint16_t id);
void vTTMarkDone(uint16_t id);
void vTTMarkDoneAndPark(uint16_t id);

/* =========================
 *  Scheduler lifecycle API
 * ========================= */
BaseType_t xTTConfigureScheduler(const TT_TaskCfg *cfg, uint16_t task_count, TT_ErrorCode *out_error);
/* wrapper*/
void vTTConfigureScheduler(const TT_TaskCfg *cfg, uint16_t task_count);

void vTTStart(void);

/* Runtime metrics snapshot for requirement checks. cpu_overhead_x100 is
 * percentage scaled by 100 */
typedef struct
{
    uint32_t frame_index;
    uint32_t cpu_overhead_x100;
    TickType_t max_jitter_ticks;
    uint16_t task_count;
    uint16_t hrt_count;
} TT_RuntimeMetricsSummary;

BaseType_t xTTGetLatestMetricsSummary(TT_RuntimeMetricsSummary *out_summary);
const char *pcTTGetTaskName(uint16_t id);

/* =========================
 *  FreeRTOS integration
 * ========================= */
void vTTTickHook(void);
void vTTErrorHook(TT_ErrorCode code, uint16_t task_id, TickType_t tick);

/* Optional trace export hook (weak). Override to print/serialize trace events. */
void vTTTraceEmit(const TT_TraceEvent *event);

/* Periodic metrics drain hook (called by trace drain task). */
void vTTMetricsDrain(void);
void vTTSetMetricsPrintEnabled(uint8_t ucEnable);

/* Reset trace display tick base used by printf trace sink. */
void vTTTraceResetBase(TickType_t xBaseTick);

#endif /* TT_SCHEDULER_H */
