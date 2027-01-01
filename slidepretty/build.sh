#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
#
# build.sh - build slidepretty from WSL/Linux.
#
# Usage: ./build.sh [linux|windows] [--console]
set -euo pipefail
cd "$(dirname "$0")"
APP=slidepretty
TARGET=linux
CONSOLE=0
SHARED_ROOT="$(cd ../shared/prettyui && pwd)"
SHARED_SRC="$SHARED_ROOT/src"
SHARED_TP="$SHARED_ROOT/third_party"
PC_SRC="$(cd ../shared/prettycore/src && pwd)"
MD_SRC="$(cd ../mdpretty/src && pwd)"
DOC_SRC="$(cd ../docpretty/src && pwd)"
SHRINK_SRC="$(cd ../shrinkpretty/src && pwd)"
for arg in "$@"; do
    case "$arg" in
        linux|windows) TARGET="$arg" ;;
        --console) CONSOLE=1 ;;
        *) echo "usage: $0 [linux|windows] [--console]" >&2; exit 2 ;;
    esac
done
ANDOC="${ANDOC:-andoc}"
SHARED_SOURCES=("$SHARED_SRC/font.c" "$SHARED_SRC/gfx.c" "$SHARED_SRC/x11.c" "$SHARED_SRC/pui.c" "$SHARED_SRC/pui_modal.c")

if [ "$TARGET" = "windows" ]; then
    if command -v "$ANDOC" >/dev/null 2>&1; then
        args=(--target=x86_64-windows-posix -O2 -std=c11 -I src -I "$DOC_SRC" -I "$MD_SRC" -I "$SHRINK_SRC" -I "$SHARED_SRC" -I "$SHARED_TP" -I "$PC_SRC")
        if [ "$CONSOLE" -eq 0 ]; then args+=(-mwindows); fi
        args+=(src/*.c "$DOC_SRC/doc.c" "$MD_SRC/md.c" "$MD_SRC/layout.c" "$SHRINK_SRC/archive.c" "$SHRINK_SRC/deflate.c" "${SHARED_SOURCES[@]}" "$PC_SRC/pc.c" -o "$APP.exe" -lm)
        echo "[andoc] x86_64-windows-posix -> $APP.exe"
        "$ANDOC" "${args[@]}"
        echo "[ok] $APP.exe ($(stat -c%s "$APP.exe") bytes)"
        exit 0
    fi
    if command -v powershell.exe >/dev/null 2>&1; then
        ps_args=(-NoProfile -ExecutionPolicy Bypass -File "$(wslpath -w "$PWD/build.ps1")" -Target windows)
        if [ "$CONSOLE" -eq 1 ]; then ps_args+=(-Console); fi
        powershell.exe "${ps_args[@]}"
        exit 0
    fi
    if command -v pwsh >/dev/null 2>&1; then
        ps_args=(-NoProfile -File "$PWD/build.ps1" -Target windows)
        if [ "$CONSOLE" -eq 1 ]; then ps_args+=(-Console); fi
        pwsh "${ps_args[@]}"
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
    if [ -n "$SYSROOT" ]; then
        sysroot_flag=("--sysroot=$SYSROOT")
    fi
    units=(deck app draw pptx pptx_import)
    shared_units=(font gfx x11 pui pui_modal)
    objs=()
    for u in "${units[@]}"; do
        echo "[andoc] src/$u.c -> build/$u.o"
        "$ANDOC" --target=x86_64-linux-gnu -O2 -std=c11 -I src -I "$DOC_SRC" -I "$MD_SRC" -I "$SHRINK_SRC" -I "$SHARED_SRC" -I "$SHARED_TP" -I "$PC_SRC" "${sysroot_flag[@]}" -c "src/$u.c" -o "build/$u.o"
        objs+=("build/$u.o")
    done
    echo "[andoc] shrinkpretty/src/archive.c -> build/archive.o"
    "$ANDOC" --target=x86_64-linux-gnu -O2 -std=c11 -I src -I "$DOC_SRC" -I "$MD_SRC" -I "$SHRINK_SRC" -I "$SHARED_SRC" -I "$SHARED_TP" -I "$PC_SRC" "${sysroot_flag[@]}" -c "$SHRINK_SRC/archive.c" -o build/archive.o
    objs+=(build/archive.o)
    echo "[andoc] shrinkpretty/src/deflate.c -> build/deflate.o"
    "$ANDOC" --target=x86_64-linux-gnu -O2 -std=c11 -I src -I "$DOC_SRC" -I "$MD_SRC" -I "$SHRINK_SRC" -I "$SHARED_SRC" -I "$SHARED_TP" -I "$PC_SRC" "${sysroot_flag[@]}" -c "$SHRINK_SRC/deflate.c" -o build/deflate.o
    objs+=(build/deflate.o)
    echo "[andoc] docpretty/src/doc.c -> build/doc.o"; "$ANDOC" --target=x86_64-linux-gnu -O2 -std=c11 -I src -I "$DOC_SRC" -I "$MD_SRC" -I "$SHRINK_SRC" -I "$SHARED_SRC" -I "$SHARED_TP" -I "$PC_SRC" "${sysroot_flag[@]}" -c "$DOC_SRC/doc.c" -o build/doc.o; objs+=(build/doc.o); echo "[andoc] mdpretty/src/md.c -> build/md.o"; "$ANDOC" --target=x86_64-linux-gnu -O2 -std=c11 -I src -I "$DOC_SRC" -I "$MD_SRC" -I "$SHRINK_SRC" -I "$SHARED_SRC" -I "$SHARED_TP" -I "$PC_SRC" "${sysroot_flag[@]}" -c "$MD_SRC/md.c" -o build/md.o; objs+=(build/md.o); echo "[andoc] mdpretty/src/layout.c -> build/layout.o"; "$ANDOC" --target=x86_64-linux-gnu -O2 -std=c11 -I src -I "$DOC_SRC" -I "$MD_SRC" -I "$SHRINK_SRC" -I "$SHARED_SRC" -I "$SHARED_TP" -I "$PC_SRC" "${sysroot_flag[@]}" -c "$MD_SRC/layout.c" -o build/layout.o; objs+=(build/layout.o)
    echo "[andoc] shared/prettycore/src/pc.c -> build/pc.o"
    "$ANDOC" --target=x86_64-linux-gnu -O2 -std=c11 -I src -I "$DOC_SRC" -I "$MD_SRC" -I "$SHRINK_SRC" -I "$SHARED_SRC" -I "$SHARED_TP" -I "$PC_SRC" "${sysroot_flag[@]}" -c "$PC_SRC/pc.c" -o build/pc.o
    objs+=(build/pc.o)
    for u in "${shared_units[@]}"; do
        echo "[andoc] shared/prettyui/src/$u.c -> build/$u.o"
        "$ANDOC" --target=x86_64-linux-gnu -O2 -std=c11 -I src -I "$DOC_SRC" -I "$MD_SRC" -I "$SHRINK_SRC" -I "$SHARED_SRC" -I "$SHARED_TP" -I "$PC_SRC" "${sysroot_flag[@]}" -c "$SHARED_SRC/$u.c" -o "build/$u.o"
        objs+=("build/$u.o")
    done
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




