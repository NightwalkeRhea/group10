#!/usr/bin/env bash
# FreeRTOS V202212.00
# Copyright (C) 2020 Amazon.com, Inc. or its affiliates. All Rights Reserved.
# SPDX-License-Identifier: MIT

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"

INPUT_PATH="${1:-${REPO_ROOT}/App/config_framework/schedule_example.json}"
OUT_DIR="${2:-${REPO_ROOT}/App/generated}"

python3 "${REPO_ROOT}/App/config_framework/generate_timeline.py" \
  --input "${INPUT_PATH}" \
  --out-dir "${OUT_DIR}"
