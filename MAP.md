# Project Map

## Component Map

- `App/`: application entrypoint, tests, build, generated timeline integration
- `time_triggered/`: timeline scheduler core (`vTTTickHook`, config, error handling, task wrappers)
- `scheduler-log/`: trace sink and metrics drain support
- `App/config_framework/`: JSON parser/validator/generator for timeline schedules
- `App/generated/`: generated schedule C/H plus analysis outputs
- `tests/`: wrapper Makefile to invoke QEMU test target
- `FreeRTOS/`: upstream kernel/demo/plus sources (third-party)

## Command Map

### Main test flow

```bash
make -C App test-qemu
```

### Alternate test entrypoint

```bash
make -C tests
```

### Trace mode toggle

```bash
make -C App test-qemu TRACE_MODE=0
make -C App test-qemu TRACE_MODE=1
```

### Increase QEMU timeout

```bash
make -C App test-qemu TEST_TIMEOUT=10
```

## Timeline Schedule Map (JSON)

### List example schedules

```bash
bash App/config_framework/run_framework.sh --list
```

### Generate from specific examples

```bash
bash App/config_framework/run_framework.sh schedule_example
bash App/config_framework/run_framework.sh valid_normal_alt
bash App/config_framework/run_framework.sh valid_dense_alt
bash App/config_framework/run_framework.sh valid_minimal
bash App/config_framework/run_framework.sh valid_jitter_edge
bash App/config_framework/run_framework.sh invalid_overlap
```

### Generate from explicit path

```bash
bash App/config_framework/run_framework.sh App/config_framework/examples/schedule_example.json
```

### End-to-end workflow

```bash
bash App/config_framework/run_framework.sh schedule_example
make -C App test-qemu
```

## Artifact Map

- Firmware image: `App/output/RTOSDemo.out`
- QEMU logs: `App/output/qemu_test.log`, `App/output/qemu_test.err`
- Linker map: `App/output/RTOSDemo.map`
- Generated schedule: `App/generated/tt_generated_schedule.c`, `App/generated/tt_generated_schedule.h`
- Generator report: `App/generated/tt_generated_report.txt`, `App/generated/tt_generated_timeline.csv`
