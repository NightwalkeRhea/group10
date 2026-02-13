/*
 * FreeRTOS V202212.00
 * Copyright (C) 2020 Amazon.com, Inc. or its affiliates. All Rights Reserved.
 *
 * SPDX-License-Identifier: MIT
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy of
 * this software and associated documentation files (the "Software"), to deal in
 * the Software without restriction, including without limitation the rights to
 * use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of
 * the Software, and to permit persons to whom the Software is furnished to do so,
 * subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS
 * FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
 * COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER
 * IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
 * CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 *
 * https://www.FreeRTOS.org
 * https://github.com/FreeRTOS
 *
 */

/* Kernel includes. */
#include "FreeRTOS.h"
#include "task.h"

/* Timeline scheduler includes. */
#include "tt_generated_schedule.h"
#include "tt_scheduler.h"
#include "tt_trace.h"

#ifndef TT_RUN_STARTUP_TESTS
    #define TT_RUN_STARTUP_TESTS    ( 1 )
#endif

#define mainTT_STARTUP_TASK_PRIORITY    ( tskIDLE_PRIORITY + 2 )
#define mainTT_BOOTSTRAP_SETTLE_TICKS   pdMS_TO_TICKS( 5u )

#if ( TT_RUN_STARTUP_TESTS == 1 )
extern int iTTSchedulerRunTests( void );
#endif

static void prvTimelineBootstrapTask( void * pvParameters )
{
    ( void ) pvParameters;

#if ( TT_RUN_STARTUP_TESTS == 1 )
    int iRc = iTTSchedulerRunTests();
    configASSERT( iRc == 0 );

    /* Tests install a private sink for assertions; restore default scheduler sink. */
    TT_TraceSetSink( NULL, NULL );
#endif

    /* Let startup/daemon activity settle before anchoring major-frame tick 0. */
    vTaskDelay( mainTT_BOOTSTRAP_SETTLE_TICKS );

    /* Load generated timeline and start deterministic runtime scheduling. */
    vGeneratedConfigureScheduler();
    vTT_Start();

    vTaskDelete( NULL );
}

void main_blinky( void )
{
    BaseType_t xOk;

    xOk = xTaskCreate( prvTimelineBootstrapTask,
                       "TT_BOOT",
                       configMINIMAL_STACK_SIZE + 256u,
                       NULL,
                       mainTT_STARTUP_TASK_PRIORITY,
                       NULL );
    configASSERT( xOk == pdPASS );

    vTaskStartScheduler();

    for( ; ; )
    {
    }
}
