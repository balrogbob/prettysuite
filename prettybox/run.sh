#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
# run.sh - run the Linux prettybox binary with the given arguments.
set -euo pipefail
cd "$(dirname "$0")"
exec ./prettybox "$@"
