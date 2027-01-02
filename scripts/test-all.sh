#!/bin/sh
# Run prettysuite's shared headless tests (fixtures use Python 3 stdlib only).
set -eu
repo=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
if [ -n "${PRETTY_TEST_PYTHON:-}" ]; then
    py=$PRETTY_TEST_PYTHON
elif command -v python3 >/dev/null 2>&1; then
    py=python3
else
    py=python
fi
exec "$py" "$repo/tests/run_all.py" "$@"
