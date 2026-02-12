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
