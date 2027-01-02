#!/usr/bin/env python3
"""prettybox grep -m 0 / --max-count=0 selects nothing and reports accurately."""
from __future__ import annotations

from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent / "lib"))
import prettytest as pt  # noqa: E402


def main() -> int:
    exe = pt.app_binary("prettybox")
    if exe is None:
        print("SKIP test_prettybox_grep_maxzero: prettybox is not built")
        return 0
    c = pt.Checks("prettybox-grep-maxzero")
    with pt.temp_dir("pretty-pbgrepzero-", root=pt.REPO_ROOT / ".test-tmp") as tmp:
        (tmp / "a.txt").write_text("match one\nother\nmatch two\n", encoding="ascii")
        (tmp / "b.txt").write_text("match b\n", encoding="ascii")

        def run(*args, inp=None):
            return pt.run([exe, "grep", *args], cwd=tmp, timeout=20, input_bytes=inp)

        for flag in (["-m", "0"], ["-m0"], ["--max-count=0"], ["--max-count", "0"]):
            got = run(*flag, "match", "a.txt")
            c.eq((got.returncode, got.stdout, got.stderr), (1, b"", b""),
                 f"{flag} selects nothing from file")
        got = run("-m", "0", "match")
        c.eq((got.returncode, got.stdout), (1, b""), "-m0 stdin returns no match")
        got = run("-m0", "-n", "match", "a.txt")
        c.eq((got.returncode, got.stdout), (1, b""), "-m0 -n emits no line numbers")
        got = run("-m0", "-q", "match", "a.txt")
        c.eq(got.returncode, 1, "-m0 quiet exits no-match")
        got = run("-m0", "-c", "match", "a.txt")
        c.eq((got.returncode, got.stdout), (1, b"0\n"), "-m0 count reports zero")
        got = run("-m0", "-l", "match", "a.txt")
        c.eq((got.returncode, got.stdout), (1, b""), "-m0 -l prints no filename")
        got = run("-m0", "-L", "match", "a.txt", "b.txt")
        c.eq((got.returncode, got.stdout), (1, b"a.txt\nb.txt\n"),
             "-m0 -L lists files because no match is selected")
        got = run("-m0", "match", "missing.txt")
        c.eq(got.returncode, 2, "-m0 still reports missing files as errors")
        got = run("-m", "1", "match", "a.txt")
        c.eq((got.returncode, got.stdout), (0, b"match one\n"), "positive -m1 unchanged")
        got = run("-m", "-1", "match", "a.txt")
        c.ok(got.returncode == 2 and got.stdout == b"", "negative max count still rejected")
        got = run("-m", "bad", "match", "a.txt")
        c.ok(got.returncode == 2 and got.stdout == b"", "non-numeric max count rejected")
    return c.report()


if __name__ == "__main__":
    raise SystemExit(main())
