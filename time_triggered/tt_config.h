#ifndef TT_CONFIG_H
#define TT_CONFIG_H

/* =========================
 *  Time-triggered scheduler
 *  Compile-time parameters
 * ========================= */

/* Major frame duration in microseconds (e.g., 100ms) */
#define TT_MAJOR_US              (100000u)

/* Number of subframes inside the major frame */
#define TT_SUBFRAME_COUNT        (10u)

/* Derived (must divide evenly) */
#define TT_SUBFRAME_US           (TT_MAJOR_US / TT_SUBFRAME_COUNT)

/* Static limits (deterministic memory) /number of max tasks assigned */
#define TT_MAX_TASKS             (32u)
#define TT_MAX_HRT_PER_SUBFRAME  (8u)
#define TT_MAX_SRT               (16u)

/* Cleanup task settings (deletes killed/done tasks outside ISR) */
#define TT_CLEANUP_TASK_STACK_WORDS (256u)
#define TT_CLEANUP_TASK_PRIORITY    (configMAX_PRIORITIES - 1)

#endif /* TT_CONFIG_H */
