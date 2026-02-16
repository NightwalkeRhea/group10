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

#ifndef TT_CONFIG_H
#define TT_CONFIG_H

#include "FreeRTOS.h"


/* =========================
 *  Time-triggered scheduler
 *  Compile-time parameters
 * ========================= */

/* Major frame duration in microseconds (50ms) */
#define TT_MAJOR_US (50000u)

/* Number of subframes inside the major frame */
#define TT_SUBFRAME_COUNT (5u)

/* Derived subframe duration (major frame must divide evenly). */
#define TT_SUBFRAME_US (TT_MAJOR_US / TT_SUBFRAME_COUNT)

/* Static limits (deterministic memory footprints). */
#define TT_MAX_TASKS (32u)
#define TT_MAX_HRT_PER_SUBFRAME (8u)
#define TT_MAX_SRT (16u)

/* Trace ring capacity in events. */
#define TT_TRACE_LEN (256u)

/* =========================
 *  Stack sizes (words)
 * ========================= */

#define TT_TASK_STACK_WORDS (1024u)
#define TT_CLEANUP_TASK_STACK_WORDS (1024u)
#define TT_TRACE_DRAIN_TASK_STACK_WORDS (1024u)

/* =========================
 *  Priorities
 * ========================= */

/* HRT runs above SRT, but below cleanup/dispatcher helpers. */
#define TT_HRT_PRIORITY (configMAX_PRIORITIES - 2u)

/* SRT tasks must always be preemptible by HRT */
#define TT_SRT_PRIORITY (configMAX_PRIORITIES - 3u)

/* Dispatcher/cleanup task runs just above HRT tasks. */
#define TT_CLEANUP_PRIORITY (configMAX_PRIORITIES - 1u)
/* Trace drain runs below SRT to avoid perturbing scheduling decisions. */
#define TT_TRACE_DRAIN_PRIORITY (configMAX_PRIORITIES - 4u)

/* Release jitter requirement: <= 1 tick. */
#define TT_MAX_RELEASE_JITTER_TICKS (1u)

/* CPU overhead requirement: <= 10% when HRT task count <= 8. */
#define TT_CPU_OVERHEAD_MAX_PCT (10u)
#define TT_CPU_OVERHEAD_TASK_LIMIT (8u)

/* Emit one metrics report every N major frames (1 => every frame). */
#define TT_METRICS_REPORT_EVERY_FRAMES (1u)

/* Avoid perturbing tiny scheduler self-tests; runtime schedule still reports. */
#define TT_METRICS_MIN_TASKS_TO_PRINT (3u)

#endif /* TT_CONFIG_H */
