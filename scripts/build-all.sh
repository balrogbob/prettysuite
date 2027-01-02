#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Build every Pretty Suite app with its own build.sh (Linux/WSL).
set -euo pipefail

usage() {
    cat <<'EOF'
Usage: scripts/build-all.sh [OPTIONS]
Build all Pretty Suite apps with each app's build.sh.

Options:
  --target linux|windows|all   Build target(s) (default: linux)
  --apps LIST                  Comma-separated app subset (default: all 23)
  --clean                      Remove each app's build/ directory before building
  --dry-run                    Print commands only
  -h, --help                   Show this help

Examples:
  scripts/build-all.sh --target linux
  scripts/build-all.sh --target windows --apps prettybox,bcpretty
  scripts/build-all.sh --clean --dry-run
EOF
}

REPO="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
TARGET=linux
APPS=""
CLEAN=0
DRY=0
while [ $# -gt 0 ]; do
    case "$1" in
        --target) TARGET="${2:?--target requires linux, windows or all}"; shift 2 ;;
        --target=*) TARGET="${1#*=}"; shift ;;
        --apps) APPS="${2:?--apps requires a comma-separated list}"; shift 2 ;;
        --apps=*) APPS="${1#*=}"; shift ;;
        --clean) CLEAN=1; shift ;;
        --dry-run) DRY=1; shift ;;
        -h|--help) usage; exit 0 ;;
        *) echo "build-all.sh: unknown option: $1" >&2; usage >&2; exit 2 ;;
    esac
done
case "$TARGET" in linux|windows|all) ;; *) echo "build-all.sh: invalid --target: $TARGET" >&2; exit 2 ;; esac
ALL_APPS="bcpretty checksumpretty datepretty diffpretty docpretty dupretty editpretty filepretty hexpretty jsonpretty logpretty mdpretty netpretty paintpretty prettybox prettyhub searchpretty sedpretty shellpretty shrinkpretty slidepretty tablepretty toppretty"
if [ -n "$APPS" ]; then
    SELECTED="$(printf '%s' "$APPS" | tr ',' ' ')"
    for app in $SELECTED; do
        case " $ALL_APPS " in *" $app "*) ;; *) echo "build-all.sh: unknown app: $app" >&2; exit 2 ;; esac
    done
else
    SELECTED="$ALL_APPS"
fi
failed=0
count=0
case "$TARGET" in linux) TARGETS="linux" ;; windows) TARGETS="windows" ;; all) TARGETS="windows linux" ;; esac
for app in $SELECTED; do
    dir="$REPO/$app"
    if [ ! -f "$dir/build.sh" ]; then echo "skip $app: missing $dir/build.sh" >&2; failed=$((failed + 1)); continue; fi
    for t in $TARGETS; do
        if [ "$t" = "linux" ]; then targ=""; else targ="windows"; fi
        if [ "$DRY" -eq 1 ]; then
            if [ "$CLEAN" -eq 1 ]; then echo "[dry-run] rm -rf $app/build"; fi
            echo "[dry-run] (cd $app && ./build.sh${targ:+ $targ})"
            count=$((count + 1))
            continue
        fi
        echo "=== building $app ($t) ==="
        if [ "$CLEAN" -eq 1 ]; then rm -rf -- "$dir/build"; fi
        if ( cd "$dir" && if [ -n "$targ" ]; then bash ./build.sh "$targ"; else bash ./build.sh; fi ); then
            count=$((count + 1))
        else
            echo "build-all.sh: $app ($t) FAILED" >&2
            failed=$((failed + 1))
        fi
    done
done
echo "Pretty Suite build-all summary: $count succeeded, $failed failed (target $TARGET)"
if [ "$failed" -gt 0 ]; then exit 1; fi
if [ "$DRY" -eq 0 ]; then
    echo "Package with: python3 scripts/package-release.py --target linux"
fi
