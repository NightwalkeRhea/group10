# Timeline Configuration Framework

This folder contains the configuration framework used to define, validate, and generate timeline schedules for the FreeRTOS precise scheduler.

It converts JSON schedule definitions into C source/header files consumed by the runtime scheduler.

# Quick setup

From repository root:
```sh
bash App/config_framework/run_framework.sh
```

List available example configurations:
```sh
bash App/config_framework/run_framework.sh --list
```

Run a specific example:
```sh
bash App/config_framework/run_framework.sh valid_normal_alt
```

Run with an explicit JSON path:
```sh
bash App/config_framework/run_framework.sh App/config_framework/examples/schedule_example.json
```

# Input configuration format

A schedule JSON must define:
- `tick_hz` (positive integer)
- `major_frame_us` (positive integer)
- `subframe_count` (positive integer)
- `tasks` (non-empty list)

Task fields:
- `name`: C identifier style string
- `entry`: C function symbol name
- `type`: `"HRT"` or `"SRT"`
- `wcet_us`: integer >= 0

Additional HRT fields:
- `subframe_id`
- `start_us`
- `end_us`

Additional SRT field:
- `order`

Reference example:
- `App/config_framework/examples/schedule_example.json`

# Validation and analysis

The generator performs:
- basic schema validation,
- major frame/subframe consistency checks,
- HRT slot bound checks inside subframes,
- HRT overlap detection per subframe,
- `wcet_us` vs slot budget checks,
- aggregate HRT load checks vs major frame budget,
- SRT slack warning checks,
- tick quantization jitter check (`<= 1 tick`),
- course-limit check (max 8 tasks).

If validation fails, generation exits with non-zero status and the report marks the run as `FAIL`.

# Generated outputs

By default outputs are written to `App/generated/`:
- `tt_generated_schedule.h`
- `tt_generated_schedule.c`
- `tt_generated_report.txt`
- `tt_generated_timeline.csv`

# Runtime integration

Generated files are compiled by `App/Makefile`.

Runtime flow:
1. call `vGeneratedConfigureScheduler()`
2. call `vTTStart()`
3. scheduler is driven from `vApplicationTickHook()` via `vTTTickHook()`

# Example test flow

1. Generate schedule:
```sh
bash App/config_framework/run_framework.sh schedule_example
```

2. Build and run QEMU regression:
```sh
make -C App test-qemu
```

3. Check generated report:
- `App/generated/tt_generated_report.txt`

# Example failing case

This example is intentionally invalid (overlapping HRT windows):
```sh
bash App/config_framework/run_framework.sh invalid_overlap
```

Expected behavior:
- non-zero exit code,
- report status indicates `FAIL`.

# Directory structure

- `generate_timeline.py`: parser, validator, analyzer, code generator.
- `run_framework.sh`: convenience wrapper script.
- `examples/*.json`: sample valid/invalid schedules.
- `../generated/`: generated C/report/timeline outputs.

# Troubleshooting

- If generation fails, read `App/generated/tt_generated_report.txt` first.
- If JSON path is not found, use `--list` to confirm available examples.
- Keep `tick_hz` and major/subframe timing aligned with runtime expectations in `time_triggered/tt_config.h`.
