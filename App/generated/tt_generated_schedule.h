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
#ifndef TT_GENERATED_SCHEDULE_H
#define TT_GENERATED_SCHEDULE_H

#include <stdint.h>
#include "tt_scheduler.h"

#define TT_GENERATED_TICK_HZ (1000u)
#define TT_GENERATED_MAJOR_US (50000u)
#define TT_GENERATED_SUBFRAME_COUNT (5u)
#define TT_GENERATED_SUBFRAME_US (10000u)
#define TT_GENERATED_TASK_COUNT (8u)

extern const TT_TaskCfg xGeneratedTimelineTasks[ TT_GENERATED_TASK_COUNT ];
extern const uint16_t usGeneratedTimelineTaskCount;

/* Call once during init, before vTTStart(). */
void vGeneratedConfigureScheduler( void );

#endif /* TT_GENERATED_SCHEDULE_H */
