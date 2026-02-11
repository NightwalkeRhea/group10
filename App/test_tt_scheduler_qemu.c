#include <stdio.h>
#include <string.h>

#include "FreeRTOS.h"
#include "task.h"

#include "tt_config.h"
#include "tt_error_handling.h"
#include "tt_scheduler.h"
#include "tt_trace.h"

/* Test-only tick pump: drives vTT_TickHook() at 1 tick intervals without
 * patching the upstream demo main.c tick hook. */
static TaskHandle_t xTickPumpTask = NULL;
static volatile BaseType_t xTickPumpEnabled = pdFALSE;

/* Runtime probes for scheduler behavior. */
static volatile uint32_t ulNominalRuns = 0U;
static volatile uint32_t ulDeadlineTaskStarts = 0U;

/* Trace probes captured by the sink (drain task -> sink callback). */
static volatile uint32_t ulSawStartTask0 = 0U;
static volatile uint32_t ulSawEndTask0 = 0U;
static volatile uint32_t ulSawDeadlineMissTask0 = 0U;
static volatile uint32_t ulSawForcedTerminationDeadline = 0U;

static void prvResetTraceProbes( void )
{
    ulSawStartTask0 = 0U;
    ulSawEndTask0 = 0U;
    ulSawDeadlineMissTask0 = 0U;
    ulSawForcedTerminationDeadline = 0U;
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
    }
    else if( ( pxEvent->task_id == 0U ) && ( pxEvent->event == ( uint8_t ) TT_TRACE_TASK_END ) )
    {
        ulSawEndTask0 = 1U;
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
}

static void prvTickPumpTaskBody( void * pvArg )
{
    TickType_t xNextWake = xTaskGetTickCount();

    ( void ) pvArg;

    for( ; ; )
    {
        vTaskDelayUntil( &xNextWake, 1U );

        if( xTickPumpEnabled != pdFALSE )
        {
            vTT_TickHook();
        }
    }
}

static BaseType_t prvEnsureTickPump( void )
{
    if( xTickPumpTask != NULL )
    {
        return pdPASS;
    }

    return xTaskCreate( prvTickPumpTaskBody,
                        "TTPump",
                        configMINIMAL_STACK_SIZE + 128U,
                        NULL,
                        ( UBaseType_t ) ( configMAX_PRIORITIES - 1U ),
                        &xTickPumpTask );
}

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

/* Use task-context raise here because these tests call vTT_TickHook() from a
 * task-based pump (not from a hardware ISR). */
void vTT_ErrorHook( TT_ErrorCode xCode,
                    uint16_t usTaskId,
                    TickType_t xTick )
{
    TT_RaiseError( xCode, usTaskId, xTick, 0U );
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
        /* Give same-priority tasks (including the tick pump) CPU time. */
        taskYIELD();

        /* Once kill is requested, block to let cleanup task run and delete us. */
        if( vTT_KillRequested( usMyId ) != 0U )
        {
            vTaskDelay( 1U );
        }
    }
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

    if( xTT_ConfigureScheduler( xCfg, 1U, &xErr ) != pdPASS )
    {
        return 1;
    }

    vTT_Start();
    TT_TraceSetSink( prvTraceSink, NULL );

    xTickPumpEnabled = pdTRUE;

    if( prvWaitUntil( &ulNominalRuns, 1U, pdMS_TO_TICKS( 200U ) ) == pdFALSE )
    {
        xTickPumpEnabled = pdFALSE;
        return 1;
    }

    if( prvWaitUntil( &ulSawStartTask0, 1U, pdMS_TO_TICKS( 200U ) ) == pdFALSE )
    {
        xTickPumpEnabled = pdFALSE;
        return 1;
    }

    if( prvWaitUntil( &ulSawEndTask0, 1U, pdMS_TO_TICKS( 200U ) ) == pdFALSE )
    {
        xTickPumpEnabled = pdFALSE;
        return 1;
    }

    if( TT_ErrorGetCount( TT_ERR_RT_DEADLINE_MISS ) != 0U )
    {
        xTickPumpEnabled = pdFALSE;
        return 1;
    }

    xTickPumpEnabled = pdFALSE;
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

    if( xTT_ConfigureScheduler( xCfg, 1U, &xErr ) != pdPASS )
    {
        return 1;
    }

    vTT_Start();
    TT_TraceSetSink( prvTraceSink, NULL );

    xTickPumpEnabled = pdTRUE;

    if( prvWaitUntil( &ulDeadlineTaskStarts, 1U, pdMS_TO_TICKS( 200U ) ) == pdFALSE )
    {
        xTickPumpEnabled = pdFALSE;
        return 1;
    }

    if( prvWaitUntil( &ulSawDeadlineMissTask0, 1U, pdMS_TO_TICKS( 250U ) ) == pdFALSE )
    {
        xTickPumpEnabled = pdFALSE;
        return 1;
    }

    if( prvWaitUntil( &ulSawForcedTerminationDeadline, 1U, pdMS_TO_TICKS( 250U ) ) == pdFALSE )
    {
        xTickPumpEnabled = pdFALSE;
        return 1;
    }

    if( TT_ErrorGetCount( TT_ERR_RT_DEADLINE_MISS ) == 0U )
    {
        xTickPumpEnabled = pdFALSE;
        return 1;
    }

    xTickPumpEnabled = pdFALSE;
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

/* A function that runs scheduler-related tests and returns an integer result. 
 * The returned int conveys the tests' outcome (a status or error code). */
int iTTSchedulerRunTests( void )
{
    int iRc;

    iRc = prvEnsureTickPump();
    if( iRc != ( int ) pdPASS )
    {
        printf( "TTSchedTickPump: FAIL\n" );
        return 1;
    }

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

    iRc = prvRunOne( "TTSchedNominalRun", prvTestNominalHrtRun );
    if( iRc != 0 ) { return iRc; }

    iRc = prvRunOne( "TTSchedDeadlineMiss", prvTestDeadlineMiss );
    if( iRc != 0 ) { return iRc; }

    printf( "TT SCHED TESTS: PASS\n" );
    return 0;
}
