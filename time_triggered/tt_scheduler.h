#ifndef TT_SCHEDULER_H
#define TT_SCHEDULER_H

#include "FreeRTOS.h"
#include "task.h"
#include "tt_trace.h"
#include <stdint.h>

/* =========================
 *  Public types
 * ========================= */

/* <<< UNCHANGED: task classification */
typedef enum
{
    TT_HRT = 0,
    TT_SRT = 1
} TT_TaskType;

/* <<< CHANGED: explicit NONE + semantic order */
typedef enum
{
    TT_ERR_NONE = 0,
    TT_ERR_CONFIG,
    TT_ERR_INVALID_HANDLE
} TT_ErrorCode;

/* =========================
 *  Task configuration
 * ========================= */

/* <<< COMMENT IMPROVED: declarative schedule entry */
typedef struct
{
    const char *task_name;
    TaskFunction_t entry;
    void *arg;

    TT_TaskType type;

    /* For HRT tasks only */
    uint16_t subframe_id; /* 0 .. TT_SUBFRAME_COUNT-1 */
    uint32_t start_us;    /* relative to major frame start */
    uint32_t end_us;      /* deadline relative to major frame start */
    /*TODO: pointer to mailbox and 
    TaskHandle_t *pxTaskHandle;*/
    /* For SRT tasks:
       subframe_id/start_us/end_us are ignored */
} TT_TaskCfg;

/* =========================
 *  Scheduler API (called by tasks)
 * ========================= */

/* <<< UNCHANGED but semantically important */
uint16_t vTT_GetMyId(void);

/* Check if cooperative termination was requested */
uint8_t vTT_KillRequested(uint16_t id);

/* Mark current job completed (CPU released) */
void vTT_MarkDone(uint16_t id);

/* <<< CHANGED: explicitly declared */
void vTT_MarkDoneAndPark(uint16_t id);

/* =========================
 *  Scheduler lifecycle API
 * ========================= */

/* Configure timeline and build internal tables (call once at init). */
void vTT_ConfigureScheduler(const TT_TaskCfg *cfg, uint16_t task_count);

/* Create tasks and initialize timeline state */
void vTT_Start(void);

/* =========================
 *  FreeRTOS integration
 * ========================= */

/* Called from vApplicationTickHook() (ISR context). */
void vTT_TickHook(void);

/* Error hook (weak, optional user override) */
void vTT_ErrorHook(TT_ErrorCode code, uint16_t task_id, TickType_t tick);

/* Optional trace export hook (weak). Override to print/serialize trace events. */
void vTT_TraceEmit(const TT_TraceEvent *event);

#endif /* TT_SCHEDULER_H */
