/*
 * Minimal timer IRQ stubs for the blinky-only App build.
 * The startup vector expects TIMER0/1 handlers even when IntQueue demo
 * sources are not linked.
 */

#include "SMM_MPS2.h"

void TIMER0_Handler( void )
{
    CMSDK_TIMER0->INTCLEAR = ( 1ul << 0 );
}

void TIMER1_Handler( void )
{
    CMSDK_TIMER1->INTCLEAR = ( 1ul << 0 );
}
