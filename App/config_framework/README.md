# Timeline Configuration Framework

This folder contains a small framework that:

- defines the timeline in a JSON file,
- validates deterministic schedule rules,
- runs a basic schedulability analysis,
- generates FreeRTOS scheduler configuration C files,
- writes a human-readable report and CSV timeline table.

## Files

- `App/config_framework/generate_timeline.py`: parser, validator, analyzer, code generator.
- `App/config_framework/examples/schedule_example.json`: baseline working schedule.
- `App/config_framework/examples/valid_normal_alt.json`: second full working schedule.
- `App/config_framework/examples/valid_dense_alt.json`: additional full working schedule with denser HRT windows.
- `App/config_framework/examples/valid_minimal.json`: lower-utilization working schedule.
- `App/config_framework/examples/valid_jitter_edge.json`: working schedule near the 1-tick quantization edge.
- `App/config_framework/examples/invalid_overlap.json`: intentionally failing overlap schedule.
- `App/config_framework/run_framework.sh`: convenience wrapper.
- `App/generated/*`: output folder used by the generator.
- `App/config_framework/schedule_example.json`: legacy path kept for compatibility.

All examples above use the same existing task entry functions (`vTask1_InputScan` ... `vTask8_Logging`)

## How it satisfies the assignment

- **Configuration framework**: all schedule parameters are declared in JSON.
- **Schedulability analysis**:
  - checks HRT slot fit inside subframes,
  - checks HRT overlap in each subframe,
  - checks WCET vs slot budget,
  - checks aggregate HRT WCET vs major frame,
  - warns when SRT WCET exceeds slack.
- **Release jitter check**: computes timeline-to-tick quantization jitter and verifies `<= 1 tick`.
- **Skeleton generation**: emits `TT_TaskCfg` array and `vGeneratedConfigureScheduler()`.
- **Test/report support**: emits `tt_generated_report.txt` and `tt_generated_timeline.csv` for regression review.

## Run

```bash
bash App/config_framework/run_framework.sh
```

List available examples:

```bash
bash App/config_framework/run_framework.sh --list
```

Run a specific example by name:

```bash
bash App/config_framework/run_framework.sh valid_normal_alt
```

Run an intentionally failing validation case:

```bash
bash App/config_framework/run_framework.sh invalid_overlap
```

Expected result for `invalid_overlap.json`: generator exits with code `1` and report status `FAIL`.

Direct generator invocation also works:

```bash
python3 App/config_framework/generate_timeline.py \
  --input App/config_framework/examples/schedule_example.json \
  --out-dir App/generated
```

## Expected outputs

- `App/generated/tt_generated_schedule.h`
- `App/generated/tt_generated_schedule.c`
- `App/generated/tt_generated_report.txt`
- `App/generated/tt_generated_timeline.csv`

## Integration status

- `App/generated/tt_generated_schedule.c` is already compiled by `App/Makefile`.
- Startup path already calls `vGeneratedConfigureScheduler()` before `vTTStart()` (see `App/main_blinky.c`).
- Generated task entrypoints currently map to functions implemented in `time_triggered/tt_tasks.c`.

## Remaining TODOs

- TODO: if you change generator timing constants, keep them aligned with `time_triggered/tt_config.h`.
- TODO: extend generator checks if your team adds new scheduler constraints or policies.
