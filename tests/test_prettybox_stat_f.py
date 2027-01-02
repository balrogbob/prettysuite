#!/usr/bin/env python3
"""prettybox stat -f filesystem status and format directives."""
from __future__ import annotations

from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent / "lib"))
import prettytest as pt  # noqa: E402


def main() -> int:
    exe = pt.app_binary("prettybox")
    if exe is None:
        print("SKIP test_prettybox_stat_f: prettybox is not built")
        return 0
    c = pt.Checks("prettybox-stat-f")
    with pt.temp_dir("pretty-pbstatf-", root=pt.REPO_ROOT / ".test-tmp") as tmp:
        sample = tmp / "sample.txt"
        sample.write_bytes(b"hello\n")

        def run(*args):
            return pt.run([exe, "stat", *args], cwd=tmp, timeout=20)

        got = run("-f", ".")
        out = got.stdout.decode().replace("\r\n", "\n")
        c.eq((got.returncode, got.stderr), (0, b""), "stat -f exit")
        c.ok(re.search(r'^  File: "\."\n', out) is not None, "filesystem File header")
        c.ok(re.search(r"^    ID: [0-9a-f]+ Namelen: \d+ +Type: unknown\n", out, re.M) is not None,
             "ID/Namelen/Type line")
        c.ok(re.search(r"^Block size: \d+ +Fundamental block size: \d+\n", out, re.M) is not None,
             "block sizes")
        c.ok(re.search(r"^Blocks: Total: \d+ Free: \d+ Available: \d+\n", out, re.M) is not None,
             "block counts")
        c.ok(re.search(r"^Inodes: Total: \d+ Free: \d+\n$", out, re.M) is not None,
             "inode counts")
        c.ok(out.count("\n") == 5, "filesystem default has five lines")

        spec = "%n|%i|%l|%t|%T|%b|%f|%a|%s|%S|%c|%d"
        got = run("-f", "-c", spec, ".")
        fields = got.stdout.decode().rstrip("\n").split("|")
        c.eq((got.returncode, got.stderr), (0, b""), "custom filesystem format exit")
        c.eq(len(fields), 12, "twelve format fields")
        if len(fields) == 12:
            name, fsid, namelen, typhex, typename, blocks, free, avail, bsize, frsize, files, ffree = fields
            c.eq(name, ".", "%n path")
            c.ok(re.fullmatch(r"[0-9a-f]+", fsid) is not None, "%i hex filesystem ID")
            c.ok(namelen.isdigit(), "%l name max")
            c.ok(typhex == "0" and typename == "unknown", "%t/%T portable type values")
            for label, val in [("%b blocks", blocks), ("%f free", free), ("%a avail", avail),
                               ("%s bsize", bsize), ("%S frsize", frsize),
                               ("%c files", files), ("%d ffree", ffree)]:
                c.ok(val.isdigit(), f"{label} numeric")
            c.ok(int(bsize) > 0 and int(frsize) > 0, "positive block sizes")
            c.ok(int(blocks) >= int(free), "total blocks >= free")

        got = run("--file-system", "--printf=%S\\n%T\\n", ".")
        lines = got.stdout.decode().replace("\r\n", "\n").splitlines()
        c.eq((got.returncode, len(lines)), (0, 2), "--printf filesystem exit/two lines")
        c.ok(lines and lines[0].isdigit() and lines[1] == "unknown",
             "--printf fundamental block size and type")

        got = run("-f", "-c", "%n:%b\\n", "sample.txt", ".")
        lines = got.stdout.decode().replace("\r\n", "\n").splitlines()
        c.eq((got.returncode, len(lines)), (0, 2), "multiple filesystem operands")
        c.ok(lines and lines[0].startswith("sample.txt:") and lines[1].startswith(".:"),
             "multiple operands each reported")

        got = run("-f", str(tmp / "missing"))
        c.ok(got.returncode == 1 and got.stdout == b"" and b"No such file" in got.stderr,
             "missing filesystem reports error")
        # Regular-status modes remain intact alongside the new flag.
        got = run("-c", "%n|%s", "sample.txt")
        c.eq((got.returncode, got.stdout), (0, b"sample.txt|6\n"), "stat -c file regression")
        got = run("sample.txt")
        c.ok(got.returncode == 0 and b"Size:" in got.stdout and b"File:" in got.stdout and
             b"Block size:" not in got.stdout, "default file stat unaffected")
    return c.report()


if __name__ == "__main__":
    raise SystemExit(main())
