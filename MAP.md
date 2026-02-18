# Project Map

This file is the quick navigation map for the timeline scheduler project.

# Quick navigation

- Build and run on QEMU: `App/Makefile`
- Scheduler core: `time_triggered/`
- Trace and metrics: `scheduler-log/`
- Schedule generation framework: `App/config_framework/`
- Generated schedule artifacts: `App/generated/`
- QEMU test wrapper: `tests/Makefile`

# Directory structure

- `App/`
  - Build entrypoint for Cortex-M3 QEMU.
  - Runtime bootstrap (`main_blinky.c`), mailbox API/tests, integration glue.
- `time_triggered/`
  - Timeline scheduler implementation (`vTTStart`, `vTTTickHook`).
  - Task definitions and scheduler-facing task API.
  - Error handling and FreeRTOS hook integration.
- `scheduler-log/`
  - Trace ring buffer, sink registration, drain task, metrics printing.
- `App/config_framework/`
  - JSON configuration parser/validator/generator.
- `App/generated/`
  - Auto-generated C/H schedule plus report and CSV timeline.
- `tests/`
  - Wrapper target that delegates to `make -C App test-qemu`.
- `FreeRTOS/`
  - Upstream third-party sources and demos (submodule content).

# Runtime flow map

1. `main_blinky()` starts bootstrap tasks and calls `vTaskStartScheduler()`.
2. Startup task executes mailbox/scheduler tests (when enabled in runtime path).
3. `vGeneratedConfigureScheduler()` loads generated task table into the TT scheduler.
4. `vTTStart()` initializes timeline runtime state and support tasks.
5. `vApplicationTickHook()` forwards ticks to `vTTTickHook()`.
6. Scheduler releases HRT/SRT jobs according to the configured major-frame timeline.
7. Trace drain task emits formatted logs and metrics (depending on `TRACE_MODE`).

# Command map

## Build and run

```bash
make -C App build
make -C App run
```

## Regression tests

```bash
make -C App test-qemu
make -C tests
```

## Trace mode control

```bash
make -C App run TRACE_MODE=0
make -C App run TRACE_MODE=1
make -C App test-qemu TRACE_MODE=0
```

## Timeout control

```bash
make -C App test-qemu TEST_TIMEOUT=10
```

## GDB and QEMU debug server

```bash
make -C App gdb_start
make -C App gdb_server_bg
make -C App gdb_attach
make -C App gdb_server_stop
```

# Schedule generation map

## List available JSON examples

```bash
bash App/config_framework/run_framework.sh --list
```

## Generate from named example

```bash
bash App/config_framework/run_framework.sh schedule_example
bash App/config_framework/run_framework.sh valid_normal_alt
bash App/config_framework/run_framework.sh valid_dense_alt
bash App/config_framework/run_framework.sh valid_minimal
bash App/config_framework/run_framework.sh valid_jitter_edge
bash App/config_framework/run_framework.sh invalid_overlap
```

## Generate from explicit path

```bash
bash App/config_framework/run_framework.sh App/config_framework/examples/schedule_example.json
```

## End-to-end generation + test

```bash
bash App/config_framework/run_framework.sh schedule_example
make -C App test-qemu
```

# Test and log map

- UART test log: `App/output/qemu_test.log`
- QEMU stderr capture: `App/output/qemu_test.err`
- Runtime metrics extraction: `App/output/tt_metrics.log`
- Requirement split logs: `App/output/requirements/*.log`

Expected pass markers in `qemu_test.log`:
- `ALL TESTS: PASS`
- `TT SCHED TESTS: PASS`

# Artifact map

- Firmware image: `App/output/RTOSDemo.out`
- Linker map: `App/output/RTOSDemo.map`
- Generated schedule source: `App/generated/tt_generated_schedule.c`
- Generated schedule header: `App/generated/tt_generated_schedule.h`
- Generated validation report: `App/generated/tt_generated_report.txt`
- Generated timeline table: `App/generated/tt_generated_timeline.csv`
