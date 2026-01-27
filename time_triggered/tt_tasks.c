#include "FreeRTOS.h"
#include "task.h"
#include "tt_scheduler.h"


//just an example of 2 tasks to visualize better
static const TT_TaskCfg tt_tasks[] = {
    {
        .task_name  = "T1",
        .entry      = vTask1,
        .arg        = NULL,
        .type       = TT_HRT,
        .subframe_id= 0,
        .start_us   = 0,
        .end_us     = 1000
    },
    {
        .task_name  = "T2",
        .entry      = vTask2,
        .arg        = NULL,
        .type       = TT_HRT,
        .subframe_id= 0,
        .start_us   = 1000,
        .end_us     = 2000
    },
    
};

//example to implement cooperative deletion on a task (for tests)
//random values

void vTask1(void *arg)
{
    (void)arg;

    vTaskSuspend(NULL); // wait for first release

    for (;;)
    {
        uint16_t my_id = vTT_GetMyId();

        for (volatile uint32_t k = 0; k < 50000u; k++)
        {
            if (vTT_KillRequested(my_id))
            {
                // terminate cooperatively on deadline miss
                vTT_MarkDone(my_id);
            }
        }

        vTT_MarkDoneAndPark(my_id);
    }
}


void vTask2(void *arg)
{
    (void)arg;

    vTaskSuspend(NULL); // wait for first release

    for (;;)
    {
        uint16_t my_id = vTT_GetMyId();

        for (volatile uint32_t k = 0; k < 50000u; k++)
        {
            if (vTT_KillRequested(my_id))
            {
                // terminate cooperatively on deadline miss
                vTT_MarkDone(my_id);
            }
        }

        vTT_MarkDoneAndPark(my_id);
    }
}
void vTask3(void *arg) { }
void vTask4(void *arg) { }
void vTask5(void *arg) { }
void vTask6(void *arg) { }
void vTask7(void *arg) { }
void vTask8(void *arg) { }





