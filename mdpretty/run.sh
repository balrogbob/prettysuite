#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
# run.sh - launch mdpretty from WSL. Extra arguments are passed through.
# Examples:
#   ./run.sh                              opens the built-in welcome document
#   ./run.sh docs/demo.md                 opens the demo
#   ./run.sh --render shot.png docs/demo.md   offscreen PNG, no window needed
set -euo pipefail
cd "$(dirname "$0")"
exec ./mdpretty "$@"
