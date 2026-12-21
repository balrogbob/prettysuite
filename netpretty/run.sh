#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
# run.sh - launch netpretty from WSL/Linux. Extra arguments are passed through;
# with no arguments it opens the Connections view using /proc.
set -euo pipefail
cd "$(dirname "$0")"
exec ./netpretty "$@"
