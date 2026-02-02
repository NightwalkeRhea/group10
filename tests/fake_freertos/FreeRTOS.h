#ifndef FREERTOS_H
#define FREERTOS_H

#include <stdint.h>
#include <assert.h>

#define configTICK_RATE_HZ 1000u
#define configMAX_PRIORITIES 8u

#define pdFALSE 0
#define pdTRUE 1

typedef uint32_t TickType_t;
typedef int32_t BaseType_t;
typedef uint32_t UBaseType_t;

#define configASSERT(x) assert((x))

#define taskENTER_CRITICAL()
#define taskEXIT_CRITICAL()
#define taskENTER_CRITICAL_FROM_ISR() ((UBaseType_t)0)
#define taskEXIT_CRITICAL_FROM_ISR(x) (void)(x)

#define portYIELD_FROM_ISR()

#endif /* FREERTOS_H */
