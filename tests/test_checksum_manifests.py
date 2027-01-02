#!/usr/bin/env python3
"""checksumpretty manifest round-trips, including GNU escaped filenames."""
from __future__ import annotations

from pathlib import Path
import hashlib
import os
import shutil
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent / "lib"))
import prettytest as pt  # noqa: E402


def digest(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def main() -> int:
    exe = pt.app_binary("checksumpretty")
    if exe is None:
        print("SKIP test_checksum_manifests: checksumpretty is not built")
        return 0
    c = pt.Checks("checksum-manifests")
    with pt.temp_dir("pretty-chk-", root=pt.REPO_ROOT / ".test-tmp") as tmp:
        if os.name != "nt":
            # Names requiring GNU coreutils escaping: backslash, newline, CR.
            files = {
                "plain.txt": b"plain\n",
                "back\\slash.txt": b"back\n",
                "new\nline.txt": b"newline\n",
                "car\rriage.txt": b"cr\n",
            }
            names = []
            for idx, (name, data) in enumerate(files.items()):
                (tmp / name).write_bytes(data)
                names.append(name)
            manifest = tmp / "ours.sha256"
            got = pt.run([exe, "--write-manifest", manifest, *names], cwd=tmp, timeout=30)
            c.eq(got.returncode, 0, f"write escaped manifest {got.err!r}")
            c.eq(got.stdout, manifest.read_bytes(), "printed manifest equals file")
            expected = b"".join(
                (b"\\" if any(ch in name for ch in "\\\n\r") else b"") +
                digest(data).encode() + b"  " +
                name.replace("\\", "\\\\").replace("\n", "\\n").replace("\r", "\\r").encode() +
                b"\n" for name, data in files.items())
            c.eq(manifest.read_bytes(), expected, "GNU escaped bytes")
            got = pt.run([exe, "--verify-manifest", manifest], cwd=tmp, timeout=30)
            c.eq(got.returncode, 0, f"verify escaped manifest {got.err!r}")
            c.eq(got.stdout.count(b": OK\n"), len(files), "every escaped entry verified")
            # A manifest written directly in GNU format with escapes also loads.
            gnu = tmp / "gnu.sha256"
            gnu.write_bytes(expected)
            got = pt.run([exe, "--verify-manifest", gnu], cwd=tmp, timeout=30)
            c.eq(got.returncode, 0, "GNU-written style manifest verifies")
            (tmp / "back\\slash.txt").write_bytes(b"tampered\n")
            got = pt.run([exe, "--verify-manifest", gnu], cwd=tmp, timeout=30)
            c.ok(got.returncode != 0 and b"back\\slash.txt: FAILED" in got.stdout,
                 "tampering escaped-backslash file is detected")
            bad = tmp / "bad-escape.sha256"
            bad.write_bytes(b"\\" + b"0" * 64 + b"  bad\\qname\n")
            got = pt.run([exe, "--verify-manifest", bad], cwd=tmp, timeout=30)
            c.ok(got.returncode != 0 and b"invalid escape '\\q'" in got.stderr,
                 "invalid escape diagnosed")
            # Folder walk discovers leading/trailing-whitespace and newline names.
            sub = tmp / "weirddir"
            sub.mkdir()
            weird = {
                "end\n": b"trailing newline\n",
                " leading and trailing ": b"spaces\n",
                "with\\backslash": b"nested slash\n",
            }
            for name, data in weird.items():
                (sub / name).write_bytes(data)
            recur = tmp / "recur.sha256"
            got = pt.run([exe, "--write-manifest", recur, "weirddir"], cwd=tmp, timeout=30)
            c.eq(got.returncode, 0, f"recursive escaped manifest {got.err!r}")
            raw = recur.read_bytes()
            c.ok(b"weirddir/end\\n\n" in raw and b"\\" + digest(weird["end\n"]).encode() + b"  weirddir/end" in raw,
                 "trailing-newline filename encoded, not split")
            c.ok(b"weirddir/with\\\\backslash\n" in raw, "nested backslash escaped")
            c.ok(b"weirddir/ leading and trailing \n" in raw, "spaces preserved unescaped")
            got = pt.run([exe, "--verify-manifest", recur], cwd=tmp, timeout=30)
            c.eq(got.returncode, 0, f"recursive escaped names verify {got.stdout!r}")
            c.eq(got.stdout.count(b": OK\n"), 3, "three unusual names re-verified")
            # Native engine unit test for incremental-verify cache invalidation.
            cc = shutil.which("cc") or shutil.which("gcc")
            if cc:
                with pt.temp_dir("pretty-chk-engine-") as eng:
                    binary = eng / "chk_reuse_test"
                    got = pt.run([cc, "-std=c11", "-O2", "-Wall", "-Wextra",
                                  "-Wno-unused-result",
                                  "-I" + str(pt.REPO_ROOT / "checksumpretty" / "src"),
                                  "-I" + str(pt.REPO_ROOT / "shared" / "prettycore" / "src"),
                                  str(pt.REPO_ROOT / "tests" / "c" / "chk_reuse_test.c"),
                                  str(pt.REPO_ROOT / "checksumpretty" / "src" / "chk.c"),
                                  str(pt.REPO_ROOT / "checksumpretty" / "src" / "hash.c"),
                                  str(pt.REPO_ROOT / "shared" / "prettycore" / "src" / "pc.c"),
                                  "-o", binary], timeout=60)
                    c.eq(got.returncode, 0, f"compile reuse engine test: {got.err[:300]}")
                    if got.returncode == 0:
                        ran = pt.run([binary], timeout=30)
                        c.eq(ran.returncode, 0, f"reuse engine test exits 0: {ran.err!r}")
                        c.eq(ran.stdout, b"OK checksum-reuse-engine: 38 checks\n",
                             "reuse engine covers 38 assertions")
            else:
                print("SKIP reuse engine C unit: no C compiler on host")
        else:
            # Windows forbids newline/backslash in names: normal round trip.
            (tmp / "a.txt").write_bytes(b"alpha\n")
            (tmp / "sub").mkdir()
            (tmp / "sub" / "b.bin").write_bytes(b"\x00\x01beta")
            manifest = tmp / "win.sha256"
            got = pt.run([exe, "--write-manifest", manifest, "a.txt", "sub"],
                         cwd=tmp, timeout=30)
            c.eq(got.returncode, 0, f"native write manifest {got.err!r}")
            c.eq(got.stdout, manifest.read_bytes(), "native printed==saved")
            got = pt.run([exe, "--verify-manifest", manifest], cwd=tmp, timeout=30)
            c.eq(got.returncode, 0, f"native verify {got.err!r}")
            c.eq(got.stdout.count(b": OK\n"), 2, "native two entries OK")
            (tmp / "sub" / "b.bin").write_bytes(b"changed")
            got = pt.run([exe, "--verify-manifest", manifest], cwd=tmp, timeout=30)
            c.ok(got.returncode != 0 and b"FAILED" in got.stdout, "native tamper detected")
            # Escape decoding is platform-independent: escaped backslashes are
            # accepted as Windows separators after decoding.
            (tmp / "sub" / "b.bin").write_bytes(b"\x00\x01beta")
            esc = tmp / "escaped.sha256"
            esc.write_bytes(b"\\" + digest(b"\x00\x01beta").encode() + b"  sub\\\\b.bin\n")
            got = pt.run([exe, "--verify-manifest", esc], cwd=tmp, timeout=30)
            c.eq(got.returncode, 0, f"native escaped-separator manifest loads {got.err!r}")
    return c.report()


if __name__ == "__main__":
    raise SystemExit(main())
