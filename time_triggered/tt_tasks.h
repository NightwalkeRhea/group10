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
