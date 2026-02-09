#include "FreeRTOS.h"
#include "tt_test_helpers.h"
#include "tt_scheduler.h"
#include "tt_trace.h"
#include "tt_error_handling.h"



#include <assert.h>
#include <stdio.h>
#include <string.h>

static void dummy_task(void *arg) { (void)arg; }

/* -------------------------
 * Trace helpers
 * ------------------------- */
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

/* -------------------------
 * Error helpers
 * ------------------------- */
static void assert_last_error(TT_ErrorCode expected_code, uint16_t expected_task_id)
{
    TT_ErrorRecord r;
    assert(TT_ErrorGetLast(&r) == 1u);
    assert(r.code == expected_code);
    assert(r.task_id == expected_task_id);
}

static void assert_cfg_fails(const TT_TaskCfg *cfg,
                            uint16_t count,
                            TT_ErrorCode expected_out_err,
                            TT_ErrorCode expected_logged_err,
                            uint16_t expected_task_id)
{
    TT_ErrorClear();

    TT_ErrorCode err = TT_ERR_NONE;
    BaseType_t ok = xTT_ConfigureScheduler(cfg, count, &err);

    assert(ok == pdFAIL);
    assert(err == expected_out_err);

    assert_last_error(expected_logged_err, expected_task_id);
}

/* -------------------------
 * Tests
 * ------------------------- */
static void test_trace_push_pop_orders_events(void)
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

static void test_error_records_last_and_counts(void)
{
    TT_ErrorClear();
    tt_test_set_tick(10);
    TT_RaiseErrorFromISR(TT_ERR_RT_NOT_CONFIGURED, 0u, xTaskGetTickCountFromISR(), 0u);

    TT_ErrorRecord r;
    assert(TT_ErrorGetLast(&r) == 1u);
    assert(r.code == TT_ERR_RT_NOT_CONFIGURED);
    assert(r.tick == 10);
    assert(TT_ErrorGetCount(TT_ERR_RT_NOT_CONFIGURED) == 1u);
}

static void test_sched_hrt_runs_and_marks_done(void)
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
    (void)xTT_ConfigureScheduler(cfg, 1, NULL);
    tt_test_set_tick(0);
    vTT_Start();

    vTT_TickHook();
    vTT_MarkDone(0);

    TT_TraceEvent ev[16];
    size_t n = drain_events(ev, 16);

    assert(has_event(ev, n, TT_TRACE_TASK_START, cfg, 1u, "A"));
    assert(has_event(ev, n, TT_TRACE_TASK_END, cfg, 1u, "A"));
}

static void test_sched_hrt_deadline_miss_raises_trace_and_error(void)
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
    TT_ErrorClear();

    (void)xTT_ConfigureScheduler(cfg, 1, NULL);
    tt_test_set_tick(0);
    vTT_Start();

    vTT_TickHook();      /* releases and starts B */
    tt_test_set_tick(6); /* tick passes deadline */
    vTT_TickHook();      /* enforces deadline miss */

    TT_TraceEvent ev[16];
    size_t n = drain_events(ev, 16);

    assert(has_event(ev, n, TT_TRACE_DEADLINE_MISS, cfg, 1u, "B"));
    assert(has_event(ev, n, TT_TRACE_FORCED_TERMINATION, NULL, 0u, NULL));
    assert(TT_ErrorGetCount(TT_ERR_RT_DEADLINE_MISS) == 1u);
}

static void test_cfg_rejects_time_order(void)
{
    const TT_TaskCfg bad_cfg[] = {
        {
            .task_name = "BAD",
            .entry = dummy_task,
            .arg = NULL,
            .type = TT_HRT,
            .subframe_id = 0,
            .start_us = 10000,
            .end_us   = 10000
        }
    };

    assert_cfg_fails(bad_cfg, 1,
                     TT_ERR_CFG_TIME_ORDER,
                     TT_ERR_CFG_TIME_ORDER,
                     0u);
}

static void test_cfg_rejects_invalid_subframe(void)
{
    const TT_TaskCfg bad_cfg[] = {
        {
            .task_name = "BAD_SF",
            .entry = dummy_task,
            .arg = NULL,
            .type = TT_HRT,
            .subframe_id = TT_SUBFRAME_COUNT,
            .start_us = 0,
            .end_us = 10000
        }
    };

    assert_cfg_fails(bad_cfg, 1,
                     TT_ERR_CFG_SUBFRAME_ID,
                     TT_ERR_CFG_SUBFRAME_ID,
                     0u);
}

static void test_cfg_rejects_too_many_hrt_in_subframe(void)
{
    TT_TaskCfg cfg[TT_MAX_HRT_PER_SUBFRAME + 1];

    for (uint16_t i = 0; i < (TT_MAX_HRT_PER_SUBFRAME + 1); i++)
    {
        cfg[i].task_name = "HRT";
        cfg[i].entry = dummy_task;
        cfg[i].arg = NULL;
        cfg[i].type = TT_HRT;
        cfg[i].subframe_id = 0;
        cfg[i].start_us = i * 1000u;
        cfg[i].end_us = (i + 1u) * 1000u;
    }

    assert_cfg_fails(cfg, (uint16_t)(TT_MAX_HRT_PER_SUBFRAME + 1),
                     TT_ERR_CFG_TOO_MANY_HRT_IN_SUBFRAME,
                     TT_ERR_CFG_TOO_MANY_HRT_IN_SUBFRAME,
                     (uint16_t)TT_MAX_HRT_PER_SUBFRAME);
}

static void test_cfg_rejects_zero_task_count(void)
{
    TT_ErrorClear();

    TT_TaskCfg dummy; /* just to make cfg non-NULL */

    TT_ErrorCode err = TT_ERR_NONE;
    BaseType_t ok = xTT_ConfigureScheduler(&dummy, 0, &err);

    assert(ok == pdFAIL);
    assert(err == TT_ERR_CFG_TASK_COUNT);

    assert_last_error(TT_ERR_CFG_TASK_COUNT, 0u);    
}
static void test_cfg_rejects_null_cfg(void)
{
    TT_ErrorClear();

    TT_ErrorCode err = TT_ERR_NONE;
    BaseType_t ok = xTT_ConfigureScheduler(NULL, 1, &err);

    assert(ok == pdFAIL);
    assert(err == TT_ERR_CFG_NULL);

    assert_last_error(TT_ERR_CFG_NULL, 0u);
}

int main(void)
{
    test_trace_push_pop_orders_events();
    test_error_records_last_and_counts();
    test_sched_hrt_runs_and_marks_done();
    test_sched_hrt_deadline_miss_raises_trace_and_error();

    test_cfg_rejects_time_order();
    test_cfg_rejects_invalid_subframe();
    test_cfg_rejects_too_many_hrt_in_subframe();
    test_cfg_rejects_zero_task_count();
    test_cfg_rejects_null_cfg();

    printf("All tests passed.\n");
    return 0;
}
