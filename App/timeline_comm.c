#include "timeline_comm.h"
#include "FreeRTOS.h" // are we even sure we have to include this?   

#include "task.h"
#include "cmsis_gcc.h"
// local helpers
#ifndef TL_COMM_MAX_READ_ATTEMPTS
	#define TL_COMM_MAX_READ_ATTEMPTS (2U)
#endif

static void prvDMB( void )
{
    __DMB();
}

// Mailbox part

void vTimelineMailboxInit(TimelineMailbox_t *pxMailbox, void *pvStorage, size_t xItemSize){
	configASSERT(pxMailbox != NULL);
	configASSERT(pvStorage != NULL);
	configASSERT(xItemSize > 0U);
	
	// Initialize the struct with the given info.
	pxMailbox->ulSeq = 0U;
	pxMailbox->xItemSize = xItemSize;
	pxMailbox->pucBuffer = (uint8_t *)pvStorage;
	// clear payload: 
	
	 (void) memset(pxMailbox->pucBuffer, 0, xItemSize);
	  prvDMB();
}

/*---------------------------------------------------------------*/

BaseType_t xTimelineMailboxWrite(TimelineMailbox_t * pxMailbox, const void *pvItem){
	configASSERT(pxMailbox != NULL);
	configASSERT(pvItem != NULL);
	configASSERT(pxMailbox->pucBuffer != NULL);
	configASSERT(pxMailbox->xItemSize > 0U);


	// Begin writing by making the ulSeq odd;
	pxMailbox->ulSeq++;
	prvDMB();

	(void) memcpy(pxMailbox->pucBuffer, pvItem, pxMailbox->xItemSize);
	prvDMB();
	
	pxMailbox->ulSeq++;

	return pdTRUE;
}


/* Internal: attempt a single consistent snapshot copy (no loops). */
static BaseType_t prvMailboxTryReadOnce( const TimelineMailbox_t * pxMailbox,
                                        void * pvOut )
{
    uint32_t ulS1, ulS2;

    ulS1 = pxMailbox->ulSeq;

    /* Writer in progress (odd) -> treat as "no stable data now". */
    if( ( ulS1 & 1U ) != 0U )
    {
        return pdFALSE;
    }

    prvDMB();
    ( void ) memcpy( pvOut, pxMailbox->pucBuffer, pxMailbox->xItemSize );
    prvDMB();

    ulS2 = pxMailbox->ulSeq;

    /* Snapshot valid only if unchanged. */
    if( ulS1 == ulS2 )
    {
        return pdTRUE;
    }

    return pdFALSE;
}
/*-----------------------------------------------------------*/

BaseType_t xTimelineMailboxRead( const TimelineMailbox_t * pxMailbox,
                                void * pvOut )
{
    UBaseType_t uxAttempt;

    configASSERT( pxMailbox != NULL );
    configASSERT( pvOut != NULL );
    configASSERT( pxMailbox->pucBuffer != NULL );
    configASSERT( pxMailbox->xItemSize > 0U );

    /* Bounded retries: deterministic worst-case runtime. */
    for( uxAttempt = 0U; uxAttempt < ( UBaseType_t ) TL_COMM_MAX_READ_ATTEMPTS; uxAttempt++ )
    {
        if( prvMailboxTryReadOnce( pxMailbox, pvOut ) == pdTRUE )
        {
            return pdTRUE;
        }
    }

    return pdFALSE;
}
/*-----------------------------------------------------------*/

BaseType_t xTimelineMailboxReadIfUpdated( const TimelineMailbox_t * pxMailbox,
                                         void * pvOut,
                                         uint32_t * pulLastSeq )
{
    uint32_t ulCurSeq;

    configASSERT( pxMailbox != NULL );
    configASSERT( pvOut != NULL );
    configASSERT( pulLastSeq != NULL );

    ulCurSeq = pxMailbox->ulSeq;

    /* Only try if stable and newer than what the caller has consumed. */
    if( ( ( ulCurSeq & 1U ) == 0U ) && ( ulCurSeq != *pulLastSeq ) )
    {
        if( xTimelineMailboxRead( pxMailbox, pvOut ) == pdTRUE )
        {   
            
            /* After a successful read, record the current stable seq. */
            ulCurSeq = pxMailbox->ulSeq;
            if((ulCurSeq & 1U)== 0U){
                *pulLastSeq = ulCurSeq;
                return pdTRUE;
            }
        }
    }

    return pdFALSE;
}

uint32_t ulTimelineMailboxGetSeq(const TimelineMailbox_t *pxMailbox){
    configASSERT(pxMailbox != NULL);
    return pxMailbox->ulSeq;

}
/*-----------------------------------------------------------*/
/* Event bits                                                 */
/*-----------------------------------------------------------*/

void vTimelineEventBitsInit( TimelineEventBits_t * pxEvent )
{
    configASSERT( pxEvent != NULL );
    pxEvent->ulBits = 0U;
    prvDMB();
}
/*-----------------------------------------------------------*/

void vTimelineEventBitsSet( TimelineEventBits_t * pxEvent,
                            uint32_t ulMask )
{
    configASSERT( pxEvent != NULL );

    /* Atomic OR: safe for concurrent setters (task/ISR) under GCC. */
    ( void ) __atomic_fetch_or( &pxEvent->ulBits, ulMask, __ATOMIC_SEQ_CST );
    prvDMB();
}
/*-----------------------------------------------------------*/

BaseType_t xTimelineEventBitsPollAndClear( TimelineEventBits_t * pxEvent,
                                          uint32_t ulMask,
                                          uint32_t * pulBitsOut )
{
    uint32_t ulOld, ulHit;

    configASSERT( pxEvent != NULL );

    /* Atomically clear masked bits and retrieve previous value. */
    ulOld = __atomic_fetch_and( &pxEvent->ulBits, ~ulMask, __ATOMIC_SEQ_CST );

    ulHit = ulOld & ulMask;

    if( pulBitsOut != NULL )
    {
        *pulBitsOut = ulHit;
    }

    prvDMB();

    return ( ulHit != 0U ) ? pdTRUE : pdFALSE;
}










































