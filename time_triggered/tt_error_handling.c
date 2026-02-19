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

#include "tt_error_handling.h"
#include <stddef.h>


/* Most recent error snapshot. */
static TT_ErrorRecord xLastError;
/* Validity flag (1 = valid, 0 = no error recorded). */
static uint8_t ucHasLastError = 0u;
/* Per-code cumulative counters. */
static uint32_t ulErrorCounts[TT_ERR_COUNT];

/* Internal helper: update latest record + per-code counter.
 * Caller must already hold the appropriate critical section. */
static void prvRaise(TT_ErrorCode code, uint16_t task_id, TickType_t tick, uint16_t info)
{
    if ((uint32_t)code < (uint32_t)TT_ERR_COUNT)
    {
        ulErrorCounts[code]++;
    }

    xLastError.code = code;
    xLastError.task_id = task_id;
    xLastError.tick = tick;
    xLastError.info = info;
    ucHasLastError = 1u;
}

/* Clear all error state and reset counters. */
void vTTErrorClear(void)
{
    taskENTER_CRITICAL();
    xLastError.code = TT_ERR_NONE;
    xLastError.task_id = TT_TASK_ID_NA;
    xLastError.tick = 0u;
    xLastError.info = 0u;
    ucHasLastError = 0u;

    for (uint32_t i = 0u; i < (uint32_t)TT_ERR_COUNT; i++)
    {
        ulErrorCounts[i] = 0u;
    }
    taskEXIT_CRITICAL();
}

/* Return the latest recorded error snapshot.
 * Returns 0 when no error was recorded yet. */
uint8_t ucTTErrorGetLast(TT_ErrorRecord *out_record)
{
    if (out_record == NULL)
    {
        return 0u;
    }

    taskENTER_CRITICAL();
    if (ucHasLastError == 0u)
    {
        taskEXIT_CRITICAL();
        return 0u;
    }

    *out_record = xLastError;
    taskEXIT_CRITICAL();
    return 1u;
}

/* Return cumulative count for one error code. */
uint32_t ulTTErrorGetCount(TT_ErrorCode code)
{
    uint32_t count = 0u;

    if ((uint32_t)code >= (uint32_t)TT_ERR_COUNT)
    {
        return 0u;
    }

    taskENTER_CRITICAL();
    count = ulErrorCounts[code];
    taskEXIT_CRITICAL();

    return count;
}

/* Record an error from normal task context. */
void vTTRaiseError(TT_ErrorCode code, uint16_t task_id, TickType_t tick, uint16_t info)
{
    taskENTER_CRITICAL();
    prvRaise(code, task_id, tick, info);
    taskEXIT_CRITICAL();
}

/* Record an error from ISR context with ISR-safe critical section macros. */
void vTTRaiseErrorFromISR(TT_ErrorCode code, uint16_t task_id, TickType_t tick, uint16_t info)
{
    UBaseType_t saved = taskENTER_CRITICAL_FROM_ISR();
    prvRaise(code, task_id, tick, info);
    taskEXIT_CRITICAL_FROM_ISR(saved);
}
