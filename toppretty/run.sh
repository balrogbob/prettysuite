#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
# run.sh - launch toppretty from WSL/Linux. Extra arguments are passed through;
# with no arguments it shows the real /proc process table.
set -euo pipefail
cd "$(dirname "$0")"
exec ./toppretty "$@"
