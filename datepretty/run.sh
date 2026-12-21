#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
# run.sh - launch datepretty from WSL/Linux. Extra arguments are passed through;
# with no arguments it opens the calendar at today's UTC date.
set -euo pipefail
cd "$(dirname "$0")"
exec ./datepretty "$@"
