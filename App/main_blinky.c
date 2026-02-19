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

/* Standard includes. */
#include <stdio.h>

/* Kernel includes. */
#include "FreeRTOS.h"
#include "task.h"
#include "timers.h"
#include "timeline_comm.h"
#include "tt_generated_schedule.h"
#include "tt_scheduler.h"
#include "tt_trace.h"

/* Startup modes selected at build time using APP_STARTUP_MODE. */
#define mainSTARTUP_MODE_TESTS_AND_RUNTIME    ( 0 )
#define mainSTARTUP_MODE_RUNTIME_ONLY         ( 1 )
#define mainSTARTUP_MODE_MAILBOX_DEMO         ( 2 )

#ifndef APP_STARTUP_MODE
    #define APP_STARTUP_MODE    mainSTARTUP_MODE_TESTS_AND_RUNTIME
#endif

/*-----------------------------------------------------------*/

#if ( APP_STARTUP_MODE == mainSTARTUP_MODE_MAILBOX_DEMO )

    /* Priorities at which the mailbox tasks are created. */
    #define mainMAILBOX_RECEIVE_TASK_PRIORITY    ( tskIDLE_PRIORITY + 2 )
    #define mainMAILBOX_SEND_TASK_PRIORITY       ( tskIDLE_PRIORITY + 1 )

    /* The rate at which data is sent to mailboxes. */
    #define mainTASK_SEND_FREQUENCY_MS           pdMS_TO_TICKS( 200UL )
    #define mainTIMER_SEND_FREQUENCY_MS          pdMS_TO_TICKS( 2000UL )

    /* Values sent to the mailbox receive task from periodic task and timer. */
    #define mainVALUE_SENT_FROM_TASK             ( 100UL )
    #define mainVALUE_SENT_FROM_TIMER            ( 200UL )

static TickType_t lastTaskTick = 0;
static TickType_t lastTimerTick = 0;
static uint32_t missedTask = 0, missedTimer = 0;

typedef struct BlinkyMsg
{
    uint32_t ulValue;
    TickType_t xTick;
} BlinkyMsg_t;

    /* Two independent mailboxes to avoid overwrite between producers. */
static TimelineMailbox_t xMbxFromTask;
static TimelineMailbox_t xMbxFromTimer;
static BlinkyMsg_t xStorageFromTask;
static BlinkyMsg_t xStorageFromTimer;

static TimerHandle_t xTimer = NULL;

#endif /* APP_STARTUP_MODE == mainSTARTUP_MODE_MAILBOX_DEMO */

static void prvBootstrapTask( void * pvParameters );

#if ( APP_STARTUP_MODE == mainSTARTUP_MODE_MAILBOX_DEMO )
static void prvStartMailboxDemo( void );
static void prvMailboxReceiveTask( void * pvParameters );
static void prvMailboxSendTask( void * pvParameters );
static void prvMailboxSendTimerCallback( TimerHandle_t xTimerHandle );
#endif

extern int iTimelineCommRunTests( void );
extern int iTTSchedulerRunTests( void );

/*-----------------------------------------------------------*/

static void prvBootstrapTask( void * pvParameters )
{
    ( void ) pvParameters;

#if ( APP_STARTUP_MODE == mainSTARTUP_MODE_TESTS_AND_RUNTIME )
    int rc = iTimelineCommRunTests();
    configASSERT( rc == 0 );

    rc = iTTSchedulerRunTests();
    configASSERT( rc == 0 );

    /* Reset sink and trace so runtime logs start from a clean phase. */
    vTTTraceSetSink( NULL, NULL );
    vTTTraceClear();

    vGeneratedConfigureScheduler();
    vTTStart();
#elif ( APP_STARTUP_MODE == mainSTARTUP_MODE_RUNTIME_ONLY )
    vGeneratedConfigureScheduler();
    vTTStart();
#elif ( APP_STARTUP_MODE == mainSTARTUP_MODE_MAILBOX_DEMO )
    prvStartMailboxDemo();
#else
    #error "Unsupported APP_STARTUP_MODE value."
#endif

    vTaskDelete( NULL );
}

/*-----------------------------------------------------------*/

#if ( APP_STARTUP_MODE == mainSTARTUP_MODE_MAILBOX_DEMO )

static void prvStartMailboxDemo( void )
{
    const TickType_t xTimerPeriod = mainTIMER_SEND_FREQUENCY_MS;
    BaseType_t xRc;

    vTimelineMailboxInit( &xMbxFromTask, &xStorageFromTask, sizeof( BlinkyMsg_t ) );
    vTimelineMailboxInit( &xMbxFromTimer, &xStorageFromTimer, sizeof( BlinkyMsg_t ) );

    xRc = xTaskCreate( prvMailboxReceiveTask,
                       "Rx",
                       configMINIMAL_STACK_SIZE,
                       NULL,
                       mainMAILBOX_RECEIVE_TASK_PRIORITY,
                       NULL );
    configASSERT( xRc == pdPASS );

    xRc = xTaskCreate( prvMailboxSendTask,
                       "Tx",
                       configMINIMAL_STACK_SIZE,
                       NULL,
                       mainMAILBOX_SEND_TASK_PRIORITY,
                       NULL );
    configASSERT( xRc == pdPASS );

    xTimer = xTimerCreate( "Timer",
                           xTimerPeriod,
                           pdTRUE,
                           NULL,
                           prvMailboxSendTimerCallback );
    configASSERT( xTimer != NULL );
    xRc = xTimerStart( xTimer, 0U );
    configASSERT( xRc == pdPASS );
}

/*-----------------------------------------------------------*/

#endif /* APP_STARTUP_MODE == mainSTARTUP_MODE_MAILBOX_DEMO */

/*-----------------------------------------------------------*/

void main_blinky( void )
{
    BaseType_t xRc;

    xRc = xTaskCreate( prvBootstrapTask,
                       "Boot",
                       configMINIMAL_STACK_SIZE + 512U,
                       NULL,
                       tskIDLE_PRIORITY + 3U,
                       NULL );
    configASSERT( xRc == pdPASS );

    vTaskStartScheduler();

    for( ; ; )
    {
    }
}

/*-----------------------------------------------------------*/

#if ( APP_STARTUP_MODE == mainSTARTUP_MODE_MAILBOX_DEMO )

static void prvMailboxSendTask( void * pvParameters )
{
    TickType_t xNextWakeTime;
    const TickType_t xBlockTime = mainTASK_SEND_FREQUENCY_MS;

    ( void ) pvParameters;
    xNextWakeTime = xTaskGetTickCount();

    for( ; ; )
    {
        BlinkyMsg_t xMsg;

        vTaskDelayUntil( &xNextWakeTime, xBlockTime );

        xMsg.ulValue = mainVALUE_SENT_FROM_TASK;
        xMsg.xTick = xTaskGetTickCount();
        ( void ) xTimelineMailboxWrite( &xMbxFromTask, &xMsg );
    }
}

/*-----------------------------------------------------------*/

static void prvMailboxSendTimerCallback( TimerHandle_t xTimerHandle )
{
    BlinkyMsg_t xMsg;

    ( void ) xTimerHandle;

    xMsg.ulValue = mainVALUE_SENT_FROM_TIMER;
    xMsg.xTick = xTaskGetTickCount();
    ( void ) xTimelineMailboxWrite( &xMbxFromTimer, &xMsg );
}

/*-----------------------------------------------------------*/

static void prvMailboxReceiveTask( void * pvParameters )
{
    static uint32_t ulLastSeqTask = 0U;
    static uint32_t ulLastSeqTimer = 0U;
    static uint32_t ulPrevSeqTask = 0U;
    static uint32_t ulPrevSeqTimer = 0U;
    BlinkyMsg_t xMsg;

    ( void ) pvParameters;

    for( ; ; )
    {
        if( xTimelineMailboxReadIfUpdated( &xMbxFromTask, &xMsg, &ulLastSeqTask ) == pdTRUE )
        {
            uint32_t delta = ulLastSeqTask - ulPrevSeqTask;

            if( delta > 2U )
            {
                missedTask += ( delta / 2U ) - 1U;
            }
            ulPrevSeqTask = ulLastSeqTask;

            configASSERT( xMsg.ulValue == mainVALUE_SENT_FROM_TASK );
            configASSERT( xMsg.xTick >= lastTaskTick );
            lastTaskTick = xMsg.xTick;
            printf( "Message received from task mailbox\r\n" );
        }

        if( xTimelineMailboxReadIfUpdated( &xMbxFromTimer, &xMsg, &ulLastSeqTimer ) == pdTRUE )
        {
            uint32_t delta = ulLastSeqTimer - ulPrevSeqTimer;

            if( delta > 2U )
            {
                missedTimer += ( delta / 2U ) - 1U;
            }
            ulPrevSeqTimer = ulLastSeqTimer;

            configASSERT( xMsg.ulValue == mainVALUE_SENT_FROM_TIMER );
            configASSERT( xMsg.xTick >= lastTimerTick );
            lastTimerTick = xMsg.xTick;
            printf( "Message received from timer mailbox\r\n" );
        }

        vTaskDelay( pdMS_TO_TICKS( 100U ) );

        {
            static TickType_t lastPrint = 0U;
            TickType_t now = xTaskGetTickCount();

            if( ( now - lastPrint ) >= pdMS_TO_TICKS( 1000U ) )
            {
                lastPrint = now;
                printf( "Missed updates: task=%u timer=%u\r\n",
                        ( unsigned ) missedTask, ( unsigned ) missedTimer );
            }
        }
    }
}

/*-----------------------------------------------------------*/

#endif /* APP_STARTUP_MODE == mainSTARTUP_MODE_MAILBOX_DEMO */
