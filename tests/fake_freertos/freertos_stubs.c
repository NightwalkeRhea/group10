#include "task.h"
#include <stddef.h>

static TickType_t g_tick = 0;
static TaskHandle_t g_current = (TaskHandle_t)0x1;

void tt_test_set_tick(TickType_t t) { g_tick = t; }

TickType_t xTaskGetTickCountFromISR(void) { return g_tick; }
TickType_t xTaskGetTickCount(void) { return g_tick; }
TaskHandle_t xTaskGetCurrentTaskHandle(void) { return g_current; }
BaseType_t xTaskResumeFromISR(TaskHandle_t handle)
{
    (void)handle;
    return pdFALSE;
}
void vTaskSuspend(TaskHandle_t handle) { (void)handle; }

TaskHandle_t xTaskCreateStatic(TaskFunction_t pxTaskCode,
                               const char *const pcName,
                               const uint32_t ulStackDepth,
                               void *const pvParameters,
                               UBaseType_t uxPriority,
                               StackType_t *const puxStackBuffer,
                               StaticTask_t *const pxTaskBuffer)
{
    (void)pxTaskCode;
    (void)pcName;
    (void)ulStackDepth;
    (void)pvParameters;
    (void)uxPriority;
    (void)puxStackBuffer;
    (void)pxTaskBuffer;
    static uintptr_t next = 0x100;
    TaskHandle_t h = (TaskHandle_t)next;
    next += 0x10;
    return h;
}
