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

#include "tt_tasks.h"
#include "tt_scheduler.h"
#include "timeline_comm.h"
#include "tt_trace.h"

#include <string.h>

#ifndef TT_TASK_MAILBOX_LOG
    #define TT_TASK_MAILBOX_LOG    ( 1 )
#endif

typedef enum
{
    TT_MBX_RAW_INPUT = 1u,
    TT_MBX_FILTERED_INPUT = 2u,
    TT_MBX_LOCAL_REQUEST = 3u,
    TT_MBX_CAN_STATE = 4u,
    TT_MBX_OUTPUT_COMMAND = 5u,
    TT_MBX_DIAGNOSTICS = 6u
} TT_TaskMailboxId;

typedef struct
{
    uint8_t bytes[ 8 ];
    TickType_t tick;
} TT_TaskMailboxMsg;

/* =========================
 * Shared memory (polled)
 * ========================= */

static uint8_t gpio_state[ 8 ];
static uint8_t raw_inputs[ 8 ];
static uint8_t filtered_inputs[ 8 ];
static uint8_t local_requests[ 8 ];

static uint8_t can_rx_buffer[ 8 ];
static uint8_t can_state[ 8 ];
static uint8_t can_tx_buffer[ 8 ];

static uint8_t output_commands[ 8 ];
static uint8_t diag_events[ 8 ];

/* =========================
 * Task-local mailbox links
 * ========================= */

static TimelineMailbox_t xRawInputMailbox;
static TimelineMailbox_t xFilteredInputMailbox;
static TimelineMailbox_t xLocalRequestMailbox;
static TimelineMailbox_t xCanStateMailbox;
static TimelineMailbox_t xOutputCommandMailbox;
static TimelineMailbox_t xDiagnosticsMailbox;

static TT_TaskMailboxMsg xRawInputStorage;
static TT_TaskMailboxMsg xFilteredInputStorage;
static TT_TaskMailboxMsg xLocalRequestStorage;
static TT_TaskMailboxMsg xCanStateStorage;
static TT_TaskMailboxMsg xOutputCommandStorage;
static TT_TaskMailboxMsg xDiagnosticsStorage;

/* One consumer sequence per mailbox reader. */
static uint32_t ulSeqRawByDebounce;
static uint32_t ulSeqFilteredByLocal;
static uint32_t ulSeqLocalByBody;
static uint32_t ulSeqCanByBody;
static uint32_t ulSeqOutputByOutput;
static uint32_t ulSeqOutputByLogger;
static uint32_t ulSeqDiagByLogger;

static uint8_t ucTaskMailboxesInitialized;

/* =========================
 * WCET simulation helper
 * ========================= */

static void busy_wait( uint32_t loops )
{
    for( volatile uint32_t i = 0; i < loops; i++ )
    {
        __asm volatile( "nop" );
    }
}

static void prvInitTaskMailboxes( void )
{
    if( ucTaskMailboxesInitialized != 0u )
    {
        return;
    }

    vTimelineMailboxInit( &xRawInputMailbox, &xRawInputStorage, sizeof( xRawInputStorage ) );
    vTimelineMailboxInit( &xFilteredInputMailbox, &xFilteredInputStorage, sizeof( xFilteredInputStorage ) );
    vTimelineMailboxInit( &xLocalRequestMailbox, &xLocalRequestStorage, sizeof( xLocalRequestStorage ) );
    vTimelineMailboxInit( &xCanStateMailbox, &xCanStateStorage, sizeof( xCanStateStorage ) );
    vTimelineMailboxInit( &xOutputCommandMailbox, &xOutputCommandStorage, sizeof( xOutputCommandStorage ) );
    vTimelineMailboxInit( &xDiagnosticsMailbox, &xDiagnosticsStorage, sizeof( xDiagnosticsStorage ) );

    ulSeqRawByDebounce = 0u;
    ulSeqFilteredByLocal = 0u;
    ulSeqLocalByBody = 0u;
    ulSeqCanByBody = 0u;
    ulSeqOutputByOutput = 0u;
    ulSeqOutputByLogger = 0u;
    ulSeqDiagByLogger = 0u;

    ucTaskMailboxesInitialized = 1u;
}

static void prvLogMailboxWrite( uint16_t usTaskId,
                                TT_TaskMailboxId xMailboxId )
{
#if ( TT_TASK_MAILBOX_LOG == 1 )
    TT_TraceLog( TT_TRACE_MAILBOX_WRITE, usTaskId, ( uint16_t ) xMailboxId );
#else
    ( void ) usTaskId;
    ( void ) xMailboxId;
#endif
}

static void prvLogMailboxRead( uint16_t usTaskId,
                               TT_TaskMailboxId xMailboxId,
                               BaseType_t xReadUpdated )
{
#if ( TT_TASK_MAILBOX_LOG == 1 )
    uint16_t usInfo = ( uint16_t ) ( ( ( uint16_t ) xMailboxId << 8 ) |
                                     ( uint16_t ) ( ( xReadUpdated != pdFALSE ) ? 1u : 0u ) );
    TT_TraceLog( TT_TRACE_MAILBOX_READ, usTaskId, usInfo );
#else
    ( void ) usTaskId;
    ( void ) xMailboxId;
    ( void ) xReadUpdated;
#endif
}

static void prvMailboxWriteBytes( TimelineMailbox_t * pxMailbox,
                                  uint16_t usTaskId,
                                  TT_TaskMailboxId xMailboxId,
                                  const uint8_t * pucData,
                                  BaseType_t xEnableLog )
{
    TT_TaskMailboxMsg xMsg;

    ( void ) memcpy( xMsg.bytes, pucData, sizeof( xMsg.bytes ) );
    xMsg.tick = xTaskGetTickCount();

    ( void ) xTimelineMailboxWrite( pxMailbox, &xMsg );
    if( xEnableLog != pdFALSE )
    {
        prvLogMailboxWrite( usTaskId, xMailboxId );
    }
}

static BaseType_t xMailboxReadBytesIfUpdated( const TimelineMailbox_t * pxMailbox,
                                              uint32_t * pulLastSeq,
                                              uint16_t usTaskId,
                                              TT_TaskMailboxId xMailboxId,
                                              uint8_t * pucDataOut,
                                              BaseType_t xEnableLog )
{
    TT_TaskMailboxMsg xMsg;
    BaseType_t xUpdated;

    xUpdated = xTimelineMailboxReadIfUpdated( pxMailbox, &xMsg, pulLastSeq );

    if( xUpdated == pdTRUE )
    {
        ( void ) memcpy( pucDataOut, xMsg.bytes, sizeof( xMsg.bytes ) );
        if( xEnableLog != pdFALSE )
        {
            prvLogMailboxRead( usTaskId, xMailboxId, xUpdated );
        }
    }

    return xUpdated;
}

/* =========================
 * Hard Real-Time tasks
 * ========================= */

/* T1 — Digital Input Scan */
void vTask1_InputScan( void * arg )
{
    uint16_t usId;

    ( void ) arg;
    usId = vTT_GetMyId();
    prvInitTaskMailboxes();

    /* Simulate GPIO polling. */
    for( uint8_t i = 0; i < 8u; i++ )
    {
        raw_inputs[ i ] = gpio_state[ i ];
    }

    prvMailboxWriteBytes( &xRawInputMailbox, usId, TT_MBX_RAW_INPUT, raw_inputs, pdTRUE );

    busy_wait( 300u );

    if( vTT_KillRequested( usId ) != 0u )
    {
        vTT_MarkDoneAndPark( usId );
    }

    vTT_MarkDoneAndPark( usId );
}

/* T2 — Debounce & Filtering */
void vTask2_Debounce( void * arg )
{
    uint16_t usId;

    ( void ) arg;
    usId = vTT_GetMyId();
    prvInitTaskMailboxes();

    ( void ) xMailboxReadBytesIfUpdated( &xRawInputMailbox,
                                         &ulSeqRawByDebounce,
                                         usId,
                                         TT_MBX_RAW_INPUT,
                                         raw_inputs,
                                         pdTRUE );

    for( uint8_t i = 0; i < 8u; i++ )
    {
        filtered_inputs[ i ] = ( raw_inputs[ i ] != 0u );
    }

    prvMailboxWriteBytes( &xFilteredInputMailbox, usId, TT_MBX_FILTERED_INPUT, filtered_inputs, pdTRUE );

    busy_wait( 350u );

    if( vTT_KillRequested( usId ) != 0u )
    {
        vTT_MarkDoneAndPark( usId );
    }

    vTT_MarkDoneAndPark( usId );
}

/* T3 — Local Input Processing */
void vTask3_LocalProcessing( void * arg )
{
    uint16_t usId;

    ( void ) arg;
    usId = vTT_GetMyId();
    prvInitTaskMailboxes();

    ( void ) xMailboxReadBytesIfUpdated( &xFilteredInputMailbox,
                                         &ulSeqFilteredByLocal,
                                         usId,
                                         TT_MBX_FILTERED_INPUT,
                                         filtered_inputs,
                                         pdTRUE );

    for( uint8_t i = 0; i < 8u; i++ )
    {
        local_requests[ i ] = filtered_inputs[ i ];
    }

    prvMailboxWriteBytes( &xLocalRequestMailbox, usId, TT_MBX_LOCAL_REQUEST, local_requests, pdTRUE );

    busy_wait( 400u );

    if( vTT_KillRequested( usId ) != 0u )
    {
        vTT_MarkDoneAndPark( usId );
    }

    vTT_MarkDoneAndPark( usId );
}

/* T4 — CAN RX Processing */
void vTask4_CANRX( void * arg )
{
    uint16_t usId;

    ( void ) arg;
    usId = vTT_GetMyId();
    prvInitTaskMailboxes();

    for( uint8_t i = 0; i < 8u; i++ )
    {
        can_state[ i ] = can_rx_buffer[ i ];
    }

    prvMailboxWriteBytes( &xCanStateMailbox, usId, TT_MBX_CAN_STATE, can_state, pdTRUE );

    busy_wait( 300u );

    if( vTT_KillRequested( usId ) != 0u )
    {
        vTT_MarkDoneAndPark( usId );
    }

    vTT_MarkDoneAndPark( usId );
}

/* T5 — Body Logic */
void vTask5_BodyLogic( void * arg )
{
    uint16_t usId;

    ( void ) arg;
    usId = vTT_GetMyId();
    prvInitTaskMailboxes();

    ( void ) xMailboxReadBytesIfUpdated( &xLocalRequestMailbox,
                                         &ulSeqLocalByBody,
                                         usId,
                                         TT_MBX_LOCAL_REQUEST,
                                         local_requests,
                                         pdTRUE );

    ( void ) xMailboxReadBytesIfUpdated( &xCanStateMailbox,
                                         &ulSeqCanByBody,
                                         usId,
                                         TT_MBX_CAN_STATE,
                                         can_state,
                                         pdTRUE );

    for( uint8_t i = 0; i < 8u; i++ )
    {
        output_commands[ i ] = local_requests[ i ] | can_state[ i ];
    }

    prvMailboxWriteBytes( &xOutputCommandMailbox, usId, TT_MBX_OUTPUT_COMMAND, output_commands, pdTRUE );

    busy_wait( 450u );

    if( vTT_KillRequested( usId ) != 0u )
    {
        vTT_MarkDoneAndPark( usId );
    }

    vTT_MarkDoneAndPark( usId );
}

/* T6 — Output & Actuation */
void vTask6_Output( void * arg )
{
    uint16_t usId;

    ( void ) arg;
    usId = vTT_GetMyId();
    prvInitTaskMailboxes();

    ( void ) xMailboxReadBytesIfUpdated( &xOutputCommandMailbox,
                                         &ulSeqOutputByOutput,
                                         usId,
                                         TT_MBX_OUTPUT_COMMAND,
                                         output_commands,
                                         pdTRUE );

    for( uint8_t i = 0; i < 8u; i++ )
    {
        can_tx_buffer[ i ] = output_commands[ i ];
    }

    busy_wait( 300u );

    if( vTT_KillRequested( usId ) != 0u )
    {
        vTT_MarkDoneAndPark( usId );
    }

    vTT_MarkDoneAndPark( usId );
}

/* =========================
 * Soft Real-Time tasks
 * ========================= */

/* T7 — Diagnostics */
void vTask7_Diagnostics( void * arg )
{
    uint16_t usId;

    ( void ) arg;
    usId = vTT_GetMyId();
    prvInitTaskMailboxes();

    diag_events[ 0 ]++;
    diag_events[ 1 ] = output_commands[ 0 ];

    prvMailboxWriteBytes( &xDiagnosticsMailbox, usId, TT_MBX_DIAGNOSTICS, diag_events, pdFALSE );

    busy_wait( 200u );

    if( vTT_KillRequested( usId ) != 0u )
    {
        vTT_MarkDoneAndPark( usId );
    }

    vTT_MarkDoneAndPark( usId );
}

/* T8 — Event Logging */
void vTask8_Logging( void * arg )
{
    uint16_t usId;

    ( void ) arg;
    usId = vTT_GetMyId();
    prvInitTaskMailboxes();

    ( void ) xMailboxReadBytesIfUpdated( &xOutputCommandMailbox,
                                         &ulSeqOutputByLogger,
                                         usId,
                                         TT_MBX_OUTPUT_COMMAND,
                                         output_commands,
                                         pdFALSE );

    ( void ) xMailboxReadBytesIfUpdated( &xDiagnosticsMailbox,
                                         &ulSeqDiagByLogger,
                                         usId,
                                         TT_MBX_DIAGNOSTICS,
                                         diag_events,
                                         pdFALSE );

    busy_wait( 200u );

    if( vTT_KillRequested( usId ) != 0u )
    {
        vTT_MarkDoneAndPark( usId );
    }

    vTT_MarkDoneAndPark( usId );
}
