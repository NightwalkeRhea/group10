#include "tt_scheduler.h"

/* =========================
 *  FreeRTOS hook functions
 * ========================= */

/* <<< MOVED HERE: error hook stays here */
__attribute__((weak)) void vTT_ErrorHook(TT_ErrorCode code, uint16_t task_id, TickType_t tick)
{
    (void)code;
    (void)task_id;
    (void)tick;
}

/* <<< CHANGED: tick hook moved OUT of scheduler */
void vApplicationTickHook(void) { vTT_TickHook(); }
