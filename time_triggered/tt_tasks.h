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

#ifndef TT_TASKS_H
#define TT_TASKS_H

#include "FreeRTOS.h"
#include "task.h"

/* =========================
 *  Time-triggered task set
 *
 *  Each task:
 *   - executes one job per release
 *   - does NOT self-reschedule
 *   - returns to scheduler parking point at the end of execution
 *   - is released by the TT scheduler
 * ========================= */

/* Hard Real-Time tasks */
void vTask1_InputScan(void *arg);       // T1
void vTask2_Debounce(void *arg);        // T2
void vTask3_LocalProcessing(void *arg); // T3
void vTask4_CANRX(void *arg);           // T4
void vTask5_BodyLogic(void *arg);       // T5
void vTask6_Output(void *arg);          // T6

/* Soft Real-Time tasks */
void vTask7_Diagnostics(void *arg); // T7
void vTask8_Logging(void *arg);     // T8

#endif /* TT_TASKS_H */
