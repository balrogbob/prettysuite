#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
# run.sh - launch searchpretty from WSL/Linux. Extra arguments are passed
# through; with no arguments it searches "parse" in *.c;*.h under examples/project.
set -euo pipefail
cd "$(dirname "$0")"
if [ "$#" -eq 0 ]; then
    set -- --query parse --files '*.c;*.h' examples/project
fi
exec ./searchpretty "$@"
