# Precise Timeline Scheduler for FreeRTOS (Cortex-M3 QEMU)

This repository implements a deterministic, timeline-driven scheduler on top of FreeRTOS for the 2026 project assignment.

The implementation targets the FreeRTOS Cortex-M3 QEMU demo and provides:
- timeline-based task release and execution,
- HRT/SRT behavior with deterministic frame repetition,
- mailbox-based inter-task communication,
- tick-level tracing and runtime metrics,
- automated QEMU regression tests.

# Quick setup

1. Clone the repository and initialize submodules.
```sh
git clone [https://baltig.polito.it/eos25/group10.git]()
cd group10
git submodule update --init --recursive
```

2. Install required tools.
- `arm-none-eabi-gcc`
- `qemu-system-arm`
- `arm-none-eabi-gdb` or `gdb-multiarch`
- `python3`
- `make`

3. (Optional) Regenerate schedule files from JSON.
```sh
bash App/config_framework/run_framework.sh
```

# Running standalone simulations

Build and run the QEMU image:
```sh
make -C App build
make -C App run
```

Useful runtime options:
- `TRACE_MODE=1` (default): formatted trace output enabled.
- `TRACE_MODE=0`: keep ring-buffer trace only; reduce print overhead.

Example:
```sh
make -C App run TRACE_MODE=0
```

# Running regression tests (QEMU)

Run the full target-side regression suite:
```sh
make -C App test-qemu
```

Alternative wrapper:
```sh
make -C tests
```

Optional parameters:
```sh
make -C App test-qemu TEST_TIMEOUT=10
make -C App test-qemu TRACE_MODE=0
```

A run passes only if UART log contains:
- `ALL TESTS: PASS`
- `TT SCHED TESTS: PASS`

# GitLab CI

This repository includes a pipeline definition at `.gitlab-ci.yml`.

Pipeline stages:
- `generate`: runs `bash App/config_framework/run_framework.sh schedule_example`
- `build`: runs `make -C App build`
- `test`: runs `make -C App test-qemu TEST_TIMEOUT=20`

Artifacts uploaded by CI:
- `App/generated/tt_generated_schedule.c`
- `App/generated/tt_generated_schedule.h`
- `App/generated/tt_generated_report.txt`
- `App/generated/tt_generated_timeline.csv`
- `App/output/RTOSDemo.out`
- `App/output/RTOSDemo.map`
- `App/output/qemu_test.log`
- `App/output/qemu_test.err`
- `App/output/tt_metrics.log`
- `App/output/requirements/`

# Logs and generated artifacts

Main runtime and test artifacts are written under `App/output/`:
- `qemu_test.log`: UART output used for pass/fail detection.
- `qemu_test.err`: QEMU stderr capture.
- `tt_metrics.log`: extracted metric lines.
- `requirements/*.log`: requirement-focused split logs.
- `RTOSDemo.out`, `RTOSDemo.map`: ELF and linker map.

Generated schedule artifacts are written under `App/generated/`:
- `tt_generated_schedule.h`
- `tt_generated_schedule.c`
- `tt_generated_report.txt`
- `tt_generated_timeline.csv`

# Scheduler API surface

Main scheduler interface is in `time_triggered/tt_scheduler.h`:
- `xTTConfigureScheduler(...)`, `vTTConfigureScheduler(...)`
- `vTTStart()`
- `vTTTickHook()`
- `usTTGetMyId()`, `ucTTKillRequested()`, `vTTMarkDone()`

Trace interface is in `scheduler-log/tt_trace.h`:
- `vTTTraceLog(...)`, `vTTTraceLogFromISR(...)`
- `ucTTTraceGet(...)`, `vTTTraceClear(...)`
- `vTTTraceSetSink(...)`, `vTTTraceDrainTask(...)`

# Configuration framework

The configuration framework lives in `App/config_framework/`.
It validates JSON schedules, performs schedulability checks, and generates C configuration files used by the runtime.

See `App/config_framework/README.md` for details.

# Debugging

Start QEMU as a GDB server and attach:
```sh
make -C App gdb_start
```

Or manually:
```sh
make -C App gdb_server_bg
make -C App gdb_attach
```

If you hit a HardFault, you will stop in `prvGetRegistersFromStack()` from `startup_gcc.c`.
In GDB, use CPU registers with `$` (for example `$pc`, `$psp`) and the saved globals without `$` (for example `pc`, `lr`, `psr`).

# Directory structure

Top-level project directories:
- `App/`: build entrypoint, app wiring, mailbox tests, QEMU test harness.
- `time_triggered/`: timeline scheduler core, task bodies, hooks, error handling.
- `scheduler-log/`: trace ring buffer and emit/drain logic.
- `tests/`: wrapper make targets for QEMU regression.
- `FreeRTOS/`: FreeRTOS upstream tree (submodule and related sources).

# Issues and troubleshooting

Common checks:
- Verify toolchain paths: `arm-none-eabi-gcc --version`, `qemu-system-arm --version`.
- If `qemu_test.log` is empty, increase timeout: `TEST_TIMEOUT=10`.
- If behavior differs across machines, compare:
  - compiler version,
  - QEMU version,
  - generated schedule files in `App/generated/`.

# Contributing

Use feature branches and keep commits scoped by subsystem (scheduler, trace, framework, tests).
For submodule-related changes, commit inside the submodule first, then commit the updated submodule pointer in this repository.
