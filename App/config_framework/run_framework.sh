#!/usr/bin/env bash
# FreeRTOS V202212.00
# Copyright (C) 2020 Amazon.com, Inc. or its affiliates. All Rights Reserved.
# SPDX-License-Identifier: MIT

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"
EXAMPLES_DIR="${REPO_ROOT}/App/config_framework/examples"

# Usage:
#   bash App/config_framework/run_framework.sh
#   bash App/config_framework/run_framework.sh valid_normal_alt
#   bash App/config_framework/run_framework.sh App/config_framework/examples/invalid_overlap.json
#   bash App/config_framework/run_framework.sh --list
if [[ "${1:-}" == "--list" ]]; then
  ls -1 "${EXAMPLES_DIR}"/*.json 2>/dev/null | xargs -n1 basename
  exit 0
fi

INPUT_ARG="${1:-schedule_example}"

if [[ -f "${INPUT_ARG}" ]]; then
  INPUT_PATH="${INPUT_ARG}"
elif [[ -f "${REPO_ROOT}/${INPUT_ARG}" ]]; then
  INPUT_PATH="${REPO_ROOT}/${INPUT_ARG}"
elif [[ -f "${EXAMPLES_DIR}/${INPUT_ARG}" ]]; then
  INPUT_PATH="${EXAMPLES_DIR}/${INPUT_ARG}"
elif [[ -f "${EXAMPLES_DIR}/${INPUT_ARG}.json" ]]; then
  INPUT_PATH="${EXAMPLES_DIR}/${INPUT_ARG}.json"
else
  echo "ERROR: example or input path not found: ${INPUT_ARG}" >&2
  echo "Try: bash App/config_framework/run_framework.sh --list" >&2
  exit 2
fi

OUT_DIR="${2:-${REPO_ROOT}/App/generated}"

python3 "${REPO_ROOT}/App/config_framework/generate_timeline.py" \
  --input "${INPUT_PATH}" \
  --out-dir "${OUT_DIR}"
