#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 balrogbob
#
# make-sysroot.sh - build .sysroot/ from the running Linux system.
#
# The Windows AndoC build emits Linux ELF binaries. To compile and link against
# this machine's C library it needs the Linux headers, CRT objects and shared
# libraries in one directory tree. Run this script inside WSL (or any x86_64
# Linux) once before the first build with the Windows compiler. build.ps1
# calls it automatically if the sysroot is missing.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DEST="${1:-$ROOT/.sysroot}"
LIBDIR="$DEST/usr/lib/x86_64-linux-gnu"
INCDIR="$DEST/usr/include"

if [ "$(uname -m)" != "x86_64" ]; then
    echo "error: this sysroot is for x86_64, but this machine is $(uname -m)" >&2
    exit 1
fi
if [ ! -d /usr/include ] || [ ! -d /usr/lib/x86_64-linux-gnu ]; then
    echo "error: /usr/include or /usr/lib/x86_64-linux-gnu not found (run inside Ubuntu/WSL)" >&2
    exit 1
fi

echo "[sysroot] populating $DEST"
mkdir -p "$INCDIR" "$LIBDIR"

# Copy headers. Some Linux headers differ only by letter case (for example in
# linux/netfilter); on a case-insensitive filesystem those collide harmlessly,
# so keep the first copy and ignore the rest.
if command -v rsync >/dev/null 2>&1; then
    rsync -a --ignore-existing /usr/include/ "$INCDIR/" 2>/dev/null || true
else
    cp -rn /usr/include/. "$INCDIR/" 2>/dev/null || true
fi

# The linker inputs used by the build scripts.
for f in crt1.o crti.o crtn.o Scrt1.o libc.so.6 libm.so.6 libc_nonshared.a libgcc_s.so.1; do
    if [ -e "/usr/lib/x86_64-linux-gnu/$f" ]; then
        cp -L "/usr/lib/x86_64-linux-gnu/$f" "$LIBDIR/$f"
    fi
done

missing=""
for f in "$INCDIR/stdio.h" "$INCDIR/x86_64-linux-gnu/sys/socket.h" \
         "$LIBDIR/crt1.o" "$LIBDIR/crti.o" "$LIBDIR/crtn.o" \
         "$LIBDIR/libc.so.6" "$LIBDIR/libm.so.6"; do
    [ -e "$f" ] || missing="$missing $f"
done
if [ -n "$missing" ]; then
    echo "error: sysroot is incomplete, missing:$missing" >&2
    exit 1
fi

echo "[sysroot] done ($(du -sh "$DEST" 2>/dev/null | cut -f1))"
