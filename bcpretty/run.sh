#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
# run.sh - launch bcpretty from WSL/Linux. Extra arguments are passed through;
# with no arguments it opens the Calculator at an empty expression field.
set -euo pipefail
cd "$(dirname "$0")"
exec ./bcpretty "$@"
