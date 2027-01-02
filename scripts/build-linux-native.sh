#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Build all Pretty Suite Linux executables with the host C compiler.
#
# This is the Linux CI / Debian build path. The Windows-native AndoC binary
# cannot run on a Linux runner, so this script uses gcc (or $CC) and the
# system libc/libm directly. The resulting ELF binaries are the same programs;
# only the compiler differs from the optional AndoC cross-build.
set -euo pipefail

usage() {
    cat <<'EOF'
Usage: scripts/build-linux-native.sh [--apps LIST] [--jobs N] [--help]

Build all 23 Pretty Suite utilities and desktop apps for Linux x86_64 with
$CC (default: gcc). Output binaries are written beside each app's build.sh.

Options:
  --apps LIST   Comma-separated subset (default: all 23 apps)
  --jobs N      Accepted for CI compatibility; builds are sequential
  -h, --help    Show this help
EOF
}

REPO="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
APPS="bcpretty checksumpretty datepretty diffpretty docpretty dupretty editpretty filepretty hexpretty jsonpretty logpretty mdpretty netpretty paintpretty prettybox prettyhub searchpretty sedpretty shrinkpretty slidepretty tablepretty toppretty shellpretty"
SELECTED=""
JOBS=1
while [ $# -gt 0 ]; do
    case "$1" in
        --apps) SELECTED="${2:?--apps requires a comma-separated list}"; shift 2 ;;
        --apps=*) SELECTED="${1#*=}"; shift ;;
        --jobs) JOBS="${2:?--jobs requires a number}"; shift 2 ;;
        --jobs=*) JOBS="${1#*=}"; shift ;;
        -h|--help) usage; exit 0 ;;
        *) echo "build-linux-native.sh: unknown option: $1" >&2; usage >&2; exit 2 ;;
    esac
done
CC="${CC:-gcc}"
command -v "$CC" >/dev/null 2>&1 || { echo "build-linux-native.sh: compiler not found: $CC" >&2; exit 1; }

if [ -n "$SELECTED" ]; then
    APPS="$(printf '%s' "$SELECTED" | tr ',' ' ')"
    for app in $APPS; do
        case " bcpretty checksumpretty datepretty diffpretty docpretty dupretty editpretty filepretty hexpretty jsonpretty logpretty mdpretty netpretty paintpretty prettybox prettyhub searchpretty sedpretty shrinkpretty slidepretty tablepretty toppretty shellpretty " in
            *" $app "*) ;;
            *) echo "build-linux-native.sh: unknown app: $app" >&2; exit 2 ;;
        esac
    done
fi

build_app() {
    local app="$1"
    local out="$REPO/$app/$app"
    local -a sources=() shared=() cross=() includes=()
    includes+=(
        -I"$REPO/$app/src"
        -I"$REPO/shared/prettyui/src"
        -I"$REPO/shared/prettyui/third_party"
        -I"$REPO/shared/prettycore/src"
        -I"$REPO/mdpretty/src"
        -I"$REPO/docpretty/src"
        -I"$REPO/shrinkpretty/src"
        -I"$REPO/searchpretty/src"
        -I"$REPO/diffpretty/src"
    )
    echo "=== building $app (linux-native, $CC) ==="
    case "$app" in
        mdpretty|editpretty|shrinkpretty)
            shared=(font gfx x11)
            ;;
        prettybox)
            sources=("$REPO/prettybox/src/"*.c)
            cross=(
                "$REPO/searchpretty/src/search.c"
                "$REPO/diffpretty/src/diff.c"
                "$REPO/shrinkpretty/src/archive.c"
                "$REPO/shrinkpretty/src/deflate.c"
                "$REPO/shared/prettycore/src/pc.c"
            )
            ;;
        shellpretty)
            sources=("$REPO/shellpretty/src/shell.c" "$REPO/shellpretty/src/exec.c")
            cross=(
                "$REPO/searchpretty/src/search.c"
                "$REPO/shared/prettycore/src/pc.c"
            )
            ;;
        docpretty)
            shared=(font gfx x11 pui pui_modal)
            cross=(
                "$REPO/shared/prettycore/src/pc.c"
                "$REPO/mdpretty/src/md.c"
                "$REPO/mdpretty/src/layout.c"
                "$REPO/shrinkpretty/src/archive.c"
                "$REPO/shrinkpretty/src/deflate.c"
            )
            ;;
        slidepretty)
            shared=(font gfx x11 pui pui_modal)
            cross=(
                "$REPO/shared/prettycore/src/pc.c"
                "$REPO/mdpretty/src/md.c"
                "$REPO/mdpretty/src/layout.c"
                "$REPO/docpretty/src/doc.c"
                "$REPO/shrinkpretty/src/archive.c"
                "$REPO/shrinkpretty/src/deflate.c"
            )
            ;;
        tablepretty)
            shared=(font gfx x11 pui pui_modal)
            cross=(
                "$REPO/shared/prettycore/src/pc.c"
                "$REPO/shrinkpretty/src/archive.c"
                "$REPO/shrinkpretty/src/deflate.c"
            )
            ;;
        *)
            shared=(font gfx x11 pui pui_modal)
            cross=("$REPO/shared/prettycore/src/pc.c")
            ;;
    esac
    if [ "${#sources[@]}" -eq 0 ]; then
        sources=("$REPO/$app/src/"*.c)
    fi
    local u
    for u in "${shared[@]}"; do
        sources+=("$REPO/shared/prettyui/src/$u.c")
    done
    sources+=("${cross[@]}")
    # Every file must exist, so a stale source list fails loudly in CI.
    local f
    for f in "${sources[@]}"; do
        [ -f "$f" ] || { echo "build-linux-native.sh: missing source $f" >&2; return 1; }
    done
    "$CC" -O2 -std=c11 -Wall -Wno-unused-function "${includes[@]}" "${sources[@]}" -lm -o "$out"
    [ -x "$out" ] || { echo "build-linux-native.sh: $app did not produce an executable" >&2; return 1; }
    echo "[ok] $app ($(stat -c%s "$out") bytes)"
}

failed=0
count=0
for app in $APPS; do
    if build_app "$app"; then
        count=$((count + 1))
    else
        echo "build-linux-native.sh: $app FAILED" >&2
        failed=$((failed + 1))
    fi
done
echo "Pretty Suite linux-native build summary: $count succeeded, $failed failed (jobs requested: $JOBS)"
[ "$failed" -eq 0 ]
