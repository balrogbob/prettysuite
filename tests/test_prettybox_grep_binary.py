#!/usr/bin/env python3
"""prettybox grep -I / --binary-files opt-in NUL-byte handling."""
from __future__ import annotations

from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent / "lib"))
import prettytest as pt  # noqa: E402


def main() -> int:
    exe = pt.app_binary("prettybox")
    if exe is None:
        print("SKIP test_prettybox_grep_binary: prettybox is not built")
        return 0
    c = pt.Checks("prettybox-grep-binary")
    with pt.temp_dir("pretty-pbgrepbin-", root=pt.REPO_ROOT / ".test-tmp") as tmp:
        (tmp / "data.bin").write_bytes(b"head\x00match here\x00tail\nsecond line\n")
        (tmp / "nomatch.bin").write_bytes(b"head\x00nothing\x00tail\n")
        (tmp / "plain.txt").write_text("match plain\nother\n", encoding="ascii")

        def run(*args):
            got = pt.run([exe, "grep", *args], cwd=tmp, timeout=20)
            return got, got.stdout.decode("utf-8", "replace").replace("\r\n", "\n")

        raw = b"head\x00match here\x00tail\n"
        got, _ = run("match", "data.bin")
        c.eq((got.returncode, got.stdout, got.stderr), (0, raw, b""),
             "default legacy raw text behavior preserved")
        got, out = run("-a", "match", "data.bin")
        c.eq((got.returncode, got.stdout), (0, raw), "-a treats binary as text")
        got, out = run("--binary-files=text", "match", "data.bin")
        c.eq((got.returncode, got.stdout), (0, raw), "--binary-files=text matches raw output")
        for arg in ("-I", "--binary-files=without-match"):
            got, out = run(arg, "match", "data.bin")
            c.eq((got.returncode, got.stdout, got.stderr), (1, b"", b""), f"{arg} skips NUL file")
            got, out = run(arg, "-c", "match", "data.bin")
            c.eq((got.returncode, got.stdout), (1, b""), f"{arg} count on skipped binary is none")
        got, out = run("-I", "match", "plain.txt")
        c.eq((got.returncode, out), (0, "match plain\n"), "-I keeps normal text files")
        got, out = run("--binary-files=binary", "match", "data.bin")
        c.eq((got.returncode, out), (0, "Binary file data.bin matches\n"),
             "--binary-files=binary reports matching filename")
        got, out = run("--binary-files=binary", "match", "data.bin", "plain.txt")
        c.eq((got.returncode, out), (0, "Binary file data.bin matches\nplain.txt:match plain\n"),
             "report mode mixed with text file")
        got, out = run("--binary-files=binary", "match", "nomatch.bin")
        c.eq((got.returncode, out), (1, ""), "binary mode no match exits 1 silently")
        got, out = run("--binary-files=binary", "-c", "match", "data.bin")
        c.eq((got.returncode, out), (0, "1\n"), "binary report fused with -c counts lines")
        got, out = run("--binary-files=binary", "-l", "match", "data.bin")
        c.eq((got.returncode, out), (0, "data.bin\n"), "binary report with -l lists file only")
        got, out = run("--binary-files=binary", "-q", "match", "data.bin")
        c.eq((got.returncode, got.stdout, got.stderr), (0, b"", b""), "-q silent success on binary")
        got, out = run("--binary-files=binary", "-n", "match", "data.bin")
        c.eq((got.returncode, out), (0, "Binary file data.bin matches\n"), "-n doesn't change report")
        got, _ = run("-nI", "match", "data.bin")
        c.eq((got.returncode, got.stdout), (1, b""), "clustered -nI skip")
        got, _ = run("--binary-files=invalid", "match", "data.bin")
        c.ok(got.returncode == 2 and got.stdout == b"" and
             b"invalid --binary-files type 'invalid'" in got.stderr, "invalid type diagnostic")
    return c.report()


if __name__ == "__main__":
    raise SystemExit(main())
