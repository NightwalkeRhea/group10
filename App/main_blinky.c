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

/******************************************************************************
 * This project provides two demo applications.  A simple blinky style project,
 * and a more comprehensive test and demo application.  The
 * mainCREATE_SIMPLE_BLINKY_DEMO_ONLY setting in main.c is used to select
 * between the two.  See the notes on using mainCREATE_SIMPLE_BLINKY_DEMO_ONLY
 * in main.c.  This file implements the simply blinky version.
 *
 * This file only contains the source code that is specific to the basic demo.
 * Generic functions, such FreeRTOS hook functions, are defined in main.c.
 ******************************************************************************
 *
 * main_blinky() creates one queue, one software timer, and two tasks.  It then
 * starts the scheduler.
 *
 * The Queue Send Task:
 * The queue send task is implemented by the prvQueueSendTask() function in
 * this file.  It uses vTaskDelayUntil() to create a periodic task that sends
 * the value 100 to the queue every 200 (simulated) milliseconds.
 *
 * The Queue Send Software Timer:
 * The timer is an auto-reload timer with a period of two (simulated) seconds.
 * Its callback function writes the value 200 to the queue.  The callback
 * function is implemented by prvQueueSendTimerCallback() within this file.
 *
 * The Queue Receive Task:
 * The queue receive task is implemented by the prvQueueReceiveTask() function
 * in this file.  prvQueueReceiveTask() waits for data to arrive on the queue.
 * When data is received, the task checks the value of the data, then outputs a
 * message to indicate if the data came from the queue send task or the queue
 * send software timer.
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

/* Priorities at which the tasks are created. */
#define mainQUEUE_RECEIVE_TASK_PRIORITY    ( tskIDLE_PRIORITY + 2 )
#define mainQUEUE_SEND_TASK_PRIORITY       ( tskIDLE_PRIORITY + 1 )

/* The rate at which data is sent to the queue.  The times are converted from
 * milliseconds to ticks using the pdMS_TO_TICKS() macro. */
#define mainTASK_SEND_FREQUENCY_MS         pdMS_TO_TICKS( 200UL )
#define mainTIMER_SEND_FREQUENCY_MS        pdMS_TO_TICKS( 2000UL )

/* The number of items the queue can hold at once. */
#define mainQUEUE_LENGTH                   ( 2 )

/* The values sent to the queue receive task from the queue send task and the
 * queue send software timer respectively. */
#define mainVALUE_SENT_FROM_TASK           ( 100UL )
#define mainVALUE_SENT_FROM_TIMER          ( 200UL )

/*-----------------------------------------------------------*/
static TickType_t lastTaskTick = 0;
static TickType_t lastTimerTick = 0;
static uint32_t missedTask = 0, missedTimer = 0;


/*
 * The tasks as described in the comments at the top of this file.
 */
static void prvQueueReceiveTask( void * pvParameters );
static void prvQueueSendTask( void * pvParameters );

/*
 * The callback function executed when the software timer expires.
 */
static void prvQueueSendTimerCallback( TimerHandle_t xTimerHandle );

/*-----------------------------------------------------------*/
/*
 * the latest-value mailbox payload. 
 */
typedef struct {
    uint32_t ulValue;
    TickType_t xTick;
} BlinkyMsg_t;

/* two indep. mailboxes to avoid overwriting across differenc procedures. */
static TimelineMailbox_t xMbxFromTask;
static TimelineMailbox_t xMbxFromTimer;
static BlinkyMsg_t xStorageFromTask;
static BlinkyMsg_t xStorageFromTimer;

/* A software timer that is started from the tick hook. */
static TimerHandle_t xTimer = NULL;

/* Test function for intercommunication */
static void vTimelineCommTestTask(void *pvParameters);
/*-----------------------------------------------------------*/
extern int iTimelineCommRunTests(void);
extern int iTTSchedulerRunTests( void );

static void vTimelineCommTestTask(void *pvParameters){
    (void) pvParameters;

    int rc = iTimelineCommRunTests();
    configASSERT(rc == 0);

    rc = iTTSchedulerRunTests();
    configASSERT( rc == 0 );

    /* Tests use a private trace sink for assertions.
     * Reset it so vTTStart() installs the default print sink. */
    vTTTraceSetSink( NULL, NULL );
    /* Drop any residual test-phase events so runtime trace starts cleanly. */
    vTTTraceClear();

    /* After tests pass, switch to generated timeline and start periodic runtime. */
    vGeneratedConfigureScheduler();
    vTTStart();

    for ( ;; ){
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
/*** SEE THE COMMENTS AT THE TOP OF THIS FILE ***/
void main_blinky( void )
{
    const TickType_t xTimerPeriod = mainTIMER_SEND_FREQUENCY_MS;

    /* Init the two mailboxes. */
    vTimelineMailboxInit (&xMbxFromTask, &xStorageFromTask, sizeof(BlinkyMsg_t));
    vTimelineMailboxInit (&xMbxFromTimer, &xStorageFromTimer, sizeof(BlinkyMsg_t));

    /* TODO TraceRecorder (Tweak 4): Setting a name for the queue (optional). */
    

    /* Start the two tasks as described in the comments at the top of this
        * file. */
    xTaskCreate( prvQueueReceiveTask,             /* The function that implements the task. */
                    "Rx",                            /* The text name assigned to the task - for debug only as it is not used by the kernel. */
                    configMINIMAL_STACK_SIZE,        /* The size of the stack to allocate to the task. */
                    NULL,                            /* The parameter passed to the task - not used in this simple case. */
                    mainQUEUE_RECEIVE_TASK_PRIORITY,  /* The priority assigned to the task. */
                    NULL );                          /* The task handle is not required, so NULL is passed. */

    xTaskCreate( prvQueueSendTask, "TX", configMINIMAL_STACK_SIZE, NULL, mainQUEUE_SEND_TASK_PRIORITY, NULL );
    xTaskCreate( vTimelineCommTestTask, "TLTest", configMINIMAL_STACK_SIZE + 256, NULL, tskIDLE_PRIORITY + 2, NULL);
    /* Create the software timer, but don't start it yet. */
    xTimer = xTimerCreate( "Timer",                     /* The text name assigned to the software timer - for debug only as it is not used by the kernel. */
                            xTimerPeriod,                /* The period of the software timer in ticks. */
                            pdTRUE,                      /* xAutoReload is set to pdTRUE, so this is an auto-reload timer. */
                            NULL,                        /* The timer's ID is not used. */
                            prvQueueSendTimerCallback ); /* The function executed when the timer expires. */
    configASSERT(xTimer != NULL );
    xTimerStart( xTimer, 0 );                           /* The scheduler has not started so use a block time of 0. */

    /* Start the tasks and timer running. */
    vTaskStartScheduler();

    /* If all is well, the scheduler will now be running, and the following
     * line will never be reached.  If the following line does execute, then
     * there was insufficient FreeRTOS heap memory available for the idle and/or
     * timer tasks	to be created.  See the memory management section on the
     * FreeRTOS web site for more details.  NOTE: This demo uses static allocation
     * for the idle and timer tasks so this line should never execute. */
    for( ; ; )
    {
    }
}
/*-----------------------------------------------------------*/

static void prvQueueSendTask( void * pvParameters )
{
    TickType_t xNextWakeTime;
    const TickType_t xBlockTime = mainTASK_SEND_FREQUENCY_MS;


    /* Prevent the compiler warning about the unused parameter. */
    ( void ) pvParameters;

    /* Initialise xNextWakeTime - this only needs to be done once. */
    xNextWakeTime = xTaskGetTickCount();

    for( ; ; )
    {
        /* Place this task in the blocked state until it is time to run again.
         * The block time is specified in ticks, pdMS_TO_TICKS() was used to
         * convert a time specified in milliseconds into a time specified in ticks.
         * While in the Blocked state this task will not consume any CPU time. */      
        vTaskDelayUntil( &xNextWakeTime, xBlockTime );
        BlinkyMsg_t xMsg;
        xMsg.ulValue = mainVALUE_SENT_FROM_TASK;
        xMsg.xTick = xTaskGetTickCount();
        
        // write to the mailbox. Why are we casting to void? AAAA ok. 
        (void) xTimelineMailboxWrite(&xMbxFromTask, &xMsg);
    }
}
/*-----------------------------------------------------------*/

static void prvQueueSendTimerCallback( TimerHandle_t xTimerHandle )
{

    /* This is the software timer callback function.  The software timer has a
     * period of two seconds and is reset each time a key is pressed.  This
     * callback function will execute if the timer expires, which will only happen
     * if a key is not pressed for two seconds. */

    /* Avoid compiler warnings resulting from the unused parameter. */
    ( void ) xTimerHandle;
    BlinkyMsg_t xMsg;
    xMsg.ulValue = mainVALUE_SENT_FROM_TIMER;
    xMsg.xTick = xTaskGetTickCount();
    // write to the other mailbox that's from the timer.
    (void) xTimelineMailboxWrite(&xMbxFromTimer, &xMsg);
}
/*-----------------------------------------------------------*/

static void prvQueueReceiveTask( void * pvParameters )
{

    /* Prevent the compiler warning about the unused parameter. */
    ( void ) pvParameters;

    /* TraceRecorder: Registering a channel name for the user events. */
    TraceStringHandle_t xUserEventLogChannel;
    xTraceStringRegister("Log", &xUserEventLogChannel);

    static uint32_t ulLastSeqTask = 0U;
    static uint32_t ulLastSeqTimer = 0U;
    static uint32_t ulPrevSeqTask = 0U;
    static uint32_t ulPrevSeqTimer = 0U;

    BlinkyMsg_t xMsg;
    for( ; ; )
    {
        /* Poll the mailbox from task */
        /*  To get here something must have been received from the queue, but
         * is it an expected value? */
        
            /* It is normally not good to call printf() from an embedded system,
             * although it is ok in this simulated case. */
        
            /******************************************************************
             * TODO TraceRecorder (Tweak 5): Added User Events (xTracePrint).
             * Can be a better alternative to printf (faster and thread-safe).
             * xTracePrint is similar to puts(), i.e. strings only.
             * xTracePrintF is similar to printf (with integer arguments).
             * Examples:
             *  xTracePrint(channel, "Something happened!");
             *  xTracePrintF(channel, "Value 1: %d, Value 2: %d", val1, val2);
             * See trcPrint.h for details.
             *****************************************************************/
    if( xTimelineMailboxReadIfUpdated( &xMbxFromTask, &xMsg, &ulLastSeqTask ) == pdTRUE )
    {
        uint32_t delta = ulLastSeqTask - ulPrevSeqTask;

        /* Each write increments seq by 2 (odd->even), so missed writes = (delta/2 - 1). */
        if( delta > 2U )
        {
            missedTask += ( delta / 2U ) - 1U;
        }
        ulPrevSeqTask = ulLastSeqTask;

        configASSERT( xMsg.ulValue == mainVALUE_SENT_FROM_TASK );
        configASSERT( xMsg.xTick >= lastTaskTick );
        lastTaskTick = xMsg.xTick;

        printf( "Message received from task In mailbox\r\n" );
    }

        /* Poll mailbox from timer. */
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

            printf( "Message received from software timer in mailbox\r\n" );
        }
        vTaskDelay(pdMS_TO_TICKS(5000U));
        static TickType_t lastPrint = 0;
        TickType_t now = xTaskGetTickCount();
        if( ( now - lastPrint ) >= pdMS_TO_TICKS(1000) )
        {
            lastPrint = now;
            printf("Missed updates: task=%u timer=%u\r\n",
            (unsigned) missedTask, (unsigned) missedTimer );
        }
    }
}
/*-----------------------------------------------------------*/
