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

#ifndef TT_ERROR_HANDLING_H
#define TT_ERROR_HANDLING_H

#include "tt_scheduler.h"
#include <stdint.h>

/* Sentinel for errors not tied to any specific TT task id. */
#define TT_TASK_ID_NA ((uint16_t)UINT16_MAX)

/* Snapshot of the most recent scheduler/runtime error.
 * Captures code, task id, tick, and optional info payload. */
typedef struct
{
    TT_ErrorCode code;
    uint16_t task_id;
    TickType_t tick;
    uint16_t info;
} TT_ErrorRecord;

/* Reset all recorded error state and per-code counters. */
void vTTErrorClear(void);
/* Copy latest error into out_record.
 * Returns 1 if an error is available, otherwise 0. */
uint8_t ucTTErrorGetLast(TT_ErrorRecord *out_record);
/* Return accumulated count for a specific error code. */
uint32_t ulTTErrorGetCount(TT_ErrorCode code);

/* Record an error from task context. */
void vTTRaiseError(TT_ErrorCode code, uint16_t task_id, TickType_t tick, uint16_t info);
/* Record an error from ISR context. */
void vTTRaiseErrorFromISR(TT_ErrorCode code, uint16_t task_id, TickType_t tick, uint16_t info);

#endif /* TT_ERROR_HANDLING_H */
