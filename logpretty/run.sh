#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
# run.sh - launch logpretty from WSL/Linux. Extra arguments are passed through;
# with no arguments it opens all of examples/sample.log.
set -euo pipefail
cd "$(dirname "$0")"
if [ "$#" -eq 0 ]; then
    set -- --all examples/sample.log
fi
exec ./logpretty "$@"
