#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
#
# build.sh - build mdpretty from WSL/Linux.
#
# Uses a native `andoc` on PATH when available. Otherwise it falls back to the
# bundled Windows AndoC by calling build.ps1 through PowerShell interop.
# A native andoc uses the host C library by default; if .sysroot/ exists (or
# ANDOC_SYSROOT is set) it is passed to AndoC instead, which is what the
# Windows andoc.exe needs when invoked from WSL.
set -euo pipefail
cd "$(dirname "$0")"

if command -v andoc >/dev/null 2>&1; then
    ANDOC="${ANDOC:-andoc}"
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
    units=(md font gfx layout x11 app)
    objs=()
    for u in "${units[@]}"; do
        echo "[andoc] $u.c -> build/$u.o"
        "$ANDOC" -O2 -std=c11 -I src "${sysroot_flag[@]}" -c "src/$u.c" -o "build/$u.o"
        objs+=("build/$u.o")
    done
    lib=""
    if [ -n "$SYSROOT" ]; then lib="$SYSROOT/usr/lib/x86_64-linux-gnu"; else lib="/usr/lib/x86_64-linux-gnu"; fi
    for f in crt1.o crti.o crtn.o libc.so.6 libm.so.6; do
        if [ ! -e "$lib/$f" ]; then
            echo "error: missing $lib/$f (run scripts/make-sysroot.sh if using the Windows AndoC)" >&2
            exit 1
        fi
    done
    echo "[andoc] linking mdpretty"
    "$ANDOC" -nostdlib -o mdpretty "$lib/crt1.o" "$lib/crti.o" "${objs[@]}" \
        "$lib/libc.so.6" "$lib/libm.so.6" "$lib/crtn.o"
    echo "[ok] mdpretty ($(stat -c%s mdpretty) bytes)"
elif command -v powershell.exe >/dev/null 2>&1; then
    powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$(wslpath -w "$PWD/build.ps1")"
elif command -v pwsh >/dev/null 2>&1; then
    pwsh -NoProfile -File "$PWD/build.ps1"
else
    echo "error: no andoc on PATH and no PowerShell interop available" >&2
    echo "       install AndoC (https://github.com/balrogbob/AndoC) or run build.ps1 from Windows" >&2
    exit 1
fi
