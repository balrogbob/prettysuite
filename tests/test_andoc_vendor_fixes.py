#!/usr/bin/env python3
"""Regression checks for AndoC issue #32 in the vendored Windows compiler/runtime."""
from __future__ import annotations

from pathlib import Path
import os
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent / "lib"))
import prettytest as pt  # noqa: E402

TRYLOCK_C = r'''
#include <pthread.h>
#include <stdio.h>
static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
static pthread_rwlock_t r = PTHREAD_RWLOCK_INITIALIZER;
static void *w(void *k) {
    (void)k;
    printf("%d %d %d\n", pthread_mutex_trylock(&m),
           pthread_rwlock_trywrlock(&r), pthread_rwlock_tryrdlock(&r));
    return 0;
}
int main(void) {
    pthread_t t;
    pthread_mutex_lock(&m);
    pthread_rwlock_wrlock(&r);
    pthread_create(&t, 0, w, 0);
    pthread_join(t, 0);
    return 0;
}
'''

RUNTIME_CPP = r'''
#include <iostream>
#include <random>
#include <new>
struct alignas(64) B { char c; };
int main() {
    B *p = new B[2];
    p[0].c = 'x'; p[1].c = 'y';
    delete[] p;
    std::random_device rd;
    unsigned a = rd(), b = rd();
    std::cout << "aligned-delete-ok random=" << ((a != 0 || b != 0) ? 1 : 0) << "\n";
    return 0;
}
'''


def main() -> int:
    if os.name != "nt":
        print("SKIP test_andoc_vendor_fixes: runs the vendored Windows .exe compilers natively")
        return 0
    vendor = pt.REPO_ROOT / "vendor" / "andoc"
    cc = vendor / "andoc.exe"
    cxx = vendor / "andoc++.exe"
    if not cc.is_file() or not cxx.is_file():
        print("SKIP test_andoc_vendor_fixes: vendored compiler binaries are absent")
        return 0
    c = pt.Checks("andoc-vendor-fixes")
    c.ok(cc.read_bytes() == cxx.read_bytes(), "andoc.exe and andoc++.exe are the same driver")
    with pt.temp_dir("pretty-andoc32-", root=pt.REPO_ROOT / ".test-tmp") as tmp:
        src_c = tmp / "trylock.c"
        src_c.write_text(TRYLOCK_C, encoding="ascii")
        exe_c = tmp / "trylock.exe"
        got = pt.run([cc, "--target=x86_64-windows-posix", "-O2", "-std=c11", src_c,
                      "-o", exe_c, "-lm"], cwd=tmp, timeout=60)
        c.eq((got.returncode, got.stderr), (0, b""), f"compile trylock C: {got.err!r}")
        if exe_c.exists():
            ran = pt.run([exe_c], cwd=tmp, timeout=15)
            c.eq((ran.returncode, ran.stdout.decode().strip()), (0, "16 16 16"),
                 "held mutex/rwlock try-locks all return EBUSY")

        src_cpp = tmp / "runtime_fixes.cpp"
        src_cpp.write_text(RUNTIME_CPP, encoding="ascii")
        exe_cpp = tmp / "runtime_fixes.exe"
        got = pt.run([cxx, "--target=x86_64-windows-posix", "-O2", "-std=c++17", src_cpp,
                      "-o", exe_cpp], cwd=tmp, timeout=90)
        c.eq((got.returncode, got.stderr), (0, b""), f"compile runtime fixes C++: {got.err!r}")
        if exe_cpp.exists():
            ran = pt.run([exe_cpp], cwd=tmp, timeout=15)
            c.eq(ran.returncode, 0, f"aligned delete[]/random_device program exits 0: {ran.err!r}")
            c.eq(ran.stdout.decode().strip(), "aligned-delete-ok random=1",
                 "aligned array delete frees heap and random_device returns entropy")
    return c.report()


if __name__ == "__main__":
    raise SystemExit(main())
