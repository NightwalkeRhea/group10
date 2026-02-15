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

#ifndef TT_ERROR_HANDLING_H
#define TT_ERROR_HANDLING_H

#include "tt_scheduler.h"
#include <stdint.h>

typedef struct
{
    TT_ErrorCode code;
    uint16_t task_id;
    TickType_t tick;
    uint16_t info;
} TT_ErrorRecord;

void vTTErrorClear(void);
uint8_t ucTTErrorGetLast(TT_ErrorRecord *out_record);
uint32_t ulTTErrorGetCount(TT_ErrorCode code);

void vTTRaiseError(TT_ErrorCode code, uint16_t task_id, TickType_t tick, uint16_t info);
void vTTRaiseErrorFromISR(TT_ErrorCode code, uint16_t task_id, TickType_t tick, uint16_t info);

#endif /* TT_ERROR_HANDLING_H */
