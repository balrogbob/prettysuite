#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
# run.sh - launch sedpretty from WSL/Linux. Extra arguments are passed through;
# with no arguments it previews examples/sample with error -> ERROR (ignore case).
set -euo pipefail
cd "$(dirname "$0")"
if [ "$#" -eq 0 ]; then
    set -- --find error --replace ERROR --ignore-case examples/sample
fi
exec ./sedpretty "$@"
