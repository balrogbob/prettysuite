#!/usr/bin/env python3
"""prettybox xargs -p / --interactive confirmation tests."""
from __future__ import annotations

from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent / "lib"))
import prettytest as pt  # noqa: E402

PY = sys.executable
REPORT = "import sys;print('RUN:'+'|'.join(sys.argv[1:]))"


def main() -> int:
    exe = pt.app_binary("prettybox")
    if exe is None:
        print("SKIP test_prettybox_xargs_interactive: prettybox is not built")
        return 0
    c = pt.Checks("prettybox-xargs-interactive")
    with pt.temp_dir("pretty-pbxargsp-", root=pt.REPO_ROOT / ".test-tmp") as tmp:
        (tmp / "items.txt").write_text("one two three\nfour five\n", encoding="ascii")
        (tmp / "empty.txt").write_text("", encoding="ascii")

        def run(args, answers=b""):
            got = pt.run([exe, "xargs", *args], cwd=tmp, timeout=30, input_bytes=answers)
            out = got.stdout.decode("utf-8", "replace").replace("\r\n", "\n")
            err = got.stderr.decode("utf-8", "replace").replace("\r\n", "\n")
            return got, out, err

        got, out, err = run(["-p", "-n", "2", "-a", "items.txt", PY, "-c", REPORT, "{}"], b"y\nn\nY\n")
        c.eq((got.returncode, out), (0, "RUN:{}|one|two\nRUN:{}|five\n"),
             "batch -p runs only accepted command lines")
        lines = err.splitlines()
        c.eq(len(lines), 3, "one prompt per batch")
        c.ok(all(line.endswith("?...") for line in lines), "prompts end with ?...")
        c.ok("one two" in lines[0] and "three four" in lines[1] and lines[2].endswith("five ?..."),
             "prompts show exact command and batch arguments")

        got, out, err = run(["-p", "-a", "items.txt"], b"y\n")
        c.eq((got.returncode, out, err), (0, "one two three four five\n",
                                          "echo one two three four five ?...\n"),
             "default echo command prompts and runs on EOF-free answer")
        got, out, err = run(["-p", "-a", "items.txt"], b"n\n")
        c.eq((got.returncode, out), (0, ""), "declining default echo suppresses output")
        c.eq(err, "echo one two three four five ?...\n", "declined prompt still shown")

        got, out, err = run(["--interactive", "-a", "items.txt"], b"yes\n")
        c.eq((got.returncode, out), (0, "one two three four five\n"),
             "--interactive long alias accepts yes")
        got, out, err = run(["-p", "-a", "items.txt"], b"no\n")
        c.eq((got.returncode, out), (0, ""), "no answer declines")

        got, out, err = run(["-p", "-n", "1", "-a", "items.txt"], b"y\nY\nn\nyellow\nno\n")
        c.eq((got.returncode, out), (0, "one\ntwo\nfour\n"),
             "per-item default echo accepts y/Y/yes-style words")
        c.eq(len(err.splitlines()), 5, "one prompt per requested item")

        got, out, err = run(["-p", "-n", "1", "-a", "items.txt"], b"y\n")
        c.eq((got.returncode, out), (0, "one\n"), "answer EOF declines all remaining commands")
        c.eq(len(err.splitlines()), 5, "remaining prompts still consumed at EOF")

        got, out, err = run(["-p", "-I", "{}", "-a", "items.txt", PY, "-c", REPORT, "line={}"],
                            b" y\nY\n")
        c.eq((got.returncode, out), (0, "RUN:line=four five\n"),
             "-I prompts with replaced line arguments; leading-space answer is declined")
        c.eq(len(err.splitlines()), 2, "-I prompts once per input line")
        c.ok("line=four five ?..." in err and "line=one two three ?..." in err,
             "-I prompt displays replacement")

        got, out, err = run(["-p", "-r", "-a", "empty.txt", PY, "-c", REPORT, "{}"], b"y\n")
        c.eq((got.returncode, out, err), (0, "", ""), "-r empty input never prompts or runs")
        got, out, err = run(["-p", "-a", "empty.txt", PY, "-c", REPORT], b"y\n")
        c.eq((got.returncode, out), (0, "RUN:\n"), "explicit command with empty input still prompts/runs")
        c.eq(len(err.splitlines()), 1, "one prompt for empty-input explicit command")

        got, out, err = run(["-p", "-a", "empty.txt"], b"y\n")
        c.eq((got.returncode, out, err), (0, "\n", "echo ?...\n"), "empty default echo confirms newline")
        got, out, err = run(["-p", "-a", "empty.txt"], b"n\n")
        c.eq((got.returncode, out, err), (0, "", "echo ?...\n"), "empty default echo declined")

        got, out, err = run(["-p", "-P", "4", "-n", "1", "-a", "items.txt", PY, "-c", REPORT, "{}"],
                            b"y\nY\nn\n")
        c.eq((got.returncode, out), (0, "RUN:{}|one\nRUN:{}|two\n"),
             "-p forces serial execution even when -P is supplied")
        c.eq(len(err.splitlines()), 5, "all five prompts printed serially")

        got, out, err = run(["-p", "-a", "items.txt", "-n", "1", PY, "-c",
                             "import sys;sys.exit(3)", "{}"], b"y\nn\n")
        c.eq((got.returncode, out), (123, ""), "accepted failing child reports xargs status 123")
        c.ok(out == "" and len(err.splitlines()) == 5,
             "failing child status retained; remaining items still prompted and skipped")
    return c.report()


if __name__ == "__main__":
    raise SystemExit(main())
