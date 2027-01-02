#!/usr/bin/env python3
"""prettybox grep --label input naming for standard input."""
from __future__ import annotations

from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent / "lib"))
import prettytest as pt  # noqa: E402


def main() -> int:
    exe = pt.app_binary("prettybox")
    if exe is None:
        print("SKIP test_prettybox_grep_label: prettybox is not built")
        return 0
    c = pt.Checks("prettybox-grep-label")
    with pt.temp_dir("pretty-pbgreplabel-", root=pt.REPO_ROOT / ".test-tmp") as tmp:
        (tmp / "file.txt").write_text("file match\n", encoding="ascii")

        def run(args, data=b"before\nmatch here\nafter\n"):
            return pt.run([exe, "grep", *args], cwd=tmp, input_bytes=data, timeout=20)

        c.eq(run(["match"]).stdout, b"match here\n", "stdin default no filename")
        c.eq(run(["-H", "match"]).stdout, b"(standard input):match here\n",
             "stdin default label with -H")
        c.eq(run(["-H", "--label=pipe.txt", "match"]).stdout, b"pipe.txt:match here\n",
             "--label= custom filename")
        c.eq(run(["-Hn", "--label", "pipe.txt", "match"]).stdout, b"pipe.txt:2:match here\n",
             "--label separate value with -n")
        c.eq(run(["-HnC1", "--label=pipe.txt", "match"]).stdout,
             b"pipe.txt-1-before\npipe.txt:2:match here\npipe.txt-3-after\n",
             "context filename separators use custom label")
        c.eq(run(["-Hc", "--label=pipe.txt", "match"]).stdout, b"pipe.txt:1\n",
             "count prefixes custom label")
        c.eq(run(["-Hl", "--label=pipe.txt", "match"]).stdout, b"pipe.txt\n",
             "list matches prints custom label")
        c.eq(run(["-Ho", "--label=pipe.txt", "match"]).stdout, b"pipe.txt:match\n",
             "only-matching prefixes custom label")
        c.eq(run(["-H", "--label=pipe.bin", "--binary-files=binary", "match"],
                 b"x\x00match\x00\n").stdout, b"Binary file pipe.bin matches\n",
             "binary summary uses custom label")
        c.eq(run(["-H", "--label=", "match"]).stdout, b":match here\n",
             "empty label prints empty prefix")
        c.eq(run(["--label=ignored.txt", "match", "file.txt"]).stdout, b"file match\n",
             "label ignored for disk files")
        c.eq(run(["-H", "--label=pipe.txt", "absent"]).returncode, 1, "no match status")
        got = run(["--label"])
        c.ok(got.returncode == 2 and got.stdout == b"" and b"needs an argument" in got.stderr,
             "missing --label argument diagnostic")
    return c.report()


if __name__ == "__main__":
    raise SystemExit(main())
