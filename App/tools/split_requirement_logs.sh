#!/usr/bin/env bash
# FreeRTOS V202212.00
# Copyright (C) 2020 Amazon.com, Inc. or its affiliates. All Rights Reserved.
# SPDX-License-Identifier: MIT

# Split mixed QEMU test output into per-requirement log files.
set -euo pipefail

OUT_DIR="${1:-./output}"
QEMU_LOG="${OUT_DIR}/qemu_test.log"
METRICS_LOG="${OUT_DIR}/tt_metrics.log"
REQ_DIR="${OUT_DIR}/requirements"

if [[ ! -f "${QEMU_LOG}" ]]; then
    echo "Missing input log: ${QEMU_LOG}" >&2
    exit 1
fi

mkdir -p "${REQ_DIR}"

search_lines() {
    local pattern="$1"
    local file="$2"

    if command -v rg >/dev/null 2>&1; then
        rg -n "${pattern}" "${file}" || true
    else
        grep -En "${pattern}" "${file}" || true
    fi
}

{
    echo "[requirement] automated_suite_summary"
    search_lines "ALL TESTS: PASS|TT SCHED TESTS: PASS|^[[:alnum:]_]+: FAIL$|^ALL TESTS: FAIL$|^TT SCHED TESTS: FAIL$" "${QEMU_LOG}"
} > "${REQ_DIR}/00_suite_summary.log"

{
    echo "[requirement] stress_test_overlapping_hrt_tasks"
    search_lines "TTSchedCfgOverlap: (PASS|FAIL)" "${QEMU_LOG}"
} > "${REQ_DIR}/01_stress_overlap_hrt.log"

{
    echo "[requirement] edge_case_minimal_timing_gap"
    search_lines "TTSchedMinimalGap: (PASS|FAIL)" "${QEMU_LOG}"
} > "${REQ_DIR}/02_edge_minimal_gap.log"

{
    echo "[requirement] timing_consistency_release_jitter"
    search_lines "TTSchedJitter: (PASS|FAIL)" "${QEMU_LOG}"
    if [[ -f "${METRICS_LOG}" ]]; then
        search_lines "\\[TT_REQ\\].*release_jitter_le_[0-9]+_tick=(PASS|FAIL)" "${METRICS_LOG}"
    fi
} > "${REQ_DIR}/03_timing_jitter.log"

{
    echo "[requirement] determinism_frame_repeatability"
    search_lines "TTSchedFrameRepeat: (PASS|FAIL)" "${QEMU_LOG}"
} > "${REQ_DIR}/04_determinism_frame_repeat.log"

{
    echo "[requirement] srt_preemption_by_hrt"
    search_lines "TTSchedSrtPreempt: (PASS|FAIL)" "${QEMU_LOG}"
} > "${REQ_DIR}/05_srt_preemption.log"

{
    echo "[requirement] cpu_overhead_le_10pct_with_le_8_tasks"
    search_lines "TTSchedCpuOverhead8: (PASS|FAIL)" "${QEMU_LOG}"
    if [[ -f "${METRICS_LOG}" ]]; then
        search_lines "\\[TT_REQ\\].*cpu_overhead_le_[0-9]+_pct=(PASS|FAIL).*tasks=8" "${METRICS_LOG}"
    fi
} > "${REQ_DIR}/06_cpu_overhead_8_tasks.log"

{
    echo "[requirement] mailbox_stress_regression"
    search_lines "MailboxStressLoop: (PASS|FAIL)" "${QEMU_LOG}"
} > "${REQ_DIR}/07_mailbox_stress.log"

{
    echo "[requirement] generated_timeline_no_deadline_miss"
    search_lines "TTSchedGeneratedNoDeadlineMiss: (PASS|FAIL)" "${QEMU_LOG}"
    search_lines "TTSchedGeneratedNoDeadlineMissDiag:" "${QEMU_LOG}"
    search_lines "DEADLINE_MISS|TT_ERR_RT_DEADLINE_MISS" "${QEMU_LOG}"
} > "${REQ_DIR}/08_generated_no_deadline_miss.log"

echo "Requirement logs written: ${REQ_DIR}"
