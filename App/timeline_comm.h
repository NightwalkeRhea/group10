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

#ifndef TIMELINE_COMM_H
#define TIMELINE_COMM_H

#include "FreeRTOS.h"

#include <stddef.h>
#include <stdint.h>

/* *INDENT-OFF* */
#ifdef __cplusplus
    extern "C" {
#endif
/* *INDENT-ON* */

/* Lock-free mailbox for a single writer and one or more polling readers. */
typedef struct TimelineMailbox
{
    volatile uint32_t ulSeq;   /* Even: stable snapshot, odd: writer active. */
    size_t xItemSize;           /* Payload size in bytes. */
    uint8_t * pucBuffer;        /* User supplied payload storage. */
} TimelineMailbox_t;

/* Initialize mailbox with caller-owned storage. */
void vTimelineMailboxInit( TimelineMailbox_t * pxMailbox,
                           void * pvStorage,
                           size_t xItemSize );

/* Write latest value (non-blocking). Single-writer contract is required. */
BaseType_t xTimelineMailboxWrite( TimelineMailbox_t * pxMailbox,
                                  const void * pvItem );

/* Try reading one stable snapshot. */
BaseType_t xTimelineMailboxRead( const TimelineMailbox_t * pxMailbox,
                                 void * pvOut );

/* Read only if a newer stable value is available. */
BaseType_t xTimelineMailboxReadIfUpdated( const TimelineMailbox_t * pxMailbox,
                                          void * pvOut,
                                          uint32_t * pulLastSeq );

/* Read current mailbox sequence number. */
uint32_t ulTimelineMailboxGetSeq( const TimelineMailbox_t * pxMailbox );

/* Polling event bits helper. */
typedef struct TimelineEventBits
{
    volatile uint32_t ulBits;
} TimelineEventBits_t;

void vTimelineEventBitsInit( TimelineEventBits_t * pxEvent );
void vTimelineEventBitsSet( TimelineEventBits_t * pxEvent,
                            uint32_t ulMask );
BaseType_t xTimelineEventBitsPollAndClear( TimelineEventBits_t * pxEvent,
                                           uint32_t ulMask,
                                           uint32_t * pulBitsOut );

/* *INDENT-OFF* */
#ifdef __cplusplus
    }
#endif
/* *INDENT-ON* */

#endif /* TIMELINE_COMM_H */
