# Timeline Configuration Framework (Optional Deliverable)

This folder contains a small framework that:

- defines the timeline in one JSON file,
- validates deterministic schedule rules,
- runs a basic schedulability analysis,
- generates FreeRTOS scheduler configuration C files,
- writes a human-readable report and CSV timeline table.

## Files

- `App/config_framework/generate_timeline.py`: parser, validator, analyzer, code generator.
- `App/config_framework/schedule_example.json`: example input.
- `App/config_framework/run_framework.sh`: convenience wrapper.
- `App/generated/*`: output folder used by the generator.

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

or

```bash
python3 App/config_framework/generate_timeline.py \
  --input App/config_framework/schedule_example.json \
  --out-dir App/generated
```

## Expected outputs

- `App/generated/tt_generated_schedule.h`
- `App/generated/tt_generated_schedule.c`
- `App/generated/tt_generated_report.txt`
- `App/generated/tt_generated_timeline.csv`

## Integration status

- `App/generated/tt_generated_schedule.c` is already compiled by `App/Makefile`.
- Startup path already calls `vGeneratedConfigureScheduler()` before `vTT_Start()` (see `App/main_blinky.c`).
- Generated task entrypoints currently map to functions implemented in `time_triggered/tt_tasks.c`.

## Remaining TODOs

- TODO: if you change generator timing constants, keep them aligned with `time_triggered/tt_config.h`.
- TODO: extend generator checks if your team adds new scheduler constraints or policies.
