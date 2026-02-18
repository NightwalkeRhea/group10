/*
 * Precise Timeline Scheduler for FreeRTOS
 * Operating Systems for Embedded Systems
 * Politecnico di Torino
 *
 * Copyright (C) 2026 Group 10
 *
 * SPDX-License-Identifier: MIT
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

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

static int prvTestMailboxOverwriteBehavior(void);
static int prvTestMailboxMultipleReaders( void );
static int prvTestMailboxStressLoop( void );
static void prvChecksumWriterTask(void *pv);
static void prvChecksumReaderTask(void *pv);
static int prvTestMailboxChecksumTornRead( void );

/* Initializes a TimelineMailbox_t with Pair_t storage, writes a Pair, asserts that a subsequent read returns true and matches the written data, verifies read succeeds once then fails, then performs a final write and bounded polling (up to 10 tries with delay 1) to assert liveness and matching output. 
Returns 0 on success. */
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

    /* Liveness: after a final write, bounded polling should observe it. */
    {
        const uint32_t ulFinal = 12345U;
        Pair_t xFinal;
        BaseType_t xOk = pdFALSE;

        xFinal.a = ulFinal;
        xFinal.b = ulFinal ^ 0xDEADBEEFU;
        ( void ) xTimelineMailboxWrite( &xMbx, &xFinal );

        for( int i = 0; i < 10; i++ )
        {
            if( xTimelineMailboxRead( &xMbx, &xOut ) == pdTRUE )
            {
                xOk = pdTRUE;
                break;
            }
            vTaskDelay( 1U );
        }

        configASSERT( xOk == pdTRUE );
        configASSERT( xOut.a == xFinal.a );
        configASSERT( xOut.b == xFinal.b );
    }

    return 0;
}
/* Asserts xTimelineMailboxRead returns pdFALSE when ulSeq is set to 1 
 * (simulating a writer in progress/unstable) and pdTRUE when ulSeq is set
 * to 2 (simulating stable data); it returns 0. */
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

/* Payload designed to catch torn reads: multiple words and checksum */
typedef struct {
    uint32_t id;        /* linearly increasing writer id */
    uint32_t words[16]; /* larger payload that increases chance of torn copies if logic is wrong */
    uint32_t checksum;  /* XOR checksum id+words[]; */
} ChecksumPayload_t;

static uint32_t prcXorChecksum(const ChecksumPayload_t *p){
    uint32_t x= 0U;
    x ^=p->id;
    for(size_t i=0; i<(sizeof(p->words)/sizeof(p->words[0])); i++){
        x ^=p->words[i];
    }
    return x;
}

/* Shared objects for concurrency tests; */
typedef struct {
    TimelineMailbox_t mbx;
    ChecksumPayload_t storage;

    volatile uint32_t writerDone;
    volatile uint32_t writerFinalId;
    volatile uint32_t checksumErrors;
    volatile uint32_t nonMonotonicErrors;
} ChecksumTestCtx_t;

static void prvFillPayload(ChecksumPayload_t *p, uint32_t id){
    p->id = id;
    for(size_t i=0; i< (sizeof(p->words) / sizeof(p->words[0]));i++){
        // deterministic pattern
        p->words[i] = (id * 2654435761UL) ^ ((uint32_t) i * 0x9E3779B9UL);
    }
    p->checksum = prcXorChecksum(p);
}


// writer task: hammers mailbox with updates;
static void prvChecksumWriterTask(void *pv){
    ChecksumTestCtx_t *ctx = (ChecksumTestCtx_t *)pv;
    const uint32_t N = 4000U;
    for(uint32_t id=1U; id<=N; id++){
        ChecksumPayload_t p;
        prvFillPayload(&p,id);
        (void) xTimelineMailboxWrite(&ctx->mbx, &p);

        // yield so reader interleaves heavily
        taskYIELD();
    }
    ctx->writerFinalId = N;
    ctx->writerDone = 1U;

    // notify the test runner task stored in task notification value;
    xTaskNotifyGive((TaskHandle_t) xTaskGetCurrentTaskHandle()); // harmless if nobody waits.
    vTaskDelete(NULL);
}


static void prvChecksumReaderTask(void *pv){
    ChecksumTestCtx_t *ctx = (ChecksumTestCtx_t *) pv;
    uint32_t lastSeenId = 0U;
    for(;;){
        ChecksumPayload_t out;
        if(xTimelineMailboxRead(&ctx->mbx, &out) == pdTRUE){
            const uint32_t expect = prcXorChecksum(&out);
            if(expect != out.checksum){
                ctx->checksumErrors++;
                break;
            }
            if(out.id < lastSeenId){
                ctx->nonMonotonicErrors++;
                break;
            }
            lastSeenId = out.id;
        }
        /* Stop once writer is done and we have observed the final id; */
        if((ctx->writerDone != 0U) && (lastSeenId <= ctx->writerFinalId)){
            break;
        }
        taskYIELD();
    }
    vTaskDelete(NULL);
}

static int prvTestMailboxChecksumTornRead( void )
{
    ChecksumTestCtx_t ctx;
    memset( &ctx, 0, sizeof( ctx ) );

    vTimelineMailboxInit( &ctx.mbx, &ctx.storage, sizeof( ChecksumPayload_t ) );

    /* seed with something valid */
    {
        ChecksumPayload_t p;
        prvFillPayload( &p, 1U );
        ( void ) xTimelineMailboxWrite( &ctx.mbx, &p );
    }

    TaskHandle_t w = NULL, r = NULL;

    /* IMPORTANT: reader first so it starts interleaving immediately */
    configASSERT( xTaskCreate( prvChecksumReaderTask, "TLRdCk", configMINIMAL_STACK_SIZE + 256U,
                              &ctx, tskIDLE_PRIORITY + 2, &r ) == pdPASS );
    configASSERT( xTaskCreate( prvChecksumWriterTask, "TLWrCk", configMINIMAL_STACK_SIZE + 256U,
                              &ctx, tskIDLE_PRIORITY + 3, &w ) == pdPASS );

    /* Wait bounded time for writer to finish (avoid hangs) */
    const TickType_t start = xTaskGetTickCount();
    const TickType_t timeout = pdMS_TO_TICKS( 5000U );

    while( ctx.writerDone == 0U )
    {
        if( ( xTaskGetTickCount() - start ) > timeout )
        {
            configASSERT( 0 && "ChecksumTornRead: TIMEOUT" );
            return 1;
        }
        vTaskDelay( pdMS_TO_TICKS( 10U ) );
    }

    /* Wait for reader to catch final */
    const TickType_t start2 = xTaskGetTickCount();
    while( ctx.checksumErrors == 0U && ctx.nonMonotonicErrors == 0U )
    {
        /* If writer done, reader should converge to final pretty quickly */
        if( ( xTaskGetTickCount() - start2 ) > timeout )
        {
            configASSERT( 0 && "ChecksumTornRead: reader did not converge" );
            return 1;
        }

        /* If reader already deleted itself, the values remain 0 and loop ends via break condition */
        /* We cannot join tasks directly here; we just rely on convergence + no errors */
        if( ctx.writerFinalId != 0U )
        {
            /* allow reader to run */
            vTaskDelay( pdMS_TO_TICKS( 10U ) );
        }
        else
        {
            vTaskDelay( pdMS_TO_TICKS( 10U ) );
        }

        /* stop once writer is done and no errors and enough time has passed */
        if( ctx.writerDone != 0U )
        {
            break;
        }
    }

    configASSERT( ctx.checksumErrors == 0U );
    configASSERT( ctx.nonMonotonicErrors == 0U );

    return 0;
}

/* (B) Two readers at different polling rates + missed update counters */
typedef struct
{
    TimelineMailbox_t mbx;
    Pair_t storage;

    volatile uint32_t writerDone;
    volatile uint32_t stableSeqAtEnd;

    volatile uint32_t missedFast;
    volatile uint32_t missedSlow;
} MultiReaderCtx_t;

static void prvMultiReaderWriterTask( void * pv )
{
    MultiReaderCtx_t * ctx = ( MultiReaderCtx_t * ) pv;
    const uint32_t N = 600U;

    for( uint32_t i = 1U; i <= N; i++ )
    {
        Pair_t p;
        p.a = i;
        p.b = ( i ^ 0xA5A5A5A5UL );

        ( void ) xTimelineMailboxWrite( &ctx->mbx, &p );

        /* Fast-ish writer: every tick */
        vTaskDelay( 1U );
    }

    ctx->stableSeqAtEnd = ctx->mbx.ulSeq;
    ctx->writerDone = 1U;
    vTaskDelete( NULL );
}

typedef struct
{
    MultiReaderCtx_t * ctx;
    TickType_t delayTicks;
    volatile uint32_t * pMissed;
} ReaderArgs_t;

static void prvMultiReaderTask( void * pv )
{
    ReaderArgs_t * a = ( ReaderArgs_t * ) pv;
    MultiReaderCtx_t * ctx = a->ctx;

    uint32_t lastSeq = 0U;
    uint32_t prevSeq = 0U;

    Pair_t out;

    for( ;; )
    {
        if( xTimelineMailboxReadIfUpdated( &ctx->mbx, &out, &lastSeq ) == pdTRUE )
        {
            const uint32_t delta = lastSeq - prevSeq;
            if( delta > 2U )
            {
                /* each write => +2 stable seq */
                *( a->pMissed ) += ( delta / 2U ) - 1U;
            }
            prevSeq = lastSeq;
        }

        if( ctx->writerDone != 0U )
        {
            /* allow one more pass after writer stops */
            if( lastSeq >= ctx->stableSeqAtEnd )
            {
                break;
            }
        }

        vTaskDelay( a->delayTicks );
    }

    vTaskDelete( NULL );
}

static int prvTestMailboxTwoReadersDifferentRates( void )
{
    MultiReaderCtx_t ctx;
    memset( &ctx, 0, sizeof( ctx ) );

    vTimelineMailboxInit( &ctx.mbx, &ctx.storage, sizeof( Pair_t ) );

    TaskHandle_t w = NULL, rf = NULL, rs = NULL;

    static ReaderArgs_t fastArgs;
    static ReaderArgs_t slowArgs;

    fastArgs.ctx = &ctx;
    fastArgs.delayTicks = 1U; /* polls often */
    fastArgs.pMissed = ( uint32_t * ) &ctx.missedFast;

    slowArgs.ctx = &ctx;
    slowArgs.delayTicks = 20U; /* polls rarely => should miss updates */
    slowArgs.pMissed = ( uint32_t * ) &ctx.missedSlow;

    configASSERT( xTaskCreate( prvMultiReaderWriterTask, "TLWrMR", configMINIMAL_STACK_SIZE + 128U,
                              &ctx, tskIDLE_PRIORITY + 3, &w ) == pdPASS );
    configASSERT( xTaskCreate( prvMultiReaderTask, "TLRdF", configMINIMAL_STACK_SIZE + 128U,
                              &fastArgs, tskIDLE_PRIORITY + 2, &rf ) == pdPASS );
    configASSERT( xTaskCreate( prvMultiReaderTask, "TLRdS", configMINIMAL_STACK_SIZE + 128U,
                              &slowArgs, tskIDLE_PRIORITY + 2, &rs ) == pdPASS );

    /* Wait bounded time for writer to finish */
    const TickType_t start = xTaskGetTickCount();
    const TickType_t timeout = pdMS_TO_TICKS( 15000U );

    while( ctx.writerDone == 0U )
    {
        if( ( xTaskGetTickCount() - start ) > timeout )
        {
            configASSERT( 0 && "TwoReadersDifferentRates: TIMEOUT" );
            return 1;
        }
        vTaskDelay( pdMS_TO_TICKS( 50U ) );
    }

    /* Give readers time to converge */
    vTaskDelay( pdMS_TO_TICKS( 500U ) );

    /* Assertions that are robust (no exact counts, just ordering) */
    configASSERT( ctx.missedSlow >= ctx.missedFast );
    configASSERT( ctx.missedSlow > 0U );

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

    rc = prvTestMailboxOverwriteBehavior();
    if( rc != 0 ) { printf("MailboxOverwrite: FAIL\n"); return rc; }
    printf("MailboxOverwrite: PASS\n");

    rc = prvTestMailboxMultipleReaders();
    if( rc != 0 ) { printf("MailboxMultipleReaders: FAIL\n"); return rc; }
    printf("MailboxMultipleReaders: PASS\n");

    rc = prvTestMailboxStressLoop();
    if( rc != 0 ) { printf("MailboxStressLoop: FAIL\n"); return rc; }
    printf("MailboxStressLoop: PASS\n");

    rc = prvTestMailboxChecksumTornRead();
    if( rc != 0 ) { printf("MailboxChecksumTornRead: FAIL\n"); return rc; }
    printf("MailboxChecksumTornRead: PASS\n");

    rc = prvTestMailboxTwoReadersDifferentRates();
    if( rc != 0 ) { printf("MailboxTwoReadersRates: FAIL\n"); return rc; }
    printf("MailboxTwoReadersRates: PASS\n");

    printf("ALL TESTS: PASS\n");
    return 0;
}

static int prvTestMailboxOverwriteBehavior(void){
    TimelineMailbox_t xMbx;
    uint32_t ulStorage = 0;
    uint32_t ulOut = 0;

    vTimelineMailboxInit(&xMbx, &ulStorage, sizeof(uint32_t));
    
    /* Now we write two messages without reading, we expect that mailbox will keep only the latest message.*/
    {
    uint32_t xMsgA = 0xAAAA1111U;
    uint32_t xMsgB = 0xBBBB2222U;

    (void) xTimelineMailboxWrite(&xMbx, &xMsgA);
    (void) xTimelineMailboxWrite(&xMbx, &xMsgB);

    configASSERT(xTimelineMailboxRead(&xMbx, &ulOut) == pdTRUE);
    configASSERT(ulOut == xMsgB);
    }
    return 0;
}



static int prvTestMailboxMultipleReaders( void )
{
    TimelineMailbox_t xMbx;
    uint32_t ulStorage = 0;
    uint32_t ulOut1 = 0, ulOut2 = 0;
    uint32_t last1 = 0U, last2 = 0U;

    vTimelineMailboxInit( &xMbx, &ulStorage, sizeof( uint32_t ) );

    /* One update should be visible to both readers (independent last-seq). */
    {
        uint32_t V = 0x12345678U;

        (void) xTimelineMailboxWrite( &xMbx, &V );

        configASSERT( xTimelineMailboxReadIfUpdated( &xMbx, &ulOut1, &last1 ) == pdTRUE );
        configASSERT( ulOut1 == V );

        configASSERT( xTimelineMailboxReadIfUpdated( &xMbx, &ulOut2, &last2 ) == pdTRUE );
        configASSERT( ulOut2 == V );

        /* Now no new updates: both must return pdFALSE. */
        configASSERT( xTimelineMailboxReadIfUpdated( &xMbx, &ulOut1, &last1 ) == pdFALSE );
        configASSERT( xTimelineMailboxReadIfUpdated( &xMbx, &ulOut2, &last2 ) == pdFALSE );
    }

    return 0;
}

static int prvTestMailboxStressLoop( void )
{
    TimelineMailbox_t xMbx;
    uint32_t ulStorage = 0;
    uint32_t ulOut = 0;
    uint32_t ulLast = 0U;

    vTimelineMailboxInit( &xMbx, &ulStorage, sizeof( uint32_t ) );

    /* Deterministic stress: write/read-if-updated in a tight loop. */
    for( uint32_t i = 1U; i <= 10000U; i++ )
    {
        (void) xTimelineMailboxWrite( &xMbx, &i );

        configASSERT( xTimelineMailboxReadIfUpdated( &xMbx, &ulOut, &ulLast ) == pdTRUE );
        configASSERT( ulOut == i );
    }

    return 0;
}
