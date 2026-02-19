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

/* QEMU-oriented calibration: ~3 busy-loop iterations per simulated us. */
#define TT_SIM_WCET_LOOPS_PER_US (3u)
#define TT_SIM_LOOPS_FROM_US(ulWcetUs) ((uint32_t)(ulWcetUs) * TT_SIM_WCET_LOOPS_PER_US)

/* Generated-profile WCET values (microseconds). */
#define TT_WCET_US_T1_INPUT_SCAN (2500u)
#define TT_WCET_US_T2_DEBOUNCE (2500u)
#define TT_WCET_US_T3_LOCAL_PROCESS (2500u)
#define TT_WCET_US_T4_CAN_RX (2800u)
#define TT_WCET_US_T5_BODY_LOGIC (3800u)
#define TT_WCET_US_T6_OUTPUT (3200u)
#define TT_WCET_US_T7_DIAGNOSTICS (2500u)
#define TT_WCET_US_T8_LOGGING (2500u)

/* Check kill requests periodically to bound post-preemption run time. */
static uint8_t prvBusyWaitOrKill(uint16_t id, uint32_t loops)
{
    for (volatile uint32_t i = 0u; i < loops; i++)
    {
        __asm volatile("nop");

        if ((i & TT_KILL_POLL_MASK) == 0u)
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

    if (prvBusyWaitOrKill(id, TT_SIM_LOOPS_FROM_US(TT_WCET_US_T1_INPUT_SCAN)) != 0u)
    {
        vTTMarkDone(id);
        return;
    }

    vTTMarkDone(id);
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

    if (prvBusyWaitOrKill(id, TT_SIM_LOOPS_FROM_US(TT_WCET_US_T2_DEBOUNCE)) != 0u)
    {
        vTTMarkDone(id);
        return;
    }

    vTTMarkDone(id);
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

    if (prvBusyWaitOrKill(id, TT_SIM_LOOPS_FROM_US(TT_WCET_US_T3_LOCAL_PROCESS)) != 0u)
    {
        vTTMarkDone(id);
        return;
    }

    vTTMarkDone(id);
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

    if (prvBusyWaitOrKill(id, TT_SIM_LOOPS_FROM_US(TT_WCET_US_T4_CAN_RX)) != 0u)
    {
        vTTMarkDone(id);
        return;
    }

    vTTMarkDone(id);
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

    if (prvBusyWaitOrKill(id, TT_SIM_LOOPS_FROM_US(TT_WCET_US_T5_BODY_LOGIC)) != 0u)
    {
        vTTMarkDone(id);
        return;
    }

    vTTMarkDone(id);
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

    if (prvBusyWaitOrKill(id, TT_SIM_LOOPS_FROM_US(TT_WCET_US_T6_OUTPUT)) != 0u)
    {
        vTTMarkDone(id);
        return;
    }

    vTTMarkDone(id);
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

    if (prvBusyWaitOrKill(id, TT_SIM_LOOPS_FROM_US(TT_WCET_US_T7_DIAGNOSTICS)) != 0u)
    {
        vTTMarkDone(id);
        return;
    }

    vTTMarkDone(id);
    return;
}

/* T8 — Event Logging */
void vTask8_Logging(void *arg)
{
    (void)arg;
    uint16_t id = usTTGetMyId();

    if (prvBusyWaitOrKill(id, TT_SIM_LOOPS_FROM_US(TT_WCET_US_T8_LOGGING)) != 0u)
    {
        vTTMarkDone(id);
        return;
    }

    vTTMarkDone(id);
    return;
}
