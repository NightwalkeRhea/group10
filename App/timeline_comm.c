#include "timeline_comm.h"

// Mailbox part

void vTimelineMailboxInit(TimelineMailbox_t *pxMailbox, void *pvStorage, size_t xItemSize){
	configASSERT(pxMailbox != NULL);
	configASSERT(pvStorage != NULL);
	configASSERT(xItemSize > 0U);
	
	// Initialize the struct with the given info.
	pxMailbox->ulSeq = 0U;
	pxMailbox->xItemSize = xItemSize;
	pxMailbox->oucBuffer = (uint8_t *)pvStorage;

	// (void) memset(pxMailbox->pucBuffer, 0, xItemSize);
	// TL_DMB();
}

/*---------------------------------------------------------------*/

BaseType_t xTimelineMailboxWrite(TimelineMailbox_t * pxMailbox, const void *pvItem){
	configASSERT(pxMailbox != NULL);
	configASSERT(pvItem != NULL);
	configASSERT(pxMailbox->pucBuffer != NULL);
	configASSERT(pxMailbox->xItemSize > 0U);


	// Begin writing by making the ulSeq odd;
	pxMailbox->ulSeq++;
	TL_DMB();

	(void) memcpy(pxMailbox->pucBuffer, pvItem, pxMailbox->xItemSize);
	TL_DMB();

	return pdTRUE;
}


BaseType_t xTimelineMailboxRead(const TimelineMailbox_t *pxMailbox, void *pvOut){
	UBaseType_t uxAttempt;

	configASSERT(pxMailbox != NULL);
	configASSERT(pvOut != NULL);
	configASSERT(pxMailbox->pucBuffer != NULL);
	configASSERT(pxMailbox->xItemSize > 0U);

}










































