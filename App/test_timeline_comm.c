#include <stdio.h>
#include <string.h>
#include <stdint.h>

#include "FreeRTOS.h"
#include "task.h"
#include "timers.h"
#include "queue.h"

#ifdef TL_COMM_TEST_STANDALONE
/* Minimal stubs to compile without FreeRTOS. */
typedef int32_t BaseType_t;
#define pdTRUE   ( ( BaseType_t ) 1 )
#define pdFALSE  ( ( BaseType_t ) 0 )
#define configASSERT( x ) do { if( !( x ) ) { printf("ASSERT FAIL: %s:%d\n", __FILE__, __LINE__ ); return 1; } } while(0)
#endif

#include "timeline_comm.h"

typedef struct
{
    uint32_t a;
    uint32_t b;
} Pair_t;

static int prvTestMailboxBasic( void )
{
    TimelineMailbox_t xMbx;
    Pair_t xStorage;
    Pair_t xIn, xOut;
    uint32_t ulLast = 0U;

    vTimelineMailboxInit( &xMbx, &xStorage, sizeof( Pair_t ) );

    xIn.a = 0x11223344U;
    xIn.b = 0xAABBCCDDU;

    ( void ) xTimelineMailboxWrite( &xMbx, &xIn );

    configASSERT( xTimelineMailboxRead( &xMbx, &xOut ) == pdTRUE );
    configASSERT( memcmp( &xIn, &xOut, sizeof( Pair_t ) ) == 0 );

    /* ReadIfUpdated should succeed once, then fail until next write. */
    configASSERT( xTimelineMailboxReadIfUpdated( &xMbx, &xOut, &ulLast ) == pdTRUE );
    configASSERT( xTimelineMailboxReadIfUpdated( &xMbx, &xOut, &ulLast ) == pdFALSE );

    return 0;
}

static int prvTestMailboxUnstableRead( void )
{
    TimelineMailbox_t xMbx;
    Pair_t xStorage;
    Pair_t xOut;

    vTimelineMailboxInit( &xMbx, &xStorage, sizeof( Pair_t ) );

    /* Simulate writer in progress (odd seq). */
    xMbx.ulSeq = 1U;

    configASSERT( xTimelineMailboxRead( &xMbx, &xOut ) == pdFALSE );

    /* Simulate stable data (even seq). */
    xMbx.ulSeq = 2U;
    configASSERT( xTimelineMailboxRead( &xMbx, &xOut ) == pdTRUE );

    return 0;
}

static int prvTestEventBits( void )
{
    TimelineEventBits_t xEv;
    uint32_t ulOut = 0U;

    vTimelineEventBitsInit( &xEv );

    vTimelineEventBitsSet( &xEv, 0x1U );
    vTimelineEventBitsSet( &xEv, 0x4U );

    configASSERT( xTimelineEventBitsPollAndClear( &xEv, 0x1U, &ulOut ) == pdTRUE );
    configASSERT( ulOut == 0x1U );

    /* 0x1 was cleared, 0x4 still present. */
    configASSERT( xTimelineEventBitsPollAndClear( &xEv, 0x1U, NULL ) == pdFALSE );
    configASSERT( xTimelineEventBitsPollAndClear( &xEv, 0x4U, &ulOut ) == pdTRUE );
    configASSERT( ulOut == 0x4U );

    return 0;
}

int iTimelineCommRunTests( void )
{
    int rc;

    rc = prvTestMailboxBasic();
    if( rc != 0 ) { printf("MailboxBasic: FAIL\n"); return rc; }
    printf("MailboxBasic: PASS\n");

    rc = prvTestMailboxUnstableRead();
    if( rc != 0 ) { printf("MailboxUnstableRead: FAIL\n"); return rc; }
    printf("MailboxUnstableRead: PASS\n");

    rc = prvTestEventBits();
    if( rc != 0 ) { printf("EventBits: FAIL\n"); return rc; }
    printf("EventBits: PASS\n");

    printf("ALL TESTS: PASS\n");
    return 0;
}