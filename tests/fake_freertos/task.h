#ifndef TASK_H
#define TASK_H

#include "FreeRTOS.h"
#include "projdefs.h"

typedef void (*TaskFunction_t)(void *);
typedef void * TaskHandle_t;
typedef uint32_t StackType_t;

typedef struct
{
    uint32_t dummy;
} StaticTask_t;

TickType_t xTaskGetTickCountFromISR(void);
TickType_t xTaskGetTickCount(void);
TaskHandle_t xTaskGetCurrentTaskHandle(void);
BaseType_t xTaskResumeFromISR(TaskHandle_t handle);
void vTaskSuspend(TaskHandle_t handle);
TaskHandle_t xTaskCreateStatic(TaskFunction_t pxTaskCode,
                               const char *const pcName,
                               const uint32_t ulStackDepth,
                               void *const pvParameters,
                               UBaseType_t uxPriority,
                               StackType_t *const puxStackBuffer,
                               StaticTask_t *const pxTaskBuffer);

BaseType_t xTaskCreate(TaskFunction_t pxTaskCode,
                       const char * const pcName,
                       const uint16_t usStackDepth,
                       void * const pvParameters,
                       UBaseType_t uxPriority,
                       TaskHandle_t * const pxCreatedTask);

void vTaskDelete(TaskHandle_t handle);

void vTaskDelay(const TickType_t ticks);


#endif /* TASK_H */
