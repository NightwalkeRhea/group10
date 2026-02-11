#include "tt_scheduler.h"
#include "tt_error_handling.h"

/* =========================
 *  FreeRTOS hook functions
 * ========================= */

/* <<< MOVED HERE: error hook stays here */
__attribute__((weak)) void vTT_ErrorHook(TT_ErrorCode code, uint16_t task_id, TickType_t tick)
{
    TT_RaiseErrorFromISR(code, task_id, tick, 0u);
}

/* <<< CHANGED: tick hook moved OUT of scheduler */
void vApplicationTickHook(void) { vTT_TickHook(); }
