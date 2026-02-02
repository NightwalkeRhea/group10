#include "FreeRTOS.h"
#include "task.h"

void vTask1(void *arg); // Input Scan HRT
void vTask2(void *arg); // Debounce HRT
void vTask3(void *arg); // Local Processing HRT
void vTask4(void *arg); // CAN RX HRT
void vTask5(void *arg); // Body Logic HRT
void vTask6(void *arg); // Output HRT
void vTask7(void *arg); // Diagnostics SRT
void vTask8(void *arg); // Logging SRT