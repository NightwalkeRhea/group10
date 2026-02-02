#include "tt_test_helpers.h"
#include "time_triggered/tt_scheduler.h"
#include "scheduler-log/tt_trace.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static void dummy_task(void *arg) { (void)arg; }

static size_t drain_events(TT_TraceEvent *out, size_t max)
{
    size_t n = 0;
    TT_TraceEvent ev;
    while (n < max && TT_TraceGet(&ev))
    {
        out[n++] = ev;
    }
    return n;
}

static int has_event(TT_TraceEvent *events,
                     size_t n,
                     TT_TraceEventType type,
                     const TT_TaskCfg *cfg,
                     size_t cfg_count,
                     const char *task_name)
{
    for (size_t i = 0; i < n; i++)
    {
        if (events[i].event == (uint8_t)type)
        {
            uint16_t id = events[i].task_id;
            if (cfg != NULL && task_name != NULL && id < cfg_count)
            {
                if (strcmp(cfg[id].task_name, task_name) == 0)
                {
                    return 1;
                }
            }
            else
            {
                return 1;
            }
        }
    }
    return 0;
}

static void test_trace_basic(void)
{
    TT_TraceClear();
    tt_test_set_tick(1);
    TT_TraceLogFromISR(TT_TRACE_TASK_START, 1u, 0u);
    tt_test_set_tick(2);
    TT_TraceLogFromISR(TT_TRACE_TASK_END, 1u, 0u);

    TT_TraceEvent ev[4];
    size_t n = drain_events(ev, 4);
    assert(n == 2);
    assert(ev[0].tick == 1);
    assert(ev[1].tick == 2);
    assert(ev[0].event == TT_TRACE_TASK_START);
    assert(ev[1].event == TT_TRACE_TASK_END);
}

static void test_scheduler_start_end(void)
{
    const TT_TaskCfg cfg[] = {
        {
            .task_name = "A",
            .entry = dummy_task,
            .arg = NULL,
            .type = TT_HRT,
            .subframe_id = 0,
            .start_us = 0,
            .end_us = 10000
        },
    };

    TT_TraceClear();
    vTT_ConfigureScheduler(cfg, 1);
    tt_test_set_tick(0);
    vTT_Start();

    vTT_TickHook();
    vTT_MarkDone(0);

    TT_TraceEvent ev[16];
    size_t n = drain_events(ev, 16);
    assert(has_event(ev, n, TT_TRACE_TASK_START, cfg, 1u, "A"));
    assert(has_event(ev, n, TT_TRACE_TASK_END, cfg, 1u, "A"));
}

static void test_deadline_miss(void)
{
    const TT_TaskCfg cfg[] = {
        {
            .task_name = "B",
            .entry = dummy_task,
            .arg = NULL,
            .type = TT_HRT,
            .subframe_id = 0,
            .start_us = 0,
            .end_us = 5000
        },
    };

    TT_TraceClear();
    vTT_ConfigureScheduler(cfg, 1);
    tt_test_set_tick(0);
    vTT_Start();

    vTT_TickHook();
    tt_test_set_tick(6);
    vTT_TickHook();

    TT_TraceEvent ev[16];
    size_t n = drain_events(ev, 16);
    assert(has_event(ev, n, TT_TRACE_DEADLINE_MISS, cfg, 1u, "B"));
    assert(has_event(ev, n, TT_TRACE_FORCED_TERMINATION, NULL, 0u, NULL));
}

int main(void)
{
    test_trace_basic();
    test_scheduler_start_end();
    test_deadline_miss();

    printf("All tests passed.\n");
    return 0;
}
