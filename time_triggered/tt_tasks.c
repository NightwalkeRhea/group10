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

/* =========================
 * Shared memory (polled)
 * ========================= */

static uint8_t gpio_state[8];
static uint8_t raw_inputs[8];
static uint8_t filtered_inputs[8];
static uint8_t local_requests[8];

static uint8_t can_rx_buffer[8];
static uint8_t can_state[8];
static uint8_t can_tx_buffer[8];

static uint8_t output_commands[8];
static uint8_t diag_events[8];

/* =========================
 * WCET simulation helper
 * ========================= */

/* Check kill requests periodically to bound post-preemption run time. */
static uint8_t prvBusyWaitOrKill(uint16_t id, uint32_t loops)
{
    for (volatile uint32_t i = 0u; i < loops; i++)
    {
        __asm volatile("nop");

        if ((i & 0x1fu) == 0u)
        {
            if (ucTTKillRequested(id) != 0u)
            {
                return 1u;
            }
        }
    }

    return (ucTTKillRequested(id) != 0u) ? 1u : 0u;
}

/* =========================
 * Hard Real-Time tasks
 * ========================= */

/* T1 — Digital Input Scan */
void vTask1_InputScan(void *arg)
{
    (void)arg;
    uint16_t id = usTTGetMyId();

    /* Simulate GPIO polling */
    for (uint8_t i = 0; i < 8; i++)
    {
        raw_inputs[i] = gpio_state[i];
    }

    if (prvBusyWaitOrKill(id, 260000u) != 0u)
    {
        vTTMarkDoneAndPark(id);
        return;
    }

    vTTMarkDoneAndPark(id);
    return;
}

/* T2 — Debounce & Filtering */
void vTask2_Debounce(void *arg)
{
    (void)arg;
    uint16_t id = usTTGetMyId();

    for (uint8_t i = 0; i < 8; i++)
    {
        filtered_inputs[i] = (raw_inputs[i] != 0u);
    }

    if (prvBusyWaitOrKill(id, 260000u) != 0u)
    {
        vTTMarkDoneAndPark(id);
        return;
    }

    vTTMarkDoneAndPark(id);
    return;
}

/* T3 — Local Input Processing */
void vTask3_LocalProcessing(void *arg)
{
    (void)arg;
    uint16_t id = usTTGetMyId();

    for (uint8_t i = 0; i < 8; i++)
    {
        local_requests[i] = filtered_inputs[i];
    }

    if (prvBusyWaitOrKill(id, 260000u) != 0u)
    {
        vTTMarkDoneAndPark(id);
        return;
    }

    vTTMarkDoneAndPark(id);
    return;
}

/* T4 — CAN RX Processing */
void vTask4_CANRX(void *arg)
{
    (void)arg;
    uint16_t id = usTTGetMyId();

    for (uint8_t i = 0; i < 8; i++)
    {
        can_state[i] = can_rx_buffer[i];
    }

    if (prvBusyWaitOrKill(id, 230000u) != 0u)
    {
        vTTMarkDoneAndPark(id);
        return;
    }

    vTTMarkDoneAndPark(id);
    return;
}

/* T5 — Body Logic */
void vTask5_BodyLogic(void *arg)
{
    (void)arg;
    uint16_t id = usTTGetMyId();

    for (uint8_t i = 0; i < 8; i++)
    {
        output_commands[i] = local_requests[i] | can_state[i];
    }

    if (prvBusyWaitOrKill(id, 320000u) != 0u)
    {
        vTTMarkDoneAndPark(id);
        return;
    }

    vTTMarkDoneAndPark(id);
    return;
}

/* T6 — Output & Actuation */
void vTask6_Output(void *arg)
{
    (void)arg;
    uint16_t id = usTTGetMyId();

    for (uint8_t i = 0; i < 8; i++)
    {
        can_tx_buffer[i] = output_commands[i];
    }

    if (prvBusyWaitOrKill(id, 230000u) != 0u)
    {
        vTTMarkDoneAndPark(id);
        return;
    }

    vTTMarkDoneAndPark(id);
    return;
}

/* =========================
 * Soft Real-Time tasks
 * ========================= */

/* T7 — Diagnostics */
void vTask7_Diagnostics(void *arg)
{
    (void)arg;
    uint16_t id = usTTGetMyId();

    diag_events[0]++;

    if (prvBusyWaitOrKill(id, 260000u) != 0u)
    {
        vTTMarkDoneAndPark(id);
        return;
    }

    vTTMarkDoneAndPark(id);
    return;
}

/* T8 — Event Logging */
void vTask8_Logging(void *arg)
{
    (void)arg;
    uint16_t id = usTTGetMyId();


    if (prvBusyWaitOrKill(id, 260000u) != 0u)
    {
        vTTMarkDoneAndPark(id);
        return;
    }

    vTTMarkDoneAndPark(id);
    return;
}
