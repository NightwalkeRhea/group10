#ifndef TT_CONFIG_H
#define TT_CONFIG_H

/* =========================
 *  Time-triggered scheduler
 *  Compile-time parameters
 * ========================= */

/* Major frame duration in microseconds (50ms) */
#define TT_MAJOR_US              (50000u)

/* Number of subframes inside the major frame */
#define TT_SUBFRAME_COUNT        (5u)

/* Derived (must divide evenly) */
#define TT_SUBFRAME_US           (TT_MAJOR_US / TT_SUBFRAME_COUNT)

/* Static limits (deterministic memory) /number of max tasks assigned */
#define TT_MAX_TASKS             (32u)
#define TT_MAX_HRT_PER_SUBFRAME  (8u)
#define TT_MAX_SRT               (16u)

/* Trace buffer length (events) */
#define TT_TRACE_LEN             (256u)

/* TEMPORARY VALUE FOR STACK SIZE OF EACH TASK, TO BE CHANGED!*/ ///////////////////
#define TT_HRT_STACK_WORDS 256
#define TT_HRT_PRIORITY (configMAX_PRIORITIES)
/* SRT tasks must always be preemptible by HRT */
#define TT_SRT_PRIORITY (configMAX_PRIORITIES - 2)

/* Cleanup task settings (deletes killed/done tasks outside ISR) 
because it is forbidden to call vTaskDelete in ISR context*/
#define TT_CLEANUP_TASK_STACK_WORDS (256u)
#define TT_CLEANUP_TASK_PRIORITY    (configMAX_PRIORITIES - 1)
#endif /* TT_CONFIG_H */
