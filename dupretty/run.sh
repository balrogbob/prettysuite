#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
# run.sh - launch dupretty from WSL/Linux. Extra arguments are passed through;
# with no arguments it opens examples/sample in Treemap view.
set -euo pipefail
cd "$(dirname "$0")"
if [ "$#" -eq 0 ]; then
    set -- --view treemap examples/sample
fi
exec ./dupretty "$@"
