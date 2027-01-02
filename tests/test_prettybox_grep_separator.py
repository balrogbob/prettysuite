#!/usr/bin/env python3
"""prettybox grep context group-separator customization tests."""
from __future__ import annotations

from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent / "lib"))
import prettytest as pt  # noqa: E402


def main() -> int:
    exe = pt.app_binary("prettybox")
    if exe is None:
        print("SKIP test_prettybox_grep_separator: prettybox is not built")
        return 0
    c = pt.Checks("prettybox-grep-separator")
    with pt.temp_dir("pretty-pbgrepsep-", root=pt.REPO_ROOT / ".test-tmp") as tmp:
        (tmp / "groups.txt").write_text("zero\nhit one\na\nb\nc\nhit two\nd\n", encoding="ascii")
        (tmp / "nul.bin").write_bytes(b"hit1\nx\x00gap\x00hit2\nx\x00gap\x00")

        def run(*args):
            return pt.run([exe, "grep", *args], cwd=tmp, timeout=20)

        base = "hit one\na\nb\nc\n"
        tail = "hit two\nd\n"
        got = run("-nC1", "hit", "groups.txt")
        c.eq((got.returncode, got.stdout.decode()), (0, "1-zero\n2:hit one\n3-a\n--\n5-c\n6:hit two\n7-d\n"),
             "default -- separator unchanged")
        got = run("-nC1", "--group-separator=***", "hit", "groups.txt")
        c.eq(got.stdout.decode(), "1-zero\n2:hit one\n3-a\n***\n5-c\n6:hit two\n7-d\n",
             "custom separator replaces --")
        got = run("-nC1", "--group-separator=sep one", "hit", "groups.txt")
        c.eq(got.stdout.decode(), "1-zero\n2:hit one\n3-a\nsep one\n5-c\n6:hit two\n7-d\n",
             "separator may contain spaces")
        got = run("-nC1", "--group-separator=", "hit", "groups.txt")
        c.eq(got.stdout.decode(), "1-zero\n2:hit one\n3-a\n\n5-c\n6:hit two\n7-d\n",
             "empty separator emits blank separator line")
        got = run("-nC1", "--no-group-separator", "hit", "groups.txt")
        c.eq(got.stdout.decode(), "1-zero\n2:hit one\n3-a\n5-c\n6:hit two\n7-d\n",
             "--no-group-separator omits separator line")
        got = run("-nC1", "--group-separator=***", "--no-group-separator", "hit", "groups.txt")
        c.ok("***" not in got.stdout.decode() and got.returncode == 0,
             "--no-group-separator wins when both given")
        got = run("-nC1", "--no-group-separator", "--group-separator=***", "hit", "groups.txt")
        c.eq(got.stdout.decode(), "1-zero\n2:hit one\n3-a\n5-c\n6:hit two\n7-d\n",
             "--no-group-separator stays in effect with a custom separator")
        (tmp / "gaps.bin").write_bytes(b"hitA\x00gap1\x00gap2\x00hitB\x00")
        got = run("-z", "-n", "--group-separator=SEP", "-A1", "hit", "gaps.bin")
        c.eq(got.stdout, b"1:hitA\x002-gap1\x00SEP\x004:hitB\x00",
             "-z accepts -A and uses terminator on groups")
        got = run("--group-separator", "hit", "groups.txt")
        c.eq(got.returncode, 2, "separator requires =VALUE form")
        got = run("--no-group-separator", "-C1", "absent", "groups.txt")
        c.eq((got.returncode, got.stdout), (1, b""), "no match remains silent")
    return c.report()


if __name__ == "__main__":
    raise SystemExit(main())
