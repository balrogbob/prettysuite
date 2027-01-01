#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
gcc -std=c11 -O2 -I src -I ../searchpretty/src -I ../shared/prettycore/src src/shell.c src/exec.c ../searchpretty/src/search.c ../shared/prettycore/src/pc.c -lm -o shellpretty