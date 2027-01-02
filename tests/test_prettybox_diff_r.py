#!/usr/bin/env python3
"""prettybox diff -r recursive directory comparison tests."""
from __future__ import annotations

from pathlib import Path
import shutil
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent / "lib"))
import prettytest as pt  # noqa: E402


def norm(data: bytes) -> str:
    return data.decode("utf-8", "replace").replace("\\", "/")


def main() -> int:
    exe = pt.app_binary("prettybox")
    if exe is None:
        print("SKIP test_prettybox_diff_r: prettybox is not built")
        return 0
    c = pt.Checks("prettybox-diff-r")
    with pt.temp_dir("pretty-pbdiff-", root=pt.REPO_ROOT / ".test-tmp") as tmp:
        a = tmp / "A"
        b = tmp / "B"
        (a / "sub").mkdir(parents=True)
        (b / "sub").mkdir(parents=True)

        def w(path: Path, data: bytes) -> None:
            path.write_bytes(data)

        w(a / "same.txt", b"same\n")
        w(b / "same.txt", b"same\n")
        w(a / "change.txt", b"one\ntwo\nthree\n")
        w(b / "change.txt", b"one\nTWO\nthree\nfour\n")
        w(a / "onlyA.txt", b"aaa\n")
        w(b / "onlyB.txt", b"bbb\n")
        w(a / "sub" / "onlyA2.txt", b"x\n")
        w(a / "sub" / "same2.txt", b"ok")
        w(b / "sub" / "same2.txt", b"ok")
        w(a / "bin.dat", b"\x00abc")
        w(b / "bin.dat", b"\x00abd")

        def run(*args):
            return pt.run([exe, "diff", *args], cwd=tmp, timeout=30)

        sa, sb = str(a), str(b)
        got = run("-r", sa, sb)
        out = norm(got.stdout)
        c.eq((got.returncode, got.stderr), (1, b""), "recursive differing exit")
        c.ok(f"Only in {norm(sa.encode())}: onlyA.txt" in out, "only-in A file")
        c.ok(f"Only in {norm(sb.encode())}: onlyB.txt" in out, "only-in B file")
        c.ok(f"Only in {norm(sa.encode())}/sub: onlyA2.txt" in out, "nested only-in")
        c.ok(f"Binary files {norm(sa.encode())}/bin.dat and {norm(sb.encode())}/bin.dat differ" in out,
             "binary recursive difference")
        c.ok("diff -r " in out and "2c2\n< two\n---\n> TWO\n3a4\n> four\n" in out,
             "normal diff hunk for changed file")
        c.ok("same.txt" not in out and "same2.txt" not in out, "identical files omitted")
        c.ok(f"Only in {norm(sa.encode())}: bin.dat" not in out, "common names not only-in")

        got = run("--recursive", sa, sb)
        c.eq((got.returncode, norm(got.stdout)), (1, out), "--recursive matches -r")

        got = run("-rq", sa, sb)
        q = norm(got.stdout)
        c.eq((got.returncode, got.stderr), (1, b""), "brief recursive exit")
        c.ok(f"Files {norm(sa.encode())}/change.txt and {norm(sb.encode())}/change.txt differ\n" in q,
             "brief changed file")
        c.ok(f"Files {norm(sa.encode())}/bin.dat and {norm(sb.encode())}/bin.dat differ\n" in q,
             "brief binary file")
        c.ok("Only in " in q and "2c2" not in q and "@@" not in q and "diff -r" not in q,
             "brief suppresses hunks/headers")

        got = run("-ru", sa, sb)
        u = norm(got.stdout)
        c.eq((got.returncode, got.stderr), (1, b""), "unified recursive exit")
        c.ok("diff -r -u " in u and f"--- {norm(sa.encode())}/change.txt\n+++ {norm(sb.encode())}/change.txt\n" in u,
             "unified recursive headers")
        c.ok("@@ -1,3 +1,4 @@\n one\n-two\n+TWO\n three\n+four\n" in u, "unified hunk")
        c.ok("Binary files " in u and "Only in " in u, "unified keeps binary/only-in reports")

        identical = tmp / "A-copy"
        shutil.copytree(a, identical)
        got = run("-r", sa, str(identical))
        c.eq((got.returncode, got.stdout, got.stderr), (0, b"", b""), "identical trees exit 0 silent")
        empty1 = tmp / "empty1"
        empty2 = tmp / "empty2"
        empty1.mkdir()
        empty2.mkdir()
        got = run("-r", str(empty1), str(empty2))
        c.eq((got.returncode, got.stdout, got.stderr), (0, b"", b""), "empty dirs equal")

        got = run(sa, sb)
        c.ok(got.returncode == 2 and b"needs -r" in got.stderr and not got.stdout,
             "directory needs -r")
        got = run("-r", sa, str(a / "same.txt"))
        c.ok(got.returncode == 2 and b"cannot compare a directory" in got.stderr,
             "directory vs file error")
        got = run("-r", str(tmp / "missing1"), str(tmp / "missing2"))
        c.eq(got.returncode, 2, "missing inputs error")
        got = run("-r", str(a / "same.txt"), str(b / "same.txt"))
        c.eq((got.returncode, got.stdout), (0, b""), "-r file identical")
        got = run("-r", str(a / "change.txt"), str(b / "change.txt"))
        c.ok(got.returncode == 1 and b"2c2" in got.stdout, "-r file differs")
    return c.report()


if __name__ == "__main__":
    raise SystemExit(main())
