#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
# run.sh - launch checksumpretty from WSL/Linux. Extra arguments are passed
# through; with no arguments it opens/verifies examples/checksums.sha256.
set -euo pipefail
cd "$(dirname "$0")"
if [ "$#" -eq 0 ]; then
    set -- --check examples/checksums.sha256
fi
exec ./checksumpretty "$@"
