#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
# run.sh - launch prettyhub from WSL/Linux. Extra arguments are passed through;
# with no arguments the suite root is discovered from cwd/exe dir and parents.
set -euo pipefail
cd "$(dirname "$0")"
exec ./prettyhub "$@"
