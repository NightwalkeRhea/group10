#ifndef TT_SCHEDULER_H
#define TT_SCHEDULER_H

#include "FreeRTOS.h"
#include "task.h"
#include <stdint.h>


/* =========================
 *  Public API + config types
 * ========================= */

typedef enum {
    TT_HRT = 0,
    TT_SRT = 1
} TT_TaskType;

typedef enum {
    TT_ERR_CONFIG = 0,
    TT_ERR_INVALID_HANDLE
} TT_ErrorCode;

uint16_t vTT_GetMyId(void);
uint8_t  vTT_KillRequested(uint16_t id);
void     vTT_MarkDone(uint16_t id);
void     vTT_ErrorHook(TT_ErrorCode code, uint16_t task_id, TickType_t tick);


/* “All scheduling parameters are defined here” */
typedef struct {
    const char *task_name;
    TaskFunction_t entry;
    void *arg;

    TT_TaskType type;

    /* For HRT tasks: */
    uint16_t subframe_id;   /* 0..TT_SUBFRAME_COUNT-1 */
    uint32_t start_us;      /* relative to major frame start */
    uint32_t end_us;        /* deadline relative to major frame start */

    /* For SRT tasks:
       subframe_id/start_us/end_us can be 0 (ignored). */
} TT_TaskCfg;

/* Configure timeline and build internal tables (call once at init). */
void vTT_ConfigureScheduler(const TT_TaskCfg *cfg, uint16_t task_count);

/* Start the TT environment (creates internal helper tasks, etc.). */
void vTT_Start(void);

/* Call this from vApplicationTickHook() (tick ISR context). */
void vTT_TickHook(void);

#endif /* TT_SCHEDULER_H */
