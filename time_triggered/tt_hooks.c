#include "tt_scheduler.h"

__attribute__((weak)) void vTT_ErrorHook(TT_ErrorCode code, uint16_t task_id, TickType_t tick)
{
    (void)code;
    (void)task_id;
    (void)tick;
}
