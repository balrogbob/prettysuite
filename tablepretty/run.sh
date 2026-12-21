#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
# run.sh - launch tablepretty from WSL/Linux. Extra arguments are passed
# through; with no arguments it opens examples/sample.csv in table mode.
# Use ./run.sh --sheet examples/budget.ptable for the spreadsheet face.
set -euo pipefail
cd "$(dirname "$0")"
if [ "$#" -eq 0 ]; then
    set -- examples/sample.csv
fi
exec ./tablepretty "$@"
