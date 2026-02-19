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

#include <stdio.h>
#include <string.h>

#include "FreeRTOS.h"
#include "task.h"

#include "tt_config.h"
#include "tt_error_handling.h"
#include "tt_generated_schedule.h"
#include "tt_scheduler.h"
#include "tt_trace.h"

/* Runtime probes for scheduler behavior. */
static volatile uint32_t ulNominalRuns = 0U;
static volatile uint32_t ulDeadlineTaskStarts = 0U;
static volatile uint32_t ulQuickTask0Runs = 0U;
static volatile uint32_t ulQuickTask1Runs = 0U;
static volatile uint32_t ulSrtStarts = 0U;
static volatile uint32_t ulHrtPreemptRuns = 0U;
static volatile uint32_t ulFrameRuns = 0U;
static volatile uint32_t ulOverheadRuns = 0U;

/* Trace probes captured by sink callback. */
static volatile uint32_t ulSawStartTask0 = 0U;
static volatile uint32_t ulSawEndTask0 = 0U;
static volatile uint32_t ulSawStartTask1 = 0U;
static volatile uint32_t ulSawEndTask1 = 0U;
static volatile uint32_t ulSawReleaseTask0 = 0U;
static volatile uint32_t ulSawReleaseTask1 = 0U;
static volatile uint32_t ulSawDeadlineMissTask0 = 0U;
static volatile uint32_t ulSawForcedTerminationDeadline = 0U;
static volatile uint32_t ulSawForcedTerminationPreempt = 0U;
static volatile TickType_t xStartTickTask0 = 0U;
static volatile TickType_t xStartTickTask1 = 0U;
static volatile TickType_t xReleaseTickTask0 = 0U;
static volatile TickType_t xReleaseTickTask1 = 0U;
static volatile int32_t lTraceActiveTask = -1;
static volatile uint32_t ulTraceOverlapViolations = 0U;

static void prvResetTraceProbes( void )
{
    ulSawStartTask0 = 0U;
    ulSawEndTask0 = 0U;
    ulSawStartTask1 = 0U;
    ulSawEndTask1 = 0U;
    ulSawReleaseTask0 = 0U;
    ulSawReleaseTask1 = 0U;
    ulSawDeadlineMissTask0 = 0U;
    ulSawForcedTerminationDeadline = 0U;
    ulSawForcedTerminationPreempt = 0U;
    xStartTickTask0 = 0U;
    xStartTickTask1 = 0U;
    xReleaseTickTask0 = 0U;
    xReleaseTickTask1 = 0U;
    lTraceActiveTask = -1;
    ulTraceOverlapViolations = 0U;
}

static void prvTraceSink( const TT_TraceEvent * pxEvent,
                          void * pvCtx )
{
    ( void ) pvCtx;

    if( pxEvent == NULL )
    {
        return;
    }

    if( pxEvent->event == ( uint8_t ) TT_TRACE_TASK_START )
    {
        if( ( lTraceActiveTask >= 0 ) &&
            ( lTraceActiveTask != ( int32_t ) pxEvent->task_id ) )
        {
            ulTraceOverlapViolations++;
        }

        lTraceActiveTask = ( int32_t ) pxEvent->task_id;
    }
    else if( ( pxEvent->event == ( uint8_t ) TT_TRACE_TASK_COMPLETED ) ||
             ( pxEvent->event == ( uint8_t ) TT_TRACE_FORCED_TERMINATION ) )
    {
        if( lTraceActiveTask == ( int32_t ) pxEvent->task_id )
        {
            lTraceActiveTask = -1;
        }
    }

    if( ( pxEvent->task_id == 0U ) && ( pxEvent->event == ( uint8_t ) TT_TRACE_TASK_RELEASED ) )
    {
        ulSawReleaseTask0 = 1U;

        if( xReleaseTickTask0 == 0U )
        {
            xReleaseTickTask0 = pxEvent->tick;
        }
    }
    else if( ( pxEvent->task_id == 1U ) && ( pxEvent->event == ( uint8_t ) TT_TRACE_TASK_RELEASED ) )
    {
        ulSawReleaseTask1 = 1U;

        if( xReleaseTickTask1 == 0U )
        {
            xReleaseTickTask1 = pxEvent->tick;
        }
    }
    else if( ( pxEvent->task_id == 0U ) && ( pxEvent->event == ( uint8_t ) TT_TRACE_TASK_START ) )
    {
        ulSawStartTask0 = 1U;

        if( xStartTickTask0 == 0U )
        {
            xStartTickTask0 = pxEvent->tick;
        }
    }
    else if( ( pxEvent->task_id == 0U ) && ( pxEvent->event == ( uint8_t ) TT_TRACE_TASK_COMPLETED ) )
    {
        ulSawEndTask0 = 1U;
    }
    else if( ( pxEvent->task_id == 1U ) && ( pxEvent->event == ( uint8_t ) TT_TRACE_TASK_START ) )
    {
        ulSawStartTask1 = 1U;

        if( xStartTickTask1 == 0U )
        {
            xStartTickTask1 = pxEvent->tick;
        }
    }
    else if( ( pxEvent->task_id == 1U ) && ( pxEvent->event == ( uint8_t ) TT_TRACE_TASK_COMPLETED ) )
    {
        ulSawEndTask1 = 1U;
    }
    else if( ( pxEvent->task_id == 0U ) && ( pxEvent->event == ( uint8_t ) TT_TRACE_DEADLINE_MISS ) )
    {
        ulSawDeadlineMissTask0 = 1U;
    }
    else if( ( pxEvent->task_id == 0U ) &&
             ( pxEvent->event == ( uint8_t ) TT_TRACE_FORCED_TERMINATION ) &&
             ( pxEvent->info == ( uint16_t ) TT_TERM_DEADLINE_MISS ) )
    {
        ulSawForcedTerminationDeadline = 1U;
    }
    else if( ( pxEvent->event == ( uint8_t ) TT_TRACE_FORCED_TERMINATION ) &&
             ( pxEvent->info == ( uint16_t ) TT_TERM_PREEMPTED_BY_HRT ) )
    {
        ulSawForcedTerminationPreempt = 1U;
    }
}

/* Polls the volatile uint32_t pointed to by pulValue until its value is >= ulExpectedMin or 
 * until xTimeoutTicks ticks have elapsed (it calls xTaskGetTickCount() and vTaskDelay(1) while waiting). 
 * It returns pdTRUE if the condition is met before the timeout and pdFALSE if the timeout expires. */
static BaseType_t prvWaitUntil( volatile const uint32_t * pulValue,
                                uint32_t ulExpectedMin,
                                TickType_t xTimeoutTicks )
{
    const TickType_t xStart = xTaskGetTickCount();

    while( *pulValue < ulExpectedMin )
    {
        if( ( xTaskGetTickCount() - xStart ) > xTimeoutTicks )
        {
            return pdFALSE;
        }

        vTaskDelay( 1U );
    }

    return pdTRUE;
}

static BaseType_t prvWaitForMetricsFrame( uint32_t ulMinFrameIndex,
                                          TT_RuntimeMetricsSummary * pxOut,
                                          TickType_t xTimeoutTicks )
{
    const TickType_t xStart = xTaskGetTickCount();
    TT_RuntimeMetricsSummary xSummary;

    if( pxOut == NULL )
    {
        return pdFALSE;
    }

    for( ; ; )
    {
        if( xTTGetLatestMetricsSummary( &xSummary ) == pdPASS )
        {
            if( xSummary.ulFrameIndex >= ulMinFrameIndex )
            {
                *pxOut = xSummary;
                return pdTRUE;
            }
        }

        if( ( xTaskGetTickCount() - xStart ) > xTimeoutTicks )
        {
            return pdFALSE;
        }

        vTaskDelay( 1U );
    }
}

static void prvNominalTask( void * pvArg )
{
    const uint16_t usMyId = usTTGetMyId();

    ( void ) pvArg;

    ulNominalRuns++;
    vTTMarkDone( usMyId );
    return;
}

static void prvOverrunTask( void * pvArg )
{
    const uint16_t usMyId = usTTGetMyId();

    ( void ) pvArg;

    ulDeadlineTaskStarts++;

    for( ; ; )
    {
        if( ucTTKillRequested( usMyId ) != 0U )
        {
            vTTMarkDone( usMyId );
            return;
        }

        taskYIELD();
    }
}

static void prvQuickTask0( void * pvArg )
{
    const uint16_t usMyId = usTTGetMyId();

    ( void ) pvArg;

    ulQuickTask0Runs++;
    vTTMarkDone( usMyId );
    return;
}

static void prvQuickTask1( void * pvArg )
{
    const uint16_t usMyId = usTTGetMyId();

    ( void ) pvArg;

    ulQuickTask1Runs++;
    vTTMarkDone( usMyId );
    return;
}

static void prvSrtSpinTask( void * pvArg )
{
    const uint16_t usMyId = usTTGetMyId();

    ( void ) pvArg;

    ulSrtStarts++;

    for( ; ; )
    {
        if( ucTTKillRequested( usMyId ) != 0U )
        {
            vTTMarkDone( usMyId );
            return;
        }

        taskYIELD();
    }
}

static void prvHrtPreemptTask( void * pvArg )
{
    const uint16_t usMyId = usTTGetMyId();

    ( void ) pvArg;

    ulHrtPreemptRuns++;
    vTTMarkDone( usMyId );
    return;
}

static void prvFrameRepeatTask( void * pvArg )
{
    const uint16_t usMyId = usTTGetMyId();

    ( void ) pvArg;

    ulFrameRuns++;
    vTTMarkDone( usMyId );
    return;
}

static void prvOverheadTask( void * pvArg )
{
    const uint16_t usMyId = usTTGetMyId();

    ( void ) pvArg;

    ulOverheadRuns++;
    vTTMarkDone( usMyId );
    return;
}

static int prvTestCfgRejectsNullCfg( void )
{
    TT_ErrorCode xErr = TT_ERR_NONE;

    if( xTTConfigureScheduler( NULL, 1U, &xErr ) != pdFAIL )
    {
        return 1;
    }

    if( xErr != TT_ERR_CFG_NULL )
    {
        return 1;
    }

    return 0;
}

static int prvTestCfgRejectsZeroTaskCount( void )
{
    TT_ErrorCode xErr = TT_ERR_NONE;
    TT_TaskCfg xDummy;

    ( void ) memset( &xDummy, 0, sizeof( xDummy ) );

    if( xTTConfigureScheduler( &xDummy, 0U, &xErr ) != pdFAIL )
    {
        return 1;
    }

    if( xErr != TT_ERR_CFG_TASK_COUNT )
    {
        return 1;
    }

    return 0;
}

static int prvTestCfgRejectsTimeOrder( void )
{
    TT_ErrorCode xErr = TT_ERR_NONE;
    const TT_TaskCfg xBadCfg[] =
    {
        {
            .pcTaskName = "BAD_TIME",
            .pxTaskCode = prvNominalTask,
            .pvParameters = NULL,
            .xTaskType = TT_HRT,
            .usSubframeId = 0U,
            .ulStartUs = 1000U,
            .ulEndUs = 1000U
        }
    };

    if( xTTConfigureScheduler( xBadCfg, 1U, &xErr ) != pdFAIL )
    {
        return 1;
    }

    if( xErr != TT_ERR_CFG_TIME_ORDER )
    {
        return 1;
    }

    return 0;
}

static int prvTestCfgRejectsInvalidSubframe( void )
{
    TT_ErrorCode xErr = TT_ERR_NONE;
    const TT_TaskCfg xBadCfg[] =
    {
        {
            .pcTaskName = "BAD_SF",
            .pxTaskCode = prvNominalTask,
            .pvParameters = NULL,
            .xTaskType = TT_HRT,
            .usSubframeId = ( uint16_t ) TT_SUBFRAME_COUNT,
            .ulStartUs = 0U,
            .ulEndUs = 2000U
        }
    };

    if( xTTConfigureScheduler( xBadCfg, 1U, &xErr ) != pdFAIL )
    {
        return 1;
    }

    if( xErr != TT_ERR_CFG_SUBFRAME_ID )
    {
        return 1;
    }

    return 0;
}

static int prvTestCfgRejectsTooManyHrtInSubframe( void )
{
    TT_ErrorCode xErr = TT_ERR_NONE;
    TT_TaskCfg xCfg[ TT_MAX_HRT_PER_SUBFRAME + 1U ];
    const uint16_t usTaskCount = ( uint16_t ) ( TT_MAX_HRT_PER_SUBFRAME + 1U );

    for( uint16_t i = 0U; i < usTaskCount; i++ )
    {
        xCfg[ i ].pcTaskName = "HRT";
        xCfg[ i ].pxTaskCode = prvNominalTask;
        xCfg[ i ].pvParameters = NULL;
        xCfg[ i ].xTaskType = TT_HRT;
        xCfg[ i ].usSubframeId = 0U;
        xCfg[ i ].ulStartUs = ( uint32_t ) i * 500U;
        xCfg[ i ].ulEndUs = ( ( uint32_t ) i + 1U ) * 1000U;
    }

    if( xTTConfigureScheduler( xCfg, usTaskCount, &xErr ) != pdFAIL )
    {
        return 1;
    }

    if( TT_MAX_TASKS < ( TT_MAX_HRT_PER_SUBFRAME + 1U ) )
    {
        if( xErr != TT_ERR_CFG_TASK_COUNT )
        {
            return 1;
        }
    }
    else if( xErr != TT_ERR_CFG_TOO_MANY_HRT_IN_SUBFRAME )
    {
        return 1;
    }

    return 0;
}

static int prvTestCfgRejectsHrtOverlap( void )
{
    TT_ErrorCode xErr = TT_ERR_NONE;
    const TT_TaskCfg xBadCfg[] =
    {
        {
            .pcTaskName = "OV0",
            .pxTaskCode = prvQuickTask0,
            .pvParameters = NULL,
            .xTaskType = TT_HRT,
            .usSubframeId = 0U,
            .ulStartUs = 1000U,
            .ulEndUs = 3000U
        },
        {
            .pcTaskName = "OV1",
            .pxTaskCode = prvQuickTask1,
            .pvParameters = NULL,
            .xTaskType = TT_HRT,
            .usSubframeId = 0U,
            .ulStartUs = 2000U,
            .ulEndUs = 3500U
        }
    };

    if( xTTConfigureScheduler( xBadCfg, 2U, &xErr ) != pdFAIL )
    {
        return 1;
    }

    return 0;
}

static int prvTestNominalHrtRun( void )
{
    TT_ErrorCode xErr = TT_ERR_NONE;
    const TT_TaskCfg xCfg[] =
    {
        {
            .pcTaskName = "NOM",
            .pxTaskCode = prvNominalTask,
            .pvParameters = NULL,
            .xTaskType = TT_HRT,
            .usSubframeId = 0U,
            .ulStartUs = 0U,
            .ulEndUs = 8000U
        }
    };

    ulNominalRuns = 0U;
    vTTErrorClear();
    vTTTraceClear();
    prvResetTraceProbes();
    vTTTraceSetSink( prvTraceSink, NULL );
    if( xTTConfigureScheduler( xCfg, 1U, &xErr ) != pdPASS )
    {
        return 1;
    }

    vTTStart();

    if( prvWaitUntil( &ulNominalRuns, 1U, pdMS_TO_TICKS( 300U ) ) == pdFALSE )
    {
        return 1;
    }

    if( prvWaitUntil( &ulSawStartTask0, 1U, pdMS_TO_TICKS( 300U ) ) == pdFALSE )
    {
        return 1;
    }

    if( prvWaitUntil( &ulSawEndTask0, 1U, pdMS_TO_TICKS( 300U ) ) == pdFALSE )
    {
        return 1;
    }

    if( ulTTErrorGetCount( TT_ERR_RT_DEADLINE_MISS ) != 0U )
    {
        return 1;
    }

    return 0;
}

static int prvTestDeadlineMiss( void )
{
    TT_ErrorCode xErr = TT_ERR_NONE;
    const TT_TaskCfg xCfg[] =
    {
        {
            .pcTaskName = "OVR",
            .pxTaskCode = prvOverrunTask,
            .pvParameters = NULL,
            .xTaskType = TT_HRT,
            .usSubframeId = 0U,
            .ulStartUs = 0U,
            .ulEndUs = 2000U
        }
    };

    ulDeadlineTaskStarts = 0U;
    vTTErrorClear();
    vTTTraceClear();
    prvResetTraceProbes();
    vTTTraceSetSink( prvTraceSink, NULL );
    if( xTTConfigureScheduler( xCfg, 1U, &xErr ) != pdPASS )
    {
        return 1;
    }

    vTTStart();

    if( prvWaitUntil( &ulDeadlineTaskStarts, 1U, pdMS_TO_TICKS( 300U ) ) == pdFALSE )
    {
        return 1;
    }

    if( prvWaitUntil( &ulSawDeadlineMissTask0, 1U, pdMS_TO_TICKS( 400U ) ) == pdFALSE )
    {
        return 1;
    }

    if( prvWaitUntil( &ulSawForcedTerminationDeadline, 1U, pdMS_TO_TICKS( 400U ) ) == pdFALSE )
    {
        return 1;
    }

    if( ulTTErrorGetCount( TT_ERR_RT_DEADLINE_MISS ) == 0U )
    {
        return 1;
    }

    return 0;
}

static int prvTestMinimalGap( void )
{
    TT_ErrorCode xErr = TT_ERR_NONE;
    const TT_TaskCfg xCfg[] =
    {
        {
            .pcTaskName = "GAP0",
            .pxTaskCode = prvQuickTask0,
            .pvParameters = NULL,
            .xTaskType = TT_HRT,
            .usSubframeId = 0U,
            .ulStartUs = 0U,
            .ulEndUs = 1000U
        },
        {
            .pcTaskName = "GAP1",
            .pxTaskCode = prvQuickTask1,
            .pvParameters = NULL,
            .xTaskType = TT_HRT,
            .usSubframeId = 0U,
            .ulStartUs = 2000U,
            .ulEndUs = 3500U
        }
    };

    ulQuickTask0Runs = 0U;
    ulQuickTask1Runs = 0U;
    vTTErrorClear();
    vTTTraceClear();
    prvResetTraceProbes();
    vTTTraceSetSink( prvTraceSink, NULL );
    if( xTTConfigureScheduler( xCfg, 2U, &xErr ) != pdPASS )
    {
        return 1;
    }

    vTTStart();

    if( prvWaitUntil( &ulQuickTask0Runs, 1U, pdMS_TO_TICKS( 300U ) ) == pdFALSE )
    {
        return 1;
    }

    if( prvWaitUntil( &ulQuickTask1Runs, 1U, pdMS_TO_TICKS( 300U ) ) == pdFALSE )
    {
        return 1;
    }

    if( prvWaitUntil( &ulSawStartTask0, 1U, pdMS_TO_TICKS( 300U ) ) == pdFALSE )
    {
        return 1;
    }

    if( prvWaitUntil( &ulSawStartTask1, 1U, pdMS_TO_TICKS( 300U ) ) == pdFALSE )
    {
        return 1;
    }

    if( xStartTickTask1 < xStartTickTask0 )
    {
        return 1;
    }

    return 0;
}

static int prvTestSrtPreemptionByHrt( void )
{
    TT_ErrorCode xErr = TT_ERR_NONE;
    const TT_TaskCfg xCfg[] =
    {
        {
            .pcTaskName = "SRT_SPIN",
            .pxTaskCode = prvSrtSpinTask,
            .pvParameters = NULL,
            .xTaskType = TT_SRT,
            .usSubframeId = 0U,
            .ulStartUs = 0U,
            .ulEndUs = 0U
        },
        {
            .pcTaskName = "HRT_PREEMPT",
            .pxTaskCode = prvHrtPreemptTask,
            .pvParameters = NULL,
            .xTaskType = TT_HRT,
            .usSubframeId = 0U,
            .ulStartUs = 2000U,
            .ulEndUs = 8000U
        }
    };

    ulSrtStarts = 0U;
    ulHrtPreemptRuns = 0U;
    vTTErrorClear();
    vTTTraceClear();
    prvResetTraceProbes();
    vTTTraceSetSink( prvTraceSink, NULL );
    if( xTTConfigureScheduler( xCfg, 2U, &xErr ) != pdPASS )
    {
        return 1;
    }

    vTTStart();

    if( prvWaitUntil( &ulSrtStarts, 1U, pdMS_TO_TICKS( 300U ) ) == pdFALSE )
    {
        return 1;
    }

    if( prvWaitUntil( &ulHrtPreemptRuns, 1U, pdMS_TO_TICKS( 400U ) ) == pdFALSE )
    {
        return 1;
    }

    if( prvWaitUntil( &ulSawForcedTerminationPreempt, 1U, pdMS_TO_TICKS( 400U ) ) == pdFALSE )
    {
        return 1;
    }

    if( ulTraceOverlapViolations != 0U )
    {
        return 1;
    }

    return 0;
}

static int prvTestFrameRolloverRepeatability( void )
{
    TT_ErrorCode xErr = TT_ERR_NONE;
    const TT_TaskCfg xCfg[] =
    {
        {
            .pcTaskName = "FRAME",
            .pxTaskCode = prvFrameRepeatTask,
            .pvParameters = NULL,
            .xTaskType = TT_HRT,
            .usSubframeId = 0U,
            .ulStartUs = 0U,
            .ulEndUs = 3000U
        }
    };

    ulFrameRuns = 0U;
    vTTErrorClear();
    vTTTraceClear();
    prvResetTraceProbes();
    vTTTraceSetSink( prvTraceSink, NULL );
    if( xTTConfigureScheduler( xCfg, 1U, &xErr ) != pdPASS )
    {
        return 1;
    }

    vTTStart();

    /* Major frame is 50 ms in current config, so 3 runs should appear quickly. */
    if( prvWaitUntil( &ulFrameRuns, 3U, pdMS_TO_TICKS( 600U ) ) == pdFALSE )
    {
        return 1;
    }

    return 0;
}

static int prvTestJitterConsistency( void )
{
    TT_ErrorCode xErr = TT_ERR_NONE;
    const TT_TaskCfg xCfg[] =
    {
        {
            .pcTaskName = "JIT0",
            .pxTaskCode = prvQuickTask0,
            .pvParameters = NULL,
            .xTaskType = TT_HRT,
            .usSubframeId = 0U,
            .ulStartUs = 1500U,
            .ulEndUs = 3000U
        },
        {
            .pcTaskName = "JIT1",
            .pxTaskCode = prvQuickTask1,
            .pvParameters = NULL,
            .xTaskType = TT_HRT,
            .usSubframeId = 0U,
            .ulStartUs = 4500U,
            .ulEndUs = 7000U
        }
    };
    TickType_t xExpectedDelta;

    ulQuickTask0Runs = 0U;
    ulQuickTask1Runs = 0U;
    vTTErrorClear();
    vTTTraceClear();
    prvResetTraceProbes();
    vTTTraceSetSink( prvTraceSink, NULL );
    if( xTTConfigureScheduler( xCfg, 2U, &xErr ) != pdPASS )
    {
        return 1;
    }

    vTTStart();

    if( prvWaitUntil( &ulQuickTask0Runs, 1U, pdMS_TO_TICKS( 300U ) ) == pdFALSE )
    {
        return 1;
    }

    if( prvWaitUntil( &ulQuickTask1Runs, 1U, pdMS_TO_TICKS( 300U ) ) == pdFALSE )
    {
        return 1;
    }

    if( prvWaitUntil( &ulSawReleaseTask0, 1U, pdMS_TO_TICKS( 300U ) ) == pdFALSE )
    {
        return 1;
    }

    if( prvWaitUntil( &ulSawReleaseTask1, 1U, pdMS_TO_TICKS( 300U ) ) == pdFALSE )
    {
        return 1;
    }

    if( ( xReleaseTickTask0 == 0U ) || ( xReleaseTickTask1 == 0U ) )
    {
        return 1;
    }

    xExpectedDelta =
        ( TickType_t ) ( ( ( 4500UL * configTICK_RATE_HZ ) / 1000000UL ) -
                         ( ( 1500UL * configTICK_RATE_HZ ) / 1000000UL ) );

    if( xReleaseTickTask1 < xReleaseTickTask0 )
    {
        return 1;
    }

    {
        TickType_t xObservedDelta = xReleaseTickTask1 - xReleaseTickTask0;

        /* Release quantization jitter tolerance: <= 1 tick. */
        if( xObservedDelta + 1U < xExpectedDelta )
        {
            return 1;
        }

        if( xObservedDelta > ( xExpectedDelta + 1U ) )
        {
            return 1;
        }
    }

    return 0;
}

static int prvTestCpuOverheadRequirement8Tasks( void )
{
    TT_ErrorCode xErr = TT_ERR_NONE;
    TT_RuntimeMetricsSummary xSummary;
    const TT_TaskCfg xCfg[] =
    {
        { .pcTaskName = "OVH0", .pxTaskCode = prvOverheadTask, .pvParameters = NULL, .xTaskType = TT_HRT, .usSubframeId = 0U, .ulStartUs = 0U,    .ulEndUs = 1000U },
        { .pcTaskName = "OVH1", .pxTaskCode = prvOverheadTask, .pvParameters = NULL, .xTaskType = TT_HRT, .usSubframeId = 0U, .ulStartUs = 1000U, .ulEndUs = 2000U },
        { .pcTaskName = "OVH2", .pxTaskCode = prvOverheadTask, .pvParameters = NULL, .xTaskType = TT_HRT, .usSubframeId = 0U, .ulStartUs = 2000U, .ulEndUs = 3000U },
        { .pcTaskName = "OVH3", .pxTaskCode = prvOverheadTask, .pvParameters = NULL, .xTaskType = TT_HRT, .usSubframeId = 0U, .ulStartUs = 3000U, .ulEndUs = 4000U },
        { .pcTaskName = "OVH4", .pxTaskCode = prvOverheadTask, .pvParameters = NULL, .xTaskType = TT_HRT, .usSubframeId = 0U, .ulStartUs = 4000U, .ulEndUs = 5000U },
        { .pcTaskName = "OVH5", .pxTaskCode = prvOverheadTask, .pvParameters = NULL, .xTaskType = TT_HRT, .usSubframeId = 0U, .ulStartUs = 5000U, .ulEndUs = 6000U },
        { .pcTaskName = "OVH6", .pxTaskCode = prvOverheadTask, .pvParameters = NULL, .xTaskType = TT_HRT, .usSubframeId = 0U, .ulStartUs = 6000U, .ulEndUs = 7000U },
        { .pcTaskName = "OVH7", .pxTaskCode = prvOverheadTask, .pvParameters = NULL, .xTaskType = TT_HRT, .usSubframeId = 0U, .ulStartUs = 7000U, .ulEndUs = 8000U }
    };

    ulOverheadRuns = 0U;
    vTTErrorClear();
    vTTTraceClear();
    prvResetTraceProbes();
    vTTTraceSetSink( prvTraceSink, NULL );

    if( xTTConfigureScheduler( xCfg, ( uint16_t ) ( sizeof( xCfg ) / sizeof( xCfg[ 0 ] ) ), &xErr ) != pdPASS )
    {
        return 1;
    }

    vTTStart();

    if( prvWaitUntil( &ulOverheadRuns, 16U, pdMS_TO_TICKS( 800U ) ) == pdFALSE )
    {
        return 1;
    }

    if( prvWaitForMetricsFrame( 1U, &xSummary, pdMS_TO_TICKS( 500U ) ) == pdFALSE )
    {
        return 1;
    }

    if( xSummary.usTaskCount > TT_CPU_OVERHEAD_TASK_LIMIT )
    {
        return 1;
    }

    if( xSummary.ulCpuOverheadX100 > ( TT_CPU_OVERHEAD_MAX_PCT * 100U ) )
    {
        return 1;
    }

    return 0;
}

static int prvTestGeneratedTimelineNoDeadlineMiss( void )
{
    TT_ErrorCode xErr = TT_ERR_NONE;
    TT_RuntimeMetricsSummary xSummary;
    TT_ErrorRecord xLastError;
    BaseType_t xWaitOk;
    BaseType_t xHaveSummary = pdFALSE;
    uint32_t ulDeadlineMissCount;

    vTTErrorClear();
    vTTTraceClear();
    prvResetTraceProbes();
    vTTTraceSetSink( prvTraceSink, NULL );

    if( xTTConfigureScheduler( xGeneratedTimelineTasks, usGeneratedTimelineTaskCount, &xErr ) != pdPASS )
    {
        printf( "TTSchedGeneratedNoDeadlineMissDiag: configure_failed err=%u task_count=%u\n",
                ( unsigned ) xErr,
                ( unsigned ) usGeneratedTimelineTaskCount );
        return 1;
    }

    vTTStart();

    xWaitOk = prvWaitForMetricsFrame( 12U, &xSummary, pdMS_TO_TICKS( 1000U ) );
    if( xWaitOk == pdFALSE )
    {
        if( xTTGetLatestMetricsSummary( &xSummary ) == pdPASS )
        {
            xHaveSummary = pdTRUE;
        }

        ulDeadlineMissCount = ulTTErrorGetCount( TT_ERR_RT_DEADLINE_MISS );

        if( ucTTErrorGetLast( &xLastError ) != 0U )
        {
            if( xHaveSummary == pdTRUE )
            {
                printf( "TTSchedGeneratedNoDeadlineMissDiag: wait_timeout target_frame=12 latest_frame=%u jitter=%u overhead_x100=%u deadline_miss_count=%u last_err=%u last_task=%u last_tick=%u last_info=%u\n",
                        ( unsigned ) xSummary.ulFrameIndex,
                        ( unsigned ) xSummary.xMaxJitterTicks,
                        ( unsigned ) xSummary.ulCpuOverheadX100,
                        ( unsigned ) ulDeadlineMissCount,
                        ( unsigned ) xLastError.code,
                        ( unsigned ) xLastError.task_id,
                        ( unsigned ) xLastError.tick,
                        ( unsigned ) xLastError.info );
            }
            else
            {
                printf( "TTSchedGeneratedNoDeadlineMissDiag: wait_timeout target_frame=12 latest_frame=none deadline_miss_count=%u last_err=%u last_task=%u last_tick=%u last_info=%u\n",
                        ( unsigned ) ulDeadlineMissCount,
                        ( unsigned ) xLastError.code,
                        ( unsigned ) xLastError.task_id,
                        ( unsigned ) xLastError.tick,
                        ( unsigned ) xLastError.info );
            }
        }
        else
        {
            if( xHaveSummary == pdTRUE )
            {
                printf( "TTSchedGeneratedNoDeadlineMissDiag: wait_timeout target_frame=12 latest_frame=%u jitter=%u overhead_x100=%u deadline_miss_count=%u no_last_error=1\n",
                        ( unsigned ) xSummary.ulFrameIndex,
                        ( unsigned ) xSummary.xMaxJitterTicks,
                        ( unsigned ) xSummary.ulCpuOverheadX100,
                        ( unsigned ) ulDeadlineMissCount );
            }
            else
            {
                printf( "TTSchedGeneratedNoDeadlineMissDiag: wait_timeout target_frame=12 latest_frame=none deadline_miss_count=%u no_last_error=1\n",
                        ( unsigned ) ulDeadlineMissCount );
            }
        }
        return 1;
    }

    ulDeadlineMissCount = ulTTErrorGetCount( TT_ERR_RT_DEADLINE_MISS );
    if( ulDeadlineMissCount != 0U )
    {
        if( ucTTErrorGetLast( &xLastError ) != 0U )
        {
            printf( "TTSchedGeneratedNoDeadlineMissDiag: deadline_miss_count=%u frame=%u jitter=%u overhead_x100=%u last_err=%u last_task=%u last_tick=%u last_info=%u\n",
                    ( unsigned ) ulDeadlineMissCount,
                    ( unsigned ) xSummary.ulFrameIndex,
                    ( unsigned ) xSummary.xMaxJitterTicks,
                    ( unsigned ) xSummary.ulCpuOverheadX100,
                    ( unsigned ) xLastError.code,
                    ( unsigned ) xLastError.task_id,
                    ( unsigned ) xLastError.tick,
                    ( unsigned ) xLastError.info );
        }
        else
        {
            printf( "TTSchedGeneratedNoDeadlineMissDiag: deadline_miss_count=%u frame=%u jitter=%u overhead_x100=%u no_last_error=1\n",
                    ( unsigned ) ulDeadlineMissCount,
                    ( unsigned ) xSummary.ulFrameIndex,
                    ( unsigned ) xSummary.xMaxJitterTicks,
                    ( unsigned ) xSummary.ulCpuOverheadX100 );
        }
        return 1;
    }

    return 0;
}

typedef int ( * TT_TestFn_t )( void );

static int prvRunOne( const char * pcName,
                      TT_TestFn_t pxFn )
{
    const int iRc = pxFn();

    if( iRc != 0 )
    {
        printf( "%s: FAIL\n", pcName );
        return iRc;
    }

    printf( "%s: PASS\n", pcName );
    return 0;
}

/* Run scheduler validation/regression tests in QEMU target context. */
int iTTSchedulerRunTests( void )
{
    int iRc = 0;

    vTTSetMetricsPrintEnabled( pdFALSE );

    iRc = prvRunOne( "TTSchedCfgNull", prvTestCfgRejectsNullCfg );
    if( iRc != 0 ) { goto done; }

    iRc = prvRunOne( "TTSchedCfgCount", prvTestCfgRejectsZeroTaskCount );
    if( iRc != 0 ) { goto done; }

    iRc = prvRunOne( "TTSchedCfgTimeOrder", prvTestCfgRejectsTimeOrder );
    if( iRc != 0 ) { goto done; }

    iRc = prvRunOne( "TTSchedCfgSubframe", prvTestCfgRejectsInvalidSubframe );
    if( iRc != 0 ) { goto done; }

    iRc = prvRunOne( "TTSchedCfgTooManyHrt", prvTestCfgRejectsTooManyHrtInSubframe );
    if( iRc != 0 ) { goto done; }

    iRc = prvRunOne( "TTSchedCfgOverlap", prvTestCfgRejectsHrtOverlap );
    if( iRc != 0 ) { goto done; }

    iRc = prvRunOne( "TTSchedNominalRun", prvTestNominalHrtRun );
    if( iRc != 0 ) { goto done; }

    iRc = prvRunOne( "TTSchedDeadlineMiss", prvTestDeadlineMiss );
    if( iRc != 0 ) { goto done; }

    iRc = prvRunOne( "TTSchedMinimalGap", prvTestMinimalGap );
    if( iRc != 0 ) { goto done; }

    iRc = prvRunOne( "TTSchedSrtPreempt", prvTestSrtPreemptionByHrt );
    if( iRc != 0 ) { goto done; }

    iRc = prvRunOne( "TTSchedFrameRepeat", prvTestFrameRolloverRepeatability );
    if( iRc != 0 ) { goto done; }

    iRc = prvRunOne( "TTSchedJitter", prvTestJitterConsistency );
    if( iRc != 0 ) { goto done; }

    iRc = prvRunOne( "TTSchedCpuOverhead8", prvTestCpuOverheadRequirement8Tasks );
    if( iRc != 0 ) { goto done; }

    iRc = prvRunOne( "TTSchedGeneratedNoDeadlineMiss", prvTestGeneratedTimelineNoDeadlineMiss );
    if( iRc != 0 ) { goto done; }

    printf( "TT SCHED TESTS: PASS\n" );

done:
    vTTSetMetricsPrintEnabled( pdTRUE );
    return iRc;
}
