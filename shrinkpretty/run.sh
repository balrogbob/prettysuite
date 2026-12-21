#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
# run.sh - launch shrinkpretty from WSL. Extra arguments are passed through.
set -euo pipefail
cd "$(dirname "$0")"
exec ./shrinkpretty "$@"
