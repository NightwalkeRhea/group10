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
#include "tt_generated_schedule.h"

#include "FreeRTOS.h"

extern void vTask1_InputScan( void * pvParameters );
extern void vTask2_Debounce( void * pvParameters );
extern void vTask3_LocalProcessing( void * pvParameters );
extern void vTask4_CANRX( void * pvParameters );
extern void vTask5_BodyLogic( void * pvParameters );
extern void vTask6_Output( void * pvParameters );
extern void vTask7_Diagnostics( void * pvParameters );
extern void vTask8_Logging( void * pvParameters );

const TT_TaskCfg xGeneratedTimelineTasks[ TT_GENERATED_TASK_COUNT ] =
{
    {
        .pcTaskName = "T1_InputScan",
        .pxTaskCode = vTask1_InputScan,
        .pvParameters = NULL,
        .xTaskType = TT_HRT,
        .usSubframeId = 0u,
        .ulStartUs = 0u,
        .ulEndUs = 6000u
    },
    {
        .pcTaskName = "T2_Debounce",
        .pxTaskCode = vTask2_Debounce,
        .pvParameters = NULL,
        .xTaskType = TT_HRT,
        .usSubframeId = 0u,
        .ulStartUs = 6000u,
        .ulEndUs = 10000u
    },
    {
        .pcTaskName = "T3_LocalProc",
        .pxTaskCode = vTask3_LocalProcessing,
        .pvParameters = NULL,
        .xTaskType = TT_HRT,
        .usSubframeId = 1u,
        .ulStartUs = 10000u,
        .ulEndUs = 15000u
    },
    {
        .pcTaskName = "T4_CanRx",
        .pxTaskCode = vTask4_CANRX,
        .pvParameters = NULL,
        .xTaskType = TT_HRT,
        .usSubframeId = 1u,
        .ulStartUs = 17000u,
        .ulEndUs = 20000u
    },
    {
        .pcTaskName = "T5_BodyLogic",
        .pxTaskCode = vTask5_BodyLogic,
        .pvParameters = NULL,
        .xTaskType = TT_HRT,
        .usSubframeId = 2u,
        .ulStartUs = 20000u,
        .ulEndUs = 26000u
    },
    {
        .pcTaskName = "T6_Output",
        .pxTaskCode = vTask6_Output,
        .pvParameters = NULL,
        .xTaskType = TT_HRT,
        .usSubframeId = 2u,
        .ulStartUs = 26000u,
        .ulEndUs = 30000u
    },
    {
        .pcTaskName = "T7_Diagnostics",
        .pxTaskCode = vTask7_Diagnostics,
        .pvParameters = NULL,
        .xTaskType = TT_SRT,
        .usSubframeId = 0u,
        .ulStartUs = 0u,
        .ulEndUs = 0u
    },
    {
        .pcTaskName = "T8_Logging",
        .pxTaskCode = vTask8_Logging,
        .pvParameters = NULL,
        .xTaskType = TT_SRT,
        .usSubframeId = 0u,
        .ulStartUs = 0u,
        .ulEndUs = 0u
    }
};

const uint16_t usGeneratedTimelineTaskCount = TT_GENERATED_TASK_COUNT;

void vGeneratedConfigureScheduler( void )
{
    vTTConfigureScheduler( xGeneratedTimelineTasks, usGeneratedTimelineTaskCount );
}
