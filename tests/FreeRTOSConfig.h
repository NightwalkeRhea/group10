#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H

/* Tick rate used by scheduler */
#define configTICK_RATE_HZ 1000u
#define configUSE_TASK_NOTIFICATIONS             1

/* Priority range used by tt_config.h when building legacy host tests. */
#define configMAX_PRIORITIES 8u

/* Assertions */
#include <assert.h>
#define configASSERT(x) assert(x)


#endif /* FREERTOS_CONFIG_H */
