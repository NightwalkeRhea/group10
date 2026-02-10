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

#include "FreeRTOS.h"
#include "atomic.h"
#include "timeline_comm.h"

#include <string.h>

#ifndef TL_COMM_MAX_READ_ATTEMPTS
    #define TL_COMM_MAX_READ_ATTEMPTS    ( 2U )
#endif

static void prvTimelineMemoryBarrier( void )
{
    portMEMORY_BARRIER();
}

static BaseType_t prvMailboxTryReadOnce( const TimelineMailbox_t * pxMailbox,
                                         void * pvOut )
{
    uint32_t ulSeqBefore;
    uint32_t ulSeqAfter;

    ulSeqBefore = pxMailbox->ulSeq;

    if( ( ulSeqBefore & 1U ) != 0U )
    {
        return pdFALSE;
    }

    prvTimelineMemoryBarrier();
    ( void ) memcpy( pvOut, pxMailbox->pucBuffer, pxMailbox->xItemSize );
    prvTimelineMemoryBarrier();

    ulSeqAfter = pxMailbox->ulSeq;

    return ( ulSeqBefore == ulSeqAfter ) ? pdTRUE : pdFALSE;
}

void vTimelineMailboxInit( TimelineMailbox_t * pxMailbox,
                           void * pvStorage,
                           size_t xItemSize )
{
    configASSERT( pxMailbox != NULL );
    configASSERT( pvStorage != NULL );
    configASSERT( xItemSize > 0U );

    pxMailbox->ulSeq = 0U;
    pxMailbox->xItemSize = xItemSize;
    pxMailbox->pucBuffer = ( uint8_t * ) pvStorage;

    ( void ) memset( pxMailbox->pucBuffer, 0, xItemSize );
    prvTimelineMemoryBarrier();
}

BaseType_t xTimelineMailboxWrite( TimelineMailbox_t * pxMailbox,
                                  const void * pvItem )
{
    configASSERT( pxMailbox != NULL );
    configASSERT( pvItem != NULL );
    configASSERT( pxMailbox->pucBuffer != NULL );
    configASSERT( pxMailbox->xItemSize > 0U );

    /* Single writer model: odd seq marks "write in progress". */
    pxMailbox->ulSeq++;
    prvTimelineMemoryBarrier();

    ( void ) memcpy( pxMailbox->pucBuffer, pvItem, pxMailbox->xItemSize );
    prvTimelineMemoryBarrier();

    pxMailbox->ulSeq++;

    return pdTRUE;
}

BaseType_t xTimelineMailboxRead( const TimelineMailbox_t * pxMailbox,
                                 void * pvOut )
{
    UBaseType_t uxAttempt;

    configASSERT( pxMailbox != NULL );
    configASSERT( pvOut != NULL );
    configASSERT( pxMailbox->pucBuffer != NULL );
    configASSERT( pxMailbox->xItemSize > 0U );

    for( uxAttempt = 0U; uxAttempt < ( UBaseType_t ) TL_COMM_MAX_READ_ATTEMPTS; uxAttempt++ )
    {
        if( prvMailboxTryReadOnce( pxMailbox, pvOut ) == pdTRUE )
        {
            return pdTRUE;
        }
    }

    return pdFALSE;
}

BaseType_t xTimelineMailboxReadIfUpdated( const TimelineMailbox_t * pxMailbox,
                                          void * pvOut,
                                          uint32_t * pulLastSeq )
{
    uint32_t ulCurrentSeq;

    configASSERT( pxMailbox != NULL );
    configASSERT( pvOut != NULL );
    configASSERT( pulLastSeq != NULL );

    ulCurrentSeq = pxMailbox->ulSeq;

    if( ( ( ulCurrentSeq & 1U ) == 0U ) && ( ulCurrentSeq != *pulLastSeq ) )
    {
        if( xTimelineMailboxRead( pxMailbox, pvOut ) == pdTRUE )
        {
            ulCurrentSeq = pxMailbox->ulSeq;

            if( ( ulCurrentSeq & 1U ) == 0U )
            {
                *pulLastSeq = ulCurrentSeq;
                return pdTRUE;
            }
        }
    }

    return pdFALSE;
}

uint32_t ulTimelineMailboxGetSeq( const TimelineMailbox_t * pxMailbox )
{
    configASSERT( pxMailbox != NULL );
    return pxMailbox->ulSeq;
}

void vTimelineEventBitsInit( TimelineEventBits_t * pxEvent )
{
    configASSERT( pxEvent != NULL );
    pxEvent->ulBits = 0U;
    prvTimelineMemoryBarrier();
}

void vTimelineEventBitsSet( TimelineEventBits_t * pxEvent,
                            uint32_t ulMask )
{
    configASSERT( pxEvent != NULL );

    ( void ) Atomic_OR_u32( &pxEvent->ulBits, ulMask );
    prvTimelineMemoryBarrier();
}

BaseType_t xTimelineEventBitsPollAndClear( TimelineEventBits_t * pxEvent,
                                           uint32_t ulMask,
                                           uint32_t * pulBitsOut )
{
    uint32_t ulOldBits;
    uint32_t ulMatchedBits;

    configASSERT( pxEvent != NULL );

    ulOldBits = Atomic_AND_u32( &pxEvent->ulBits, ~ulMask );
    ulMatchedBits = ulOldBits & ulMask;

    if( pulBitsOut != NULL )
    {
        *pulBitsOut = ulMatchedBits;
    }

    prvTimelineMemoryBarrier();

    return ( ulMatchedBits != 0U ) ? pdTRUE : pdFALSE;
}
