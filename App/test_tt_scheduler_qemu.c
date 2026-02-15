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

#include <stdio.h>
#include <string.h>

#include "FreeRTOS.h"
#include "task.h"

#include "tt_config.h"
#include "tt_error_handling.h"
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
        if( xReleaseTickTask0 == 0U )
        {
            xReleaseTickTask0 = pxEvent->tick;
        }
    }
    else if( ( pxEvent->task_id == 1U ) && ( pxEvent->event == ( uint8_t ) TT_TRACE_TASK_RELEASED ) )
    {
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
        if( xTT_GetLatestMetricsSummary( &xSummary ) == pdPASS )
        {
            if( xSummary.frame_index >= ulMinFrameIndex )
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
    const uint16_t usMyId = vTT_GetMyId();

    ( void ) pvArg;

    ulNominalRuns++;
    vTT_MarkDoneAndPark( usMyId );
    return;
}

static void prvOverrunTask( void * pvArg )
{
    const uint16_t usMyId = vTT_GetMyId();

    ( void ) pvArg;

    ulDeadlineTaskStarts++;

    for( ; ; )
    {
        if( vTT_KillRequested( usMyId ) != 0U )
        {
            vTT_MarkDoneAndPark( usMyId );
            return;
        }

        taskYIELD();
    }
}

static void prvQuickTask0( void * pvArg )
{
    const uint16_t usMyId = vTT_GetMyId();

    ( void ) pvArg;

    ulQuickTask0Runs++;
    vTT_MarkDoneAndPark( usMyId );
    return;
}

static void prvQuickTask1( void * pvArg )
{
    const uint16_t usMyId = vTT_GetMyId();

    ( void ) pvArg;

    ulQuickTask1Runs++;
    vTT_MarkDoneAndPark( usMyId );
    return;
}

static void prvSrtSpinTask( void * pvArg )
{
    const uint16_t usMyId = vTT_GetMyId();

    ( void ) pvArg;

    ulSrtStarts++;

    for( ; ; )
    {
        if( vTT_KillRequested( usMyId ) != 0U )
        {
            vTT_MarkDoneAndPark( usMyId );
            return;
        }

        taskYIELD();
    }
}

static void prvHrtPreemptTask( void * pvArg )
{
    const uint16_t usMyId = vTT_GetMyId();

    ( void ) pvArg;

    ulHrtPreemptRuns++;
    vTT_MarkDoneAndPark( usMyId );
    return;
}

static void prvFrameRepeatTask( void * pvArg )
{
    const uint16_t usMyId = vTT_GetMyId();

    ( void ) pvArg;

    ulFrameRuns++;
    vTT_MarkDoneAndPark( usMyId );
    return;
}

static void prvOverheadTask( void * pvArg )
{
    const uint16_t usMyId = vTT_GetMyId();

    ( void ) pvArg;

    ulOverheadRuns++;
    vTT_MarkDoneAndPark( usMyId );
    return;
}

static int prvTestCfgRejectsNullCfg( void )
{
    TT_ErrorCode xErr = TT_ERR_NONE;

    if( xTT_ConfigureScheduler( NULL, 1U, &xErr ) != pdFAIL )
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

    if( xTT_ConfigureScheduler( &xDummy, 0U, &xErr ) != pdFAIL )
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
            .task_name = "BAD_TIME",
            .entry = prvNominalTask,
            .arg = NULL,
            .type = TT_HRT,
            .subframe_id = 0U,
            .start_us = 1000U,
            .end_us = 1000U
        }
    };

    if( xTT_ConfigureScheduler( xBadCfg, 1U, &xErr ) != pdFAIL )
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
            .task_name = "BAD_SF",
            .entry = prvNominalTask,
            .arg = NULL,
            .type = TT_HRT,
            .subframe_id = ( uint16_t ) TT_SUBFRAME_COUNT,
            .start_us = 0U,
            .end_us = 2000U
        }
    };

    if( xTT_ConfigureScheduler( xBadCfg, 1U, &xErr ) != pdFAIL )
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

    for( uint16_t i = 0U; i < ( uint16_t ) ( TT_MAX_HRT_PER_SUBFRAME + 1U ); i++ )
    {
        xCfg[ i ].task_name = "HRT";
        xCfg[ i ].entry = prvNominalTask;
        xCfg[ i ].arg = NULL;
        xCfg[ i ].type = TT_HRT;
        xCfg[ i ].subframe_id = 0U;
        xCfg[ i ].start_us = ( uint32_t ) i * 500U;
        xCfg[ i ].end_us = ( ( uint32_t ) i + 1U ) * 1000U;
    }

    if( xTT_ConfigureScheduler( xCfg, ( uint16_t ) ( TT_MAX_HRT_PER_SUBFRAME + 1U ), &xErr ) != pdFAIL )
    {
        return 1;
    }

    if( xErr != TT_ERR_CFG_TOO_MANY_HRT_IN_SUBFRAME )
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
            .task_name = "OV0",
            .entry = prvQuickTask0,
            .arg = NULL,
            .type = TT_HRT,
            .subframe_id = 0U,
            .start_us = 1000U,
            .end_us = 3000U
        },
        {
            .task_name = "OV1",
            .entry = prvQuickTask1,
            .arg = NULL,
            .type = TT_HRT,
            .subframe_id = 0U,
            .start_us = 2000U,
            .end_us = 3500U
        }
    };

    if( xTT_ConfigureScheduler( xBadCfg, 2U, &xErr ) != pdFAIL )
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
            .task_name = "NOM",
            .entry = prvNominalTask,
            .arg = NULL,
            .type = TT_HRT,
            .subframe_id = 0U,
            .start_us = 0U,
            .end_us = 8000U
        }
    };

    ulNominalRuns = 0U;
    TT_ErrorClear();
    TT_TraceClear();
    prvResetTraceProbes();
    TT_TraceSetSink( prvTraceSink, NULL );
    if( xTT_ConfigureScheduler( xCfg, 1U, &xErr ) != pdPASS )
    {
        return 1;
    }

    vTT_Start();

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

    if( TT_ErrorGetCount( TT_ERR_RT_DEADLINE_MISS ) != 0U )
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
            .task_name = "OVR",
            .entry = prvOverrunTask,
            .arg = NULL,
            .type = TT_HRT,
            .subframe_id = 0U,
            .start_us = 0U,
            .end_us = 2000U
        }
    };

    ulDeadlineTaskStarts = 0U;
    TT_ErrorClear();
    TT_TraceClear();
    prvResetTraceProbes();
    TT_TraceSetSink( prvTraceSink, NULL );
    if( xTT_ConfigureScheduler( xCfg, 1U, &xErr ) != pdPASS )
    {
        return 1;
    }

    vTT_Start();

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

    if( TT_ErrorGetCount( TT_ERR_RT_DEADLINE_MISS ) == 0U )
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
            .task_name = "GAP0",
            .entry = prvQuickTask0,
            .arg = NULL,
            .type = TT_HRT,
            .subframe_id = 0U,
            .start_us = 0U,
            .end_us = 1000U
        },
        {
            .task_name = "GAP1",
            .entry = prvQuickTask1,
            .arg = NULL,
            .type = TT_HRT,
            .subframe_id = 0U,
            .start_us = 2000U,
            .end_us = 3500U
        }
    };

    ulQuickTask0Runs = 0U;
    ulQuickTask1Runs = 0U;
    TT_ErrorClear();
    TT_TraceClear();
    prvResetTraceProbes();
    TT_TraceSetSink( prvTraceSink, NULL );
    if( xTT_ConfigureScheduler( xCfg, 2U, &xErr ) != pdPASS )
    {
        return 1;
    }

    vTT_Start();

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
            .task_name = "SRT_SPIN",
            .entry = prvSrtSpinTask,
            .arg = NULL,
            .type = TT_SRT,
            .subframe_id = 0U,
            .start_us = 0U,
            .end_us = 0U
        },
        {
            .task_name = "HRT_PREEMPT",
            .entry = prvHrtPreemptTask,
            .arg = NULL,
            .type = TT_HRT,
            .subframe_id = 0U,
            .start_us = 2000U,
            .end_us = 8000U
        }
    };

    ulSrtStarts = 0U;
    ulHrtPreemptRuns = 0U;
    TT_ErrorClear();
    TT_TraceClear();
    prvResetTraceProbes();
    TT_TraceSetSink( prvTraceSink, NULL );
    if( xTT_ConfigureScheduler( xCfg, 2U, &xErr ) != pdPASS )
    {
        return 1;
    }

    vTT_Start();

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

    return 0;
}

static int prvTestNoOverlapDuringSrtKillPreempt( void )
{
    TT_ErrorCode xErr = TT_ERR_NONE;
    const TT_TaskCfg xCfg[] =
    {
        {
            .task_name = "SRT_SPIN2",
            .entry = prvSrtSpinTask,
            .arg = NULL,
            .type = TT_SRT,
            .subframe_id = 0U,
            .start_us = 0U,
            .end_us = 0U
        },
        {
            .task_name = "HRT_PREEMPT2",
            .entry = prvHrtPreemptTask,
            .arg = NULL,
            .type = TT_HRT,
            .subframe_id = 0U,
            .start_us = 2000U,
            .end_us = 8000U
        }
    };

    ulSrtStarts = 0U;
    ulHrtPreemptRuns = 0U;
    TT_ErrorClear();
    TT_TraceClear();
    prvResetTraceProbes();
    TT_TraceSetSink( prvTraceSink, NULL );
    if( xTT_ConfigureScheduler( xCfg, 2U, &xErr ) != pdPASS )
    {
        return 1;
    }

    vTT_Start();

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
            .task_name = "FRAME",
            .entry = prvFrameRepeatTask,
            .arg = NULL,
            .type = TT_HRT,
            .subframe_id = 0U,
            .start_us = 0U,
            .end_us = 3000U
        }
    };

    ulFrameRuns = 0U;
    TT_ErrorClear();
    TT_TraceClear();
    prvResetTraceProbes();
    TT_TraceSetSink( prvTraceSink, NULL );
    if( xTT_ConfigureScheduler( xCfg, 1U, &xErr ) != pdPASS )
    {
        return 1;
    }

    vTT_Start();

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
            .task_name = "JIT0",
            .entry = prvQuickTask0,
            .arg = NULL,
            .type = TT_HRT,
            .subframe_id = 0U,
            .start_us = 1500U,
            .end_us = 3000U
        },
        {
            .task_name = "JIT1",
            .entry = prvQuickTask1,
            .arg = NULL,
            .type = TT_HRT,
            .subframe_id = 0U,
            .start_us = 4500U,
            .end_us = 7000U
        }
    };
    TickType_t xExpectedDelta;

    ulQuickTask0Runs = 0U;
    ulQuickTask1Runs = 0U;
    TT_ErrorClear();
    TT_TraceClear();
    prvResetTraceProbes();
    TT_TraceSetSink( prvTraceSink, NULL );
    if( xTT_ConfigureScheduler( xCfg, 2U, &xErr ) != pdPASS )
    {
        return 1;
    }

    vTT_Start();

    if( prvWaitUntil( &ulQuickTask0Runs, 1U, pdMS_TO_TICKS( 300U ) ) == pdFALSE )
    {
        return 1;
    }

    if( prvWaitUntil( &ulQuickTask1Runs, 1U, pdMS_TO_TICKS( 300U ) ) == pdFALSE )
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
        { .task_name = "OVH0", .entry = prvOverheadTask, .arg = NULL, .type = TT_HRT, .subframe_id = 0U, .start_us = 0U,    .end_us = 1000U },
        { .task_name = "OVH1", .entry = prvOverheadTask, .arg = NULL, .type = TT_HRT, .subframe_id = 0U, .start_us = 1000U, .end_us = 2000U },
        { .task_name = "OVH2", .entry = prvOverheadTask, .arg = NULL, .type = TT_HRT, .subframe_id = 0U, .start_us = 2000U, .end_us = 3000U },
        { .task_name = "OVH3", .entry = prvOverheadTask, .arg = NULL, .type = TT_HRT, .subframe_id = 0U, .start_us = 3000U, .end_us = 4000U },
        { .task_name = "OVH4", .entry = prvOverheadTask, .arg = NULL, .type = TT_HRT, .subframe_id = 0U, .start_us = 4000U, .end_us = 5000U },
        { .task_name = "OVH5", .entry = prvOverheadTask, .arg = NULL, .type = TT_HRT, .subframe_id = 0U, .start_us = 5000U, .end_us = 6000U },
        { .task_name = "OVH6", .entry = prvOverheadTask, .arg = NULL, .type = TT_HRT, .subframe_id = 0U, .start_us = 6000U, .end_us = 7000U },
        { .task_name = "OVH7", .entry = prvOverheadTask, .arg = NULL, .type = TT_HRT, .subframe_id = 0U, .start_us = 7000U, .end_us = 8000U }
    };

    ulOverheadRuns = 0U;
    TT_ErrorClear();
    TT_TraceClear();
    prvResetTraceProbes();
    TT_TraceSetSink( prvTraceSink, NULL );

    if( xTT_ConfigureScheduler( xCfg, ( uint16_t ) ( sizeof( xCfg ) / sizeof( xCfg[ 0 ] ) ), &xErr ) != pdPASS )
    {
        return 1;
    }

    vTT_Start();

    if( prvWaitUntil( &ulOverheadRuns, 16U, pdMS_TO_TICKS( 800U ) ) == pdFALSE )
    {
        return 1;
    }

    if( prvWaitForMetricsFrame( 1U, &xSummary, pdMS_TO_TICKS( 500U ) ) == pdFALSE )
    {
        return 1;
    }

    if( xSummary.task_count > TT_CPU_OVERHEAD_TASK_LIMIT )
    {
        return 1;
    }

    if( xSummary.cpu_overhead_x100 > ( TT_CPU_OVERHEAD_MAX_PCT * 100U ) )
    {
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

    vTT_SetMetricsPrintEnabled( 0u );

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

    iRc = prvRunOne( "TTSchedNoOverlap", prvTestNoOverlapDuringSrtKillPreempt );
    if( iRc != 0 ) { goto done; }

    iRc = prvRunOne( "TTSchedFrameRepeat", prvTestFrameRolloverRepeatability );
    if( iRc != 0 ) { goto done; }

    iRc = prvRunOne( "TTSchedJitter", prvTestJitterConsistency );
    if( iRc != 0 ) { goto done; }

    iRc = prvRunOne( "TTSchedCpuOverhead8", prvTestCpuOverheadRequirement8Tasks );
    if( iRc != 0 ) { goto done; }

    printf( "TT SCHED TESTS: PASS\n" );

done:
    vTT_SetMetricsPrintEnabled( 1u );
    return iRc;
}
