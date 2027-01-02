#!/usr/bin/env python3
"""prettybox grep -z/--null-data record handling tests."""
from __future__ import annotations

from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent / "lib"))
import prettytest as pt  # noqa: E402


def main() -> int:
    exe = pt.app_binary("prettybox")
    if exe is None:
        print("SKIP test_prettybox_grep_zero: prettybox is not built")
        return 0
    c = pt.Checks("prettybox-grep-zero")
    with pt.temp_dir("pretty-pbgrepz-", root=pt.REPO_ROOT / ".test-tmp") as tmp:
        data = b"first line\nmatch one\nsecond\x00second record\nMORE match two\x00third no\x00"
        (tmp / "recs.bin").write_bytes(data)

        def run(*args, inp=None):
            got = pt.run([exe, "grep", *args], cwd=tmp, timeout=20, input_bytes=inp)
            return got, got.stdout

        got, out = run("match", "recs.bin")
        c.eq((got.returncode, out), (0, b"match one\nMORE match two\x00third no\x00\n"),
             "default legacy newline records treat embedded NUL bytes as raw text")
        got, out = run("-z", "match", "recs.bin")
        c.eq((got.returncode, got.stderr),
             (0, b""), "-z exit")
        c.eq(out, b"first line\nmatch one\nsecond\x00second record\nMORE match two\x00",
             "-z keeps embedded LF in records and NUL-terminates matches")
        got, out = run("--null-data", "-nz", "match", "recs.bin")
        c.eq(out, b"1:first line\nmatch one\nsecond\x002:second record\nMORE match two\x00",
             "long form and clustered -nz line numbers count NUL records")
        got, out = run("-z", "-o", "match", "recs.bin")
        c.eq(out, b"match\x00match\x00", "only matching emits each match NUL-terminated")
        got, out = run("-z", "-c", "match", "recs.bin")
        c.eq(out, b"2\n", "count counts matching NUL records")
        got, out = run("-z", "-l", "match", "recs.bin")
        c.eq(out, b"recs.bin\n", "list filename stays newline-terminated")
        got, out = run("-z", "-nA1", "match", "recs.bin")
        c.eq(out, b"1:first line\nmatch one\nsecond\x002:second record\nMORE match two\x003-third no\x00",
             "context selected and after records preserve embedded newlines")
        got, out = run("-z", "-nC1", "third", "recs.bin")
        c.eq(out, b"2-second record\nMORE match two\x003:third no\x00",
             "before context printed with NUL record termination")
        got, out = run("-z", "-n", "-e", "match", "-e", "third", "recs.bin")
        c.eq(out, b"1:first line\nmatch one\nsecond\x002:second record\nMORE match two\x003:third no\x00",
             "multiple patterns select whole NUL records")
        got, out = run("-z", "-v", "match", "recs.bin")
        c.eq(out, b"third no\x00", "invert selects nonmatching NUL record")
        got, out = run("-z", "match", inp=b"pipe match\nin\nrecord\x00other\x00")
        c.eq((got.returncode, out), (0, b"pipe match\nin\nrecord\x00"),
             "stdin NUL records preserve embedded LF")
        got, out = run("-z", "absent", "recs.bin")
        c.eq((got.returncode, out), (1, b""), "no NUL record matches exits 1")
        got, out = run("-zi", "mOrE match", "recs.bin")
        c.eq((got.returncode, out), (0, b"second record\nMORE match two\x00"),
             "case-insensitive matches complete NUL record")
    return c.report()


if __name__ == "__main__":
    raise SystemExit(main())
