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

#include "tt_error_handling.h"
#include <stddef.h>

static TT_ErrorRecord xLastError;
static uint8_t ucHasLastError = 0u;
static uint32_t ulErrorCounts[TT_ERR_COUNT];

static void prvRaise(TT_ErrorCode code, uint16_t task_id, TickType_t tick, uint16_t info)
{
    if ((uint32_t)code < (uint32_t)TT_ERR_COUNT)
    {
        ulErrorCounts[code]++;
    }

    xLastError.code = code;
    xLastError.task_id = task_id;
    xLastError.tick = tick;
    xLastError.info = info;
    ucHasLastError = 1u;
}

void vTTErrorClear(void)
{
    taskENTER_CRITICAL();
    xLastError.code = TT_ERR_NONE;
    xLastError.task_id = 0u;
    xLastError.tick = 0u;
    xLastError.info = 0u;
    ucHasLastError = 0u;

    for (uint32_t i = 0u; i < (uint32_t)TT_ERR_COUNT; i++)
    {
        ulErrorCounts[i] = 0u;
    }
    taskEXIT_CRITICAL();
}

uint8_t ucTTErrorGetLast(TT_ErrorRecord *out_record)
{
    if (out_record == NULL)
    {
        return 0u;
    }

    taskENTER_CRITICAL();
    if (ucHasLastError == 0u)
    {
        taskEXIT_CRITICAL();
        return 0u;
    }

    *out_record = xLastError;
    taskEXIT_CRITICAL();
    return 1u;
}

uint32_t ulTTErrorGetCount(TT_ErrorCode code)
{
    uint32_t count = 0u;

    if ((uint32_t)code >= (uint32_t)TT_ERR_COUNT)
    {
        return 0u;
    }

    taskENTER_CRITICAL();
    count = ulErrorCounts[code];
    taskEXIT_CRITICAL();

    return count;
}

void vTTRaiseError(TT_ErrorCode code, uint16_t task_id, TickType_t tick, uint16_t info)
{
    taskENTER_CRITICAL();
    prvRaise(code, task_id, tick, info);
    taskEXIT_CRITICAL();
}

void vTTRaiseErrorFromISR(TT_ErrorCode code, uint16_t task_id, TickType_t tick, uint16_t info)
{
    UBaseType_t saved = taskENTER_CRITICAL_FROM_ISR();
    prvRaise(code, task_id, tick, info);
    taskEXIT_CRITICAL_FROM_ISR(saved);
}
