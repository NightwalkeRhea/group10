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

#include "timeline_comm.h"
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
static volatile uint32_t ulMailboxWriteRuns = 0U;
static volatile uint32_t ulMailboxReadRuns = 0U;
static volatile uint32_t ulMailboxReadOk = 0U;
static volatile uint32_t ulMailboxReadFail = 0U;
static volatile uint32_t ulMailboxLastPayload = 0U;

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

typedef struct
{
    uint32_t payload;
    TickType_t tick;
} TT_MailboxMsg_t;

static TimelineMailbox_t xTestMailbox;
static TT_MailboxMsg_t xTestMailboxStorage;
static uint32_t ulMailboxReaderLastSeq = 0U;
static uint32_t ulMailboxReaderPrevPayload = 0U;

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
}

static void prvTraceSink( const TT_TraceEvent * pxEvent,
                          void * pvCtx )
{
    ( void ) pvCtx;

    if( pxEvent == NULL )
    {
        return;
    }

    if( ( pxEvent->task_id == 0U ) && ( pxEvent->event == ( uint8_t ) TT_TRACE_TASK_START ) )
    {
        ulSawStartTask0 = 1U;

        if( xStartTickTask0 == 0U )
        {
            xStartTickTask0 = pxEvent->tick;
        }
    }
    else if( ( pxEvent->task_id == 0U ) && ( pxEvent->event == ( uint8_t ) TT_TRACE_TASK_END ) )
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
    else if( ( pxEvent->task_id == 1U ) && ( pxEvent->event == ( uint8_t ) TT_TRACE_TASK_END ) )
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

static void prvNominalTask( void * pvArg )
{
    const uint16_t usMyId = vTT_GetMyId();

    ( void ) pvArg;

    ulNominalRuns++;
    vTT_MarkDoneAndPark( usMyId );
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
}

static void prvQuickTask1( void * pvArg )
{
    const uint16_t usMyId = vTT_GetMyId();

    ( void ) pvArg;

    ulQuickTask1Runs++;
    vTT_MarkDoneAndPark( usMyId );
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
}

static void prvFrameRepeatTask( void * pvArg )
{
    const uint16_t usMyId = vTT_GetMyId();

    ( void ) pvArg;

    ulFrameRuns++;
    vTT_MarkDoneAndPark( usMyId );
}

static void prvMailboxWriterTask( void * pvArg )
{
    const uint16_t usMyId = vTT_GetMyId();
    TT_MailboxMsg_t xMsg;

    ( void ) pvArg;

    ulMailboxWriteRuns++;
    xMsg.payload = ulMailboxWriteRuns;
    xMsg.tick = xTaskGetTickCount();
    ( void ) xTimelineMailboxWrite( &xTestMailbox, &xMsg );
    vTT_MarkDoneAndPark( usMyId );
}

static void prvMailboxReaderTask( void * pvArg )
{
    const uint16_t usMyId = vTT_GetMyId();
    TT_MailboxMsg_t xMsg;

    ( void ) pvArg;

    ulMailboxReadRuns++;
    if( xTimelineMailboxReadIfUpdated( &xTestMailbox, &xMsg, &ulMailboxReaderLastSeq ) == pdTRUE )
    {
        if( xMsg.payload < ulMailboxReaderPrevPayload )
        {
            ulMailboxReadFail++;
        }
        else
        {
            ulMailboxReaderPrevPayload = xMsg.payload;
            ulMailboxLastPayload = xMsg.payload;
            ulMailboxReadOk++;
        }
    }
    else
    {
        ulMailboxReadFail++;
    }

    vTT_MarkDoneAndPark( usMyId );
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

    if( ( xStartTickTask0 == 0U ) || ( xStartTickTask1 == 0U ) )
    {
        return 1;
    }

    xExpectedDelta =
        ( TickType_t ) ( ( ( 4500UL * configTICK_RATE_HZ ) / 1000000UL ) -
                         ( ( 1500UL * configTICK_RATE_HZ ) / 1000000UL ) );

    if( xStartTickTask1 < xStartTickTask0 )
    {
        return 1;
    }

    {
        TickType_t xObservedDelta = xStartTickTask1 - xStartTickTask0;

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

/* prvTestMailboxIntegrationUnderTimeline is a static test function that initializes a timeline mailbox and scheduler with two tasks (writer "MBX_W" active 0–1500µs and reader "MBX_R" active 2000–5000µs), clears traces and counters, starts the scheduler, and waits for at least three successful mailbox reads within 700 ms. It returns 0 on success and 1 on failure, also checking there are no read failures, that read runs ≥ successful reads, and that the last payload is nonzero */
static int prvTestMailboxIntegrationUnderTimeline( void )
{
    TT_ErrorCode xErr = TT_ERR_NONE;
    const TT_TaskCfg xCfg[] =
    {
        {
            .task_name = "MBX_W",
            .entry = prvMailboxWriterTask,
            .arg = NULL,
            .type = TT_HRT,
            .subframe_id = 0U,
            .start_us = 0U,
            .end_us = 1500U
        },
        {
            .task_name = "MBX_R",
            .entry = prvMailboxReaderTask,
            .arg = NULL,
            .type = TT_HRT,
            .subframe_id = 0U,
            .start_us = 2000U,
            .end_us = 5000U
        }
    };

    vTimelineMailboxInit( &xTestMailbox, &xTestMailboxStorage, sizeof( TT_MailboxMsg_t ) );
    ulMailboxWriteRuns = 0U;
    ulMailboxReadRuns = 0U;
    ulMailboxReadOk = 0U;
    ulMailboxReadFail = 0U;
    ulMailboxLastPayload = 0U;
    ulMailboxReaderLastSeq = 0U;
    ulMailboxReaderPrevPayload = 0U;

    TT_ErrorClear();
    TT_TraceClear();
    prvResetTraceProbes();
    TT_TraceSetSink( prvTraceSink, NULL );
    if( xTT_ConfigureScheduler( xCfg, 2U, &xErr ) != pdPASS )
    {
        return 1;
    }

    vTT_Start();

    /* Wait for a few major-frame iterations of writer->reader exchange. */
    if( prvWaitUntil( &ulMailboxReadOk, 3U, pdMS_TO_TICKS( 700U ) ) == pdFALSE )
    {
        return 1;
    }

    if( ulMailboxReadFail != 0U )
    {
        return 1;
    }

    if( ulMailboxReadRuns < ulMailboxReadOk )
    {
        return 1;
    }

    if( ulMailboxLastPayload == 0U )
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
    int iRc;

    iRc = prvRunOne( "TTSchedCfgNull", prvTestCfgRejectsNullCfg );
    if( iRc != 0 ) { return iRc; }

    iRc = prvRunOne( "TTSchedCfgCount", prvTestCfgRejectsZeroTaskCount );
    if( iRc != 0 ) { return iRc; }

    iRc = prvRunOne( "TTSchedCfgTimeOrder", prvTestCfgRejectsTimeOrder );
    if( iRc != 0 ) { return iRc; }

    iRc = prvRunOne( "TTSchedCfgSubframe", prvTestCfgRejectsInvalidSubframe );
    if( iRc != 0 ) { return iRc; }

    iRc = prvRunOne( "TTSchedCfgTooManyHrt", prvTestCfgRejectsTooManyHrtInSubframe );
    if( iRc != 0 ) { return iRc; }

    iRc = prvRunOne( "TTSchedCfgOverlap", prvTestCfgRejectsHrtOverlap );
    if( iRc != 0 ) { return iRc; }

    iRc = prvRunOne( "TTMailboxIntegration", prvTestMailboxIntegrationUnderTimeline );
    if( iRc != 0 ) { return iRc; }

    iRc = prvRunOne( "TTSchedNominalRun", prvTestNominalHrtRun );
    if( iRc != 0 ) { return iRc; }

    iRc = prvRunOne( "TTSchedDeadlineMiss", prvTestDeadlineMiss );
    if( iRc != 0 ) { return iRc; }

    iRc = prvRunOne( "TTSchedMinimalGap", prvTestMinimalGap );
    if( iRc != 0 ) { return iRc; }

    iRc = prvRunOne( "TTSchedSrtPreempt", prvTestSrtPreemptionByHrt );
    if( iRc != 0 ) { return iRc; }

    iRc = prvRunOne( "TTSchedFrameRepeat", prvTestFrameRolloverRepeatability );
    if( iRc != 0 ) { return iRc; }

    iRc = prvRunOne( "TTSchedJitter", prvTestJitterConsistency );
    if( iRc != 0 ) { return iRc; }

    printf( "TT SCHED TESTS: PASS\n" );
    return 0;
}
