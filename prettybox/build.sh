#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
#
# build.sh - build prettybox from WSL/Linux.
#
# Usage: ./build.sh [linux|windows]
set -euo pipefail
cd "$(dirname "$0")"
APP=prettybox
TARGET=linux
PC_SRC="$(cd ../shared/prettycore/src && pwd)"
SEARCH_SRC="$(cd ../searchpretty/src && pwd)"
DIFF_SRC="$(cd ../diffpretty/src && pwd)"
SHRINK_SRC="$(cd ../shrinkpretty/src && pwd)"
for arg in "$@"; do
    case "$arg" in
        linux|windows) TARGET="$arg" ;;
        *) echo "usage: $0 [linux|windows]" >&2; exit 2 ;;
    esac
done
ANDOC="${ANDOC:-andoc}"

if [ "$TARGET" = "windows" ]; then
    if command -v "$ANDOC" >/dev/null 2>&1; then
        args=(--target=x86_64-windows-posix -O2 -std=c11 -I src -I "$SEARCH_SRC" -I "$DIFF_SRC" -I "$SHRINK_SRC" -I "$PC_SRC")
        echo "[andoc] x86_64-windows-posix -> $APP.exe"
        "$ANDOC" "${args[@]}" src/*.c "$SEARCH_SRC/search.c" "$DIFF_SRC/diff.c" "$SHRINK_SRC/archive.c" "$SHRINK_SRC/deflate.c" "$PC_SRC/pc.c" -o "$APP.exe" -lm
        echo "[ok] $APP.exe ($(stat -c%s "$APP.exe") bytes)"
        exit 0
    fi
    if command -v powershell.exe >/dev/null 2>&1; then
        powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$(wslpath -w "$PWD/build.ps1")" -Target windows
        exit 0
    fi
    if command -v pwsh >/dev/null 2>&1; then
        pwsh -NoProfile -File "$PWD/build.ps1" -Target windows
        exit 0
    fi
    echo "error: no native andoc and no PowerShell available for the Windows build" >&2
    exit 1
fi

if command -v "$ANDOC" >/dev/null 2>&1; then
    SYSROOT="${ANDOC_SYSROOT:-}"
    if [ -z "$SYSROOT" ]; then
        if [ -d "$PWD/.sysroot/usr" ]; then SYSROOT="$PWD/.sysroot"
        elif [ -d "$PWD/../.sysroot/usr" ]; then SYSROOT="$(cd "$PWD/.." && pwd)/.sysroot"; fi
    fi
    mkdir -p build
    sysroot_flag=()
    if [ -n "$SYSROOT" ]; then sysroot_flag=("--sysroot=$SYSROOT"); fi
    objs=()
    for f in src/*.c; do
        base="$(basename "$f" .c)"
        echo "[andoc] $f -> build/$base.o"
        "$ANDOC" --target=x86_64-linux-gnu -O2 -std=c11 -I src -I "$SEARCH_SRC" -I "$DIFF_SRC" -I "$SHRINK_SRC" -I "$PC_SRC" "${sysroot_flag[@]}" -c "$f" -o "build/$base.o"
        objs+=("build/$base.o")
    done
    echo "[andoc] shrinkpretty/src/archive.c -> build/archive.o"
    "$ANDOC" --target=x86_64-linux-gnu -O2 -std=c11 -I src -I "$SEARCH_SRC" -I "$DIFF_SRC" -I "$SHRINK_SRC" -I "$PC_SRC" "${sysroot_flag[@]}" -c "$SHRINK_SRC/archive.c" -o build/archive.o
    objs+=(build/archive.o)
    echo "[andoc] shrinkpretty/src/deflate.c -> build/deflate.o"
    "$ANDOC" --target=x86_64-linux-gnu -O2 -std=c11 -I src -I "$SEARCH_SRC" -I "$DIFF_SRC" -I "$SHRINK_SRC" -I "$PC_SRC" "${sysroot_flag[@]}" -c "$SHRINK_SRC/deflate.c" -o build/deflate.o
    objs+=(build/deflate.o)
    echo "[andoc] diffpretty/src/diff.c -> build/diff.o"
    "$ANDOC" --target=x86_64-linux-gnu -O2 -std=c11 -I src -I "$SEARCH_SRC" -I "$DIFF_SRC" -I "$SHRINK_SRC" -I "$PC_SRC" "${sysroot_flag[@]}" -c "$DIFF_SRC/diff.c" -o build/diff.o
    objs+=(build/diff.o)
    echo "[andoc] searchpretty/src/search.c -> build/search.o"
    "$ANDOC" --target=x86_64-linux-gnu -O2 -std=c11 -I src -I "$SEARCH_SRC" -I "$DIFF_SRC" -I "$SHRINK_SRC" -I "$PC_SRC" "${sysroot_flag[@]}" -c "$SEARCH_SRC/search.c" -o build/search.o
    objs+=(build/search.o)
    echo "[andoc] shared/prettycore/src/pc.c -> build/pc.o"
    "$ANDOC" --target=x86_64-linux-gnu -O2 -std=c11 -I src -I "$SEARCH_SRC" -I "$DIFF_SRC" -I "$SHRINK_SRC" -I "$PC_SRC" "${sysroot_flag[@]}" -c "$PC_SRC/pc.c" -o build/pc.o
    objs+=(build/pc.o)
    lib="/usr/lib/x86_64-linux-gnu"
    if [ -n "$SYSROOT" ]; then lib="$SYSROOT/usr/lib/x86_64-linux-gnu"; fi
    for f in crt1.o crti.o crtn.o libc.so.6 libm.so.6; do
        if [ ! -e "$lib/$f" ]; then
            echo "error: missing $lib/$f (run scripts/make-sysroot.sh if using the Windows AndoC)" >&2
            exit 1
        fi
    done
    echo "[andoc] linking $APP"
    "$ANDOC" --target=x86_64-linux-gnu -nostdlib -o "$APP" "$lib/crt1.o" "$lib/crti.o" "${objs[@]}" \
        "$lib/libc.so.6" "$lib/libm.so.6" "$lib/crtn.o"
    echo "[ok] $APP ($(stat -c%s "$APP") bytes)"
elif command -v powershell.exe >/dev/null 2>&1; then
    powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$(wslpath -w "$PWD/build.ps1")" -Target linux
elif command -v pwsh >/dev/null 2>&1; then
    pwsh -NoProfile -File "$PWD/build.ps1" -Target linux
else
    echo "error: no andoc on PATH and no PowerShell interop available" >&2
    exit 1
fi


