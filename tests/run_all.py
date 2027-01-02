#!/usr/bin/env python3
"""Run prettysuite's shared headless test modules.

Usage: python tests/run_all.py [--list] [module ...]
Exit 0 only when every selected module succeeds (SKIP counts as success).
"""
from __future__ import annotations

from pathlib import Path
import subprocess
import sys
import time

HERE = Path(__file__).resolve().parent


def discover() -> list[Path]:
    return sorted(p for p in HERE.glob("test_*.py") if p.is_file())


def main(argv: list[str]) -> int:
    args = argv[1:]
    if "--list" in args:
        for p in discover():
            print(p.name)
        return 0
    modules = discover()
    if args:
        wanted = set(args)
        modules = [p for p in modules if p.name in wanted or p.stem in wanted]
        missing = wanted - {p.name for p in modules} - {p.stem for p in modules}
        if missing:
            print("unknown test module(s): " + ", ".join(sorted(missing)), file=sys.stderr)
            return 2
    failed: list[str] = []
    started = time.monotonic()
    for p in modules:
        t0 = time.monotonic()
        proc = subprocess.run([sys.executable, str(p)], cwd=str(HERE.parent))
        dt = time.monotonic() - t0
        if proc.returncode != 0:
            failed.append(p.name)
        print(f"[{dt:6.2f}s] {p.name}: {'PASS' if proc.returncode == 0 else 'FAIL'}")
    print(f"test-all: {len(modules) - len(failed)}/{len(modules)} modules passed "
          f"in {time.monotonic() - started:.2f}s")
    if failed:
        print("failed: " + ", ".join(failed), file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
