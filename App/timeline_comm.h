#ifndef TIMELINE_COMM_H
#define TIMELINE_COMM_H


// FreeRTOS includes
#include "FreeRTOS.h"

/* Standard include */
#include <stdint.h>
#include <string.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// remember to include CMSIS libraries. 
// to store the system state, we need a struct I guess, and a wrapper, a global shared memory st the producer can write and update the flag, and the consumer can check the flag and proceed accordingly.
// Idea: lock-free mailbox with sequence counter (single producer -> single consumer)

typedef struct TimelineMailbox {
	volatile uint32_t ulSeq;	/*Even: it's stable, odd: writing is being done */
	size_t xItemSize; 	/* Size of payload in bytes */
	uint8_t *pucBuffer; 	/* Pointer to user-provided storage*/
} TimelineMailbox_t;

/**
 * \brief Initialise a mailbo with external storage. 
 * \param pxMailbox Mailbox object, mustn't be null.
 * \param pvStorage Pointer to the storage buffer, mustn't be null.
 * \param xItemSize Payload size (bytes), must be positive. 
 *  */
void vTimelineMailboxInit(TimelineMailbox_t *pxMailbox, void *pvStorage, size_t xItemSize);

// Write the latest value to the mailbox. (non-blocking), Single-writer is required. pdTRUE on success;
BaseType_t xTimelineMailboxWrite(TimelineMailbox_t *pxMailbox, const void *pvItem);

// tries to read (polling), returns pdTRUE if a stable data was copied into pvOut, pdFALSE otherwise;
BaseType_t xTimelineMailboxRead(const TimelineMailbox_t *pxMailbox, void *pvOut);

// reads in case a newer stable version is in the mailbox
BaseType_t xTimelineMailboxReadIfUpdated( const TimelineMailbox_t * pxMailbox,
                                         void * pvOut,
                                         uint32_t * pulLastSeq );

// helper API st the receiver can read seq atomically and compute missed updates 
uint32_t ulTimelineMailboxGetSeq(const TimelineMailbox_t *pxMailbox);
/*-------------------------------------------------------------------*/
/* Polling event bits */
typedef struct {
	volatile uint32_t ulBits;
} TimelineEventBits_t;

// initialize even bits to 0
void vTimelineEventBitsInit(TimelineEventBits_t *pxEvent);


// set the bits, safe for multiple writers if compiler supports __atomic builtins
void vTimelineEventBitsSet(TimelineEventBits_t *pxEvent, uint32_t ulMask);


// poll and clear; automatically returns and clears bits in ulMask, returns pdTRUE if any requested bits were set, else pdFALSE.
BaseType_t xTimelineEventBitsPollAndClear(TimelineEventBits_t * pxEvent, uint32_t ulMask, uint32_t *pulBitsOut);

#ifdef __cplusplus
}
#endif

#endif /*TIMELINE_COMM_H*/
