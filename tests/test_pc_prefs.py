#!/usr/bin/env python3
"""prettycore shared recent-list and settings persistence engine tests."""
from __future__ import annotations

import os
from pathlib import Path
import re
import shutil
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent / "lib"))
import prettytest as pt  # noqa: E402


def main() -> int:
    c = pt.Checks("pc-prefs-engine")
    src = pt.REPO_ROOT / "shared" / "prettycore" / "src"
    harness = pt.REPO_ROOT / "tests" / "c" / "pc_prefs_test.c"
    with pt.temp_dir("pretty-pcprefs-", root=pt.REPO_ROOT / ".test-tmp") as tmp:
        binary = tmp / ("pc_prefs_test.exe" if os.name == "nt" else "pc_prefs_test")
        if os.name == "nt":
            cc = pt.REPO_ROOT / "vendor" / "andoc" / "andoc.exe"
        else:
            gcc = shutil.which("cc") or shutil.which("gcc")
            cc = Path(gcc) if gcc else None
        if cc is None or not cc.is_file():
            print("SKIP test_pc_prefs: no C compiler available")
            return 0
        args = [cc]
        if os.name == "nt":
            args.append("--target=x86_64-windows-posix")
        args += ["-std=c11", "-O2", "-Wall", "-Wextra", "-I", src, harness,
                 src / "pc.c", "-o", binary]
        got = pt.run(args, cwd=tmp, timeout=120)
        c.eq(got.returncode, 0, f"compile pc preferences harness: {got.stderr.decode('utf-8','replace')[:900]}")
        if got.returncode != 0:
            return c.report()
        c.ok(got.stderr == b"", f"clean warnings/no diagnostics: {got.stderr.decode()[:500]}")
        env = dict(os.environ)
        env["HOME"] = str(tmp / "home")
        env["XDG_CONFIG_HOME"] = str(tmp / "config")
        env["XDG_DATA_HOME"] = str(tmp / "data")
        ran = pt.run([binary], cwd=tmp, env=env, timeout=30)
        out = ran.stdout.decode("utf-8", "replace").replace("\r\n", "\n")
        c.eq(ran.returncode, 0, f"harness exits 0: {ran.stderr.decode('utf-8','replace')[:1200]}")
        m = re.fullmatch(r"OK pc-prefs-engine: (\d+) checks\n", out)
        c.ok(m is not None and int(m.group(1)) >= 110,
             f"harness reports all checks: {out[:120]!r}")
        if m:
            c.eq(int(m.group(1)), 114, "exact preference engine check count")
        c.eq(ran.stderr, b"", f"harness no failure diagnostics: {ran.stderr.decode()[:1200]}")
        data_root = tmp / "data" / "prettysuite"
        config_root = tmp / "config" / "prettysuite"
        c.ok((data_root / "demo" / "recent.txt").is_file(), "recents stored under XDG data dir")
        c.ok((config_root / "demo" / "settings.conf").is_file(), "settings stored under XDG config dir")
        c.ok(not (tmp / "data" / "evil").exists() and not (tmp / "config" / "evil").exists(),
             "invalid app names cannot escape the app directory")
        raw_settings = (config_root / "demo" / "settings.conf").read_bytes()
        c.eq(raw_settings, b"bad key=value\n", "final malformed settings fixture written atomically")
    return c.report()


if __name__ == "__main__":
    raise SystemExit(main())
