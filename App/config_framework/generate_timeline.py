#!/usr/bin/env python3
# FreeRTOS V202212.00
# Copyright (C) 2020 Amazon.com, Inc. or its affiliates. All Rights Reserved.
# SPDX-License-Identifier: MIT

"""Generate and validate a timeline schedule for the FreeRTOS TT scheduler."""

from __future__ import annotations

import argparse
import json
import math
import re
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Dict, List


_C_IDENTIFIER = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")


@dataclass(frozen=True)
class TaskSpec:
    """Specification for a single timeline task.

    Fields:
    - name: C identifier for the task (used in generated code and reports).
    - entry: C function symbol for the task entry point.
    - task_type: "HRT" for hard real-time or "SRT" for soft real-time.
    - subframe_id: subframe index this HRT task is assigned to (ignored for SRT).
    - start_us, end_us: HRT slot start (inclusive) and end (exclusive) in microseconds.
    - wcet_us: worst-case execution time in microseconds.
    - srt_order: SRT ordering priority (lower first), -1 for HRT tasks.
    """
    name: str
    entry: str
    task_type: str
    subframe_id: int
    start_us: int
    end_us: int
    wcet_us: int
    srt_order: int


@dataclass
class AnalysisResult:
    """Result of analyzing a timeline configuration.

    Contains lists of validation `errors` and `warnings`, the ordered `task_table`
    ready for code generation, timing parameters (tick, major frame, subframes),
    and aggregate WCET values for HRT and SRT tasks.
    """
    errors: List[str]
    warnings: List[str]
    task_table: List[TaskSpec]
    tick_hz: int
    major_frame_us: int
    subframe_count: int
    subframe_us: int
    max_jitter_ticks: float
    hrt_wcet_us: int
    srt_wcet_us: int

    @property
    def passed(self) -> bool:
        return len(self.errors) == 0


def _load_config(path: Path) -> Dict:
    """Load and parse the JSON timeline configuration from `path`.

    Returns the parsed dict on success; propagation of JSON errors is left to the caller.
    """
    with path.open("r", encoding="utf-8") as fp:
        return json.load(fp)


def _as_positive_int(cfg: Dict, key: str, errors: List[str]) -> int:
    """Validate that `cfg[key]` exists and is a positive integer.

    On error, append a message to `errors` and return 0.
    """
    value = cfg.get(key)
    if not isinstance(value, int) or value <= 0:
        errors.append(f"{key}: expected a positive integer")
        return 0
    return value


def _normalize_tasks(cfg: Dict, subframe_count: int, errors: List[str]) -> List[TaskSpec]:
    """Convert raw task entries from the configuration into a list of TaskSpec.

    Performs basic validation (names, entries, types, windows, wcet) and collects
    errors into `errors`. Returns an empty list on fatal validation errors.
    """
    raw_tasks = cfg.get("tasks")
    if not isinstance(raw_tasks, list) or len(raw_tasks) == 0:
        errors.append("tasks: expected a non-empty list")
        return []

    seen_names = set()
    normalized: List[TaskSpec] = []

    for idx, raw in enumerate(raw_tasks):
        prefix = f"tasks[{idx}]"
        if not isinstance(raw, dict):
            errors.append(f"{prefix}: expected an object")
            continue

        name = raw.get("name")
        if not isinstance(name, str) or not _C_IDENTIFIER.match(name):
            errors.append(f"{prefix}.name: expected C identifier style string")
            continue
        if name in seen_names:
            errors.append(f"{prefix}.name: duplicate task name '{name}'")
            continue
        seen_names.add(name)

        entry = raw.get("entry")
        if not isinstance(entry, str) or not _C_IDENTIFIER.match(entry):
            errors.append(f"{prefix}.entry: expected C function symbol")
            continue

        task_type_raw = raw.get("type")
        if not isinstance(task_type_raw, str):
            errors.append(f"{prefix}.type: expected 'HRT' or 'SRT'")
            continue

        task_type = task_type_raw.strip().upper()
        if task_type not in ("HRT", "SRT"):
            errors.append(f"{prefix}.type: expected 'HRT' or 'SRT'")
            continue

        wcet_us = raw.get("wcet_us", 0)
        if not isinstance(wcet_us, int) or wcet_us < 0:
            errors.append(f"{prefix}.wcet_us: expected integer >= 0")
            continue

        if task_type == "HRT":
            subframe_id = raw.get("subframe_id")
            start_us = raw.get("start_us")
            end_us = raw.get("end_us")
            if not isinstance(subframe_id, int) or not (0 <= subframe_id < subframe_count):
                errors.append(
                    f"{prefix}.subframe_id: expected integer in [0, {subframe_count - 1}]"
                )
                continue
            if not isinstance(start_us, int) or start_us < 0:
                errors.append(f"{prefix}.start_us: expected integer >= 0")
                continue
            if not isinstance(end_us, int) or end_us <= 0:
                errors.append(f"{prefix}.end_us: expected integer > 0")
                continue
            srt_order = -1
        else:
            subframe_id = 0
            start_us = 0
            end_us = 0
            order_raw = raw.get("order", idx)
            if not isinstance(order_raw, int) or order_raw < 0:
                errors.append(f"{prefix}.order: expected integer >= 0")
                continue
            srt_order = order_raw

        normalized.append(
            TaskSpec(
                name=name,
                entry=entry,
                task_type=task_type,
                subframe_id=subframe_id,
                start_us=start_us,
                end_us=end_us,
                wcet_us=wcet_us,
                srt_order=srt_order,
            )
        )

    return normalized


def _analyze(cfg: Dict) -> AnalysisResult:
    """Analyze and validate the timeline configuration represented by `cfg`.

    Produces an `AnalysisResult` with ordered tasks prepared for generation,
    and collects any errors or warnings found during validation.
    """
    errors: List[str] = []
    warnings: List[str] = []

    tick_hz = _as_positive_int(cfg, "tick_hz", errors)
    major_frame_us = _as_positive_int(cfg, "major_frame_us", errors)
    subframe_count = _as_positive_int(cfg, "subframe_count", errors)

    if major_frame_us > 0 and subframe_count > 0 and major_frame_us % subframe_count != 0:
        errors.append("major_frame_us must be divisible by subframe_count")

    subframe_us = major_frame_us // subframe_count if major_frame_us and subframe_count else 0
    tasks = _normalize_tasks(cfg, subframe_count if subframe_count > 0 else 1, errors)

    hrt_tasks = [t for t in tasks if t.task_type == "HRT"]
    srt_tasks = sorted([t for t in tasks if t.task_type == "SRT"], key=lambda t: (t.srt_order, t.name))

    if len(tasks) > 8:
        errors.append("task_count exceeds course limit: maximum 8 tasks are allowed")

    hrt_by_sf: Dict[int, List[TaskSpec]] = {sf: [] for sf in range(max(subframe_count, 1))}
    for task in hrt_tasks:
        hrt_by_sf[task.subframe_id].append(task)

    max_jitter_ticks = 0.0
    if tick_hz > 0:
        tick_us = 1_000_000.0 / float(tick_hz)

        def _jitter_ticks(time_us: int) -> float:
            mapped_ticks = math.floor((time_us * tick_hz) / 1_000_000.0)
            mapped_us = mapped_ticks * tick_us
            jitter_us = abs(time_us - mapped_us)
            return jitter_us / tick_us

        for task in hrt_tasks:
            max_jitter_ticks = max(max_jitter_ticks, _jitter_ticks(task.start_us), _jitter_ticks(task.end_us))

        if max_jitter_ticks > 1.0:
            errors.append(f"Quantization jitter exceeds 1 tick (max={max_jitter_ticks:.3f} ticks)")

    for sf, sf_tasks in hrt_by_sf.items():
        sf_tasks.sort(key=lambda t: (t.start_us, t.end_us, t.name))
        sf_begin = sf * subframe_us
        sf_end = sf_begin + subframe_us

        prev_end = None
        prev_name = None
        for task in sf_tasks:
            if not (task.start_us < task.end_us):
                errors.append(f"{task.name}: start_us must be < end_us")
                continue

            if task.end_us > major_frame_us:
                errors.append(f"{task.name}: end_us exceeds major frame")

            if task.start_us < sf_begin or task.end_us > sf_end:
                errors.append(
                    f"{task.name}: HRT slot [{task.start_us}, {task.end_us}) does not fit subframe {sf}"
                )

            slot_us = task.end_us - task.start_us
            if task.wcet_us > 0 and task.wcet_us > slot_us:
                errors.append(
                    f"{task.name}: wcet_us ({task.wcet_us}) exceeds slot budget ({slot_us})"
                )

            if prev_end is not None and task.start_us < prev_end:
                errors.append(
                    f"HRT overlap in subframe {sf}: {prev_name} overlaps with {task.name}"
                )

            prev_end = task.end_us
            prev_name = task.name

        sf_wcet = sum(t.wcet_us for t in sf_tasks)
        if sf_wcet > subframe_us:
            errors.append(
                f"Subframe {sf}: sum of HRT wcet_us ({sf_wcet}) exceeds subframe budget ({subframe_us})"
            )

    hrt_wcet_us = sum(t.wcet_us for t in hrt_tasks)
    srt_wcet_us = sum(t.wcet_us for t in srt_tasks)
    if hrt_wcet_us > major_frame_us:
        errors.append(
            f"Major frame overload: HRT wcet sum ({hrt_wcet_us}) exceeds major frame ({major_frame_us})"
        )

    slack_us = max(major_frame_us - hrt_wcet_us, 0)
    if srt_wcet_us > slack_us:
        warnings.append(
            f"SRT wcet sum ({srt_wcet_us}) exceeds slack ({slack_us}); SRT completion is not guaranteed"
        )

    ordered_hrt = []
    for sf in range(max(subframe_count, 1)):
        ordered_hrt.extend(sorted(hrt_by_sf[sf], key=lambda t: (t.start_us, t.end_us, t.name)))

    ordered_tasks = ordered_hrt + srt_tasks

    return AnalysisResult(
        errors=errors,
        warnings=warnings,
        task_table=ordered_tasks,
        tick_hz=tick_hz,
        major_frame_us=major_frame_us,
        subframe_count=subframe_count,
        subframe_us=subframe_us,
        max_jitter_ticks=max_jitter_ticks,
        hrt_wcet_us=hrt_wcet_us,
        srt_wcet_us=srt_wcet_us,
    )


def _render_header(result: AnalysisResult, task_count: int) -> str:
    """Render the C header file content for the generated schedule.

    Uses values from `result` to fill preprocessor macros and declarations.
    Returns the complete header file text as a string.
    """
    return f"""/*
 * Precise Timeline Scheduler for FreeRTOS
 * Operating Systems for Embedded Systems
 * Politecnico di Torino
 *
 * Copyright (C) 2026 Group 10
 *
 * SPDX-License-Identifier: MIT
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */
#ifndef TT_GENERATED_SCHEDULE_H
#define TT_GENERATED_SCHEDULE_H

#include <stdint.h>
#include "tt_scheduler.h"

#define TT_GENERATED_TICK_HZ ({result.tick_hz}u)
#define TT_GENERATED_MAJOR_US ({result.major_frame_us}u)
#define TT_GENERATED_SUBFRAME_COUNT ({result.subframe_count}u)
#define TT_GENERATED_SUBFRAME_US ({result.subframe_us}u)
#define TT_GENERATED_TASK_COUNT ({task_count}u)

extern const TT_TaskCfg xGeneratedTimelineTasks[ TT_GENERATED_TASK_COUNT ];
extern const uint16_t usGeneratedTimelineTaskCount;

/* Call once during init, before vTTStart(). */
void vGeneratedConfigureScheduler( void );

#endif /* TT_GENERATED_SCHEDULE_H */
"""


def _task_literal(task: TaskSpec) -> str:
    """Return a C initializer literal for a single `TaskSpec`.

    The returned string is suitable for inclusion in the generated `xGeneratedTimelineTasks`
    array in the .c file.
    """
    if task.task_type == "HRT":
        return (
            "    {\n"
            f"        .pcTaskName = \"{task.name}\",\n"
            f"        .pxTaskCode = {task.entry},\n"
            "        .pvParameters = NULL,\n"
            "        .xTaskType = TT_HRT,\n"
            f"        .usSubframeId = {task.subframe_id}u,\n"
            f"        .ulStartUs = {task.start_us}u,\n"
            f"        .ulEndUs = {task.end_us}u\n"
            "    }"
        )

    return (
        "    {\n"
        f"        .pcTaskName = \"{task.name}\",\n"
        f"        .pxTaskCode = {task.entry},\n"
        "        .pvParameters = NULL,\n"
        "        .xTaskType = TT_SRT,\n"
        "        .usSubframeId = 0u,\n"
        "        .ulStartUs = 0u,\n"
        "        .ulEndUs = 0u\n"
        "    }"
    )


def _render_source(result: AnalysisResult) -> str:
    """Render the C source (.c) file content for the generated schedule.

    Extern declarations for task entry functions are emitted and the task
    configuration array and helper function to register the schedule are
    produced.
    """
    tasks = result.task_table
    task_literals = ",\n".join(_task_literal(task) for task in tasks)
    extern_entries = []
    seen_entries = set()
    for task in tasks:
        if task.entry in seen_entries:
            continue
        extern_entries.append(task.entry)
        seen_entries.add(task.entry)
    externs = "\n".join(f"extern void {entry}( void * pvParameters );" for entry in extern_entries)

    return f"""/*
 * Precise Timeline Scheduler for FreeRTOS
 * Operating Systems for Embedded Systems
 * Politecnico di Torino
 *
 * Copyright (C) 2026 Group 10
 *
 * SPDX-License-Identifier: MIT
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */
#include "tt_generated_schedule.h"

#include "FreeRTOS.h"

{externs}

const TT_TaskCfg xGeneratedTimelineTasks[ TT_GENERATED_TASK_COUNT ] =
{{
{task_literals}
}};

const uint16_t usGeneratedTimelineTaskCount = TT_GENERATED_TASK_COUNT;

void vGeneratedConfigureScheduler( void )
{{
    vTTConfigureScheduler( xGeneratedTimelineTasks, usGeneratedTimelineTaskCount );
}}
"""


def _render_csv(result: AnalysisResult) -> str:
    """Render a CSV representation of the generated timeline suitable for
    inspection or import into spreadsheets.
    """
    lines = [
        "index,name,type,subframe_id,start_us,end_us,wcet_us,order,slot_us",
    ]

    for idx, task in enumerate(result.task_table):
        order = task.srt_order if task.task_type == "SRT" else -1
        slot_us = task.end_us - task.start_us if task.task_type == "HRT" else 0
        lines.append(
            f"{idx},{task.name},{task.task_type},{task.subframe_id},{task.start_us},"
            f"{task.end_us},{task.wcet_us},{order},{slot_us}"
        )

    return "\n".join(lines) + "\n"


def _render_report(result: AnalysisResult, input_path: Path) -> str:
    """Render a human-readable analysis report summarizing checks, errors,
    warnings, and utilization numbers.
    """
    total_wcet = result.hrt_wcet_us + result.srt_wcet_us
    total_util = (100.0 * total_wcet / result.major_frame_us) if result.major_frame_us else 0.0
    hrt_util = (100.0 * result.hrt_wcet_us / result.major_frame_us) if result.major_frame_us else 0.0
    slack_us = max(result.major_frame_us - result.hrt_wcet_us, 0)

    lines = [
        "Timeline Configuration Report",
        "============================",
        f"Status: {'PASS' if result.passed else 'FAIL'}",
        "",
        "Input summary",
        f"- source_json: {input_path.name}",
        f"- source_path: {input_path.resolve()}",
        f"- tick_hz: {result.tick_hz}",
        f"- major_frame_us: {result.major_frame_us}",
        f"- subframe_count: {result.subframe_count}",
        f"- subframe_us: {result.subframe_us}",
        f"- task_count: {len(result.task_table)}",
        "",
        "Schedulability summary",
        f"- HRT wcet sum: {result.hrt_wcet_us} us ({hrt_util:.2f}% of major frame)",
        f"- SRT wcet sum: {result.srt_wcet_us} us",
        f"- Total wcet sum: {total_wcet} us ({total_util:.2f}% of major frame)",
        f"- Slack available for SRT: {slack_us} us",
        f"- Max release quantization jitter: {result.max_jitter_ticks:.3f} ticks",
        "",
        "Checks",
        "- Release jitter target <= 1 tick: " + ("PASS" if result.max_jitter_ticks <= 1.0 else "FAIL"),
        "- HRT window overlap check: " + ("PASS" if not any("overlap" in e.lower() for e in result.errors) else "FAIL"),
        "- HRT slot fit check: " + ("PASS" if not any("does not fit subframe" in e for e in result.errors) else "FAIL"),
        "",
    ]

    if result.errors:
        lines.append("Errors")
        for item in result.errors:
            lines.append(f"- {item}")
        lines.append("")

    if result.warnings:
        lines.append("Warnings")
        for item in result.warnings:
            lines.append(f"- {item}")
        lines.append("")

    lines.extend(
        [
            "Integration notes",
            "- App/generated/tt_generated_schedule.c is expected to be part of App/Makefile SOURCE_FILES.",
            "- Ensure each generated task entry symbol exists in App/ or time_triggered/ sources.",
            "- Call vGeneratedConfigureScheduler() before vTTStart().",
            "- Keep TT_GENERATED_* timing constants aligned with time_triggered/tt_config.h.",
            "",
        ]
    )

    return "\n".join(lines)


def _write_text(path: Path, data: str) -> None:
    """Write `data` to `path`, creating parent directories if necessary."""
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", encoding="utf-8") as fp:
        fp.write(data)


def _parse_args(argv: List[str]) -> argparse.Namespace:
    """Parse command-line arguments (or `argv`) for the generator script."""
    parser = argparse.ArgumentParser(description="Generate TT schedule C files from JSON")
    parser.add_argument(
        "--input",
        default="App/config_framework/examples/schedule_example.json",
        help="Path to timeline JSON configuration",
    )
    parser.add_argument(
        "--out-dir",
        default="App/generated",
        help="Directory where generated files are written",
    )
    parser.add_argument(
        "--fail-on-warning",
        action="store_true",
        help="Treat warnings as errors",
    )
    return parser.parse_args(argv)


def main(argv: List[str]) -> int:
    """Main entry point for the script. Processes the config, validates it,
    generates files, and returns an exit code (0 success, non-zero on error).
    """
    args = _parse_args(argv)
    input_path = Path(args.input)
    out_dir = Path(args.out_dir)

    if not input_path.exists():
        print(f"ERROR: input config not found: {input_path}", file=sys.stderr)
        return 2

    cfg = _load_config(input_path)
    result = _analyze(cfg)

    if args.fail_on_warning and result.warnings:
        result.errors.extend([f"warning promoted to error: {w}" for w in result.warnings])

    header_path = out_dir / "tt_generated_schedule.h"
    source_path = out_dir / "tt_generated_schedule.c"
    report_path = out_dir / "tt_generated_report.txt"
    csv_path = out_dir / "tt_generated_timeline.csv"

    _write_text(header_path, _render_header(result, len(result.task_table)))
    _write_text(source_path, _render_source(result))
    _write_text(report_path, _render_report(result, input_path))
    _write_text(csv_path, _render_csv(result))

    print(f"Generated: {header_path}")
    print(f"Generated: {source_path}")
    print(f"Generated: {report_path}")
    print(f"Generated: {csv_path}")

    if result.errors:
        print("Schedule validation failed. See report for details.", file=sys.stderr)
        return 1

    print("Schedule validation passed.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
