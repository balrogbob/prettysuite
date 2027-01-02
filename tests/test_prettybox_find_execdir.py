#!/usr/bin/env python3
"""prettybox find -execdir per-directory cwd and ./basename substitution."""
from __future__ import annotations

from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent / "lib"))
import prettytest as pt  # noqa: E402

PY = sys.executable
REPORT = "import os,sys;print(os.path.basename(os.getcwd())+' :: '+'|'.join(sys.argv[1:]))"


def main() -> int:
    exe = pt.app_binary("prettybox")
    if exe is None:
        print("SKIP test_prettybox_find_execdir: prettybox is not built")
        return 0
    c = pt.Checks("prettybox-find-execdir")
    with pt.temp_dir("pretty-pbfindexecdir-", root=pt.REPO_ROOT / ".test-tmp") as tmp:
        work = tmp / "work"
        (work / "sub" / "deep").mkdir(parents=True)
        for name in ("a.txt", "sub/c.txt", "sub/deep/e.txt", "sub/d.log"):
            (work / name).write_text(name + "\n", encoding="ascii")

        def run(*args):
            got = pt.run([exe, "find", *args], cwd=work, timeout=30)
            text = got.stdout.decode("utf-8", "replace").replace("\r\n", "\n")
            return got, text

        ex = ("-execdir", PY, "-c", REPORT)
        got, out = run(".", "-name", "*.txt", *ex, "{}", ";")
        c.eq((got.returncode, got.stderr), (0, b""), "execdir exit")
        c.eq(out, "work :: ./a.txt\nsub :: ./c.txt\ndeep :: ./e.txt\n",
             "each match runs in its containing directory with ./basename")

        got, out = run(".", "-name", "*.txt", *ex, "pre-{}-post", "x{}", ";")
        c.eq(out, "work :: pre-./a.txt-post|x./a.txt\nsub :: pre-./c.txt-post|x./c.txt\n"
                  "deep :: pre-./e.txt-post|x./e.txt\n",
             "all embedded {} placeholders use the ./-prefixed basename")

        got, out = run(str(work), "-name", "c.txt", *ex, "{}", ";")
        c.eq((got.returncode, out), (0, "sub :: ./c.txt\n"), "absolute starting path")
        got, out = run("sub", "-name", "c.txt", *ex, "{}", ";")
        c.eq((got.returncode, out), (0, "sub :: ./c.txt\n"), "relative directory starting path")
        got, out = run("a.txt", *ex, "{}", ";")
        c.eq((got.returncode, out), (0, "work :: ./a.txt\n"),
             "slashless file starting point runs from .")
        got, out = run(".", "-name", "sub", *ex, "{}", ";")
        c.eq((got.returncode, out), (0, "work :: ./sub\n"),
             "matched directory itself runs from its parent with ./name")
        got, out = run(".", "-name", "deep", *ex, "{}", ";")
        c.eq((got.returncode, out), (0, "sub :: ./deep\n"),
             "nested matched directory runs from immediate parent")

        got, out = run(".", "-name", "c.txt", "-exec", PY, "-c", REPORT, "{}", ";")
        c.eq((got.returncode, out), (0, "work :: ./sub/c.txt\n"),
             "plain -exec remains in caller cwd with original relative path")

        got, out = run(".", "-name", "c.txt", *ex, "{}", ";", *ex, "{}", ";")
        c.eq((got.returncode, got.stderr, out), (0, b"", "sub :: ./c.txt\nsub :: ./c.txt\n"),
             "cwd restored between consecutive execdir actions")
        c.ok((work / "sub" / "c.txt").is_file() and (work / "a.txt").is_file(),
             "execdir changes no files")

        got, out = run(".", "-name", "a.txt", *ex, "{}", "+")
        c.ok(got.returncode == 1 and out == "" and b"-execdir ... + is not supported" in got.stderr,
             "execdir plus explicitly rejected")
        got, out = run(".", "-execdir", ";")
        c.ok(got.returncode == 1 and out == "" and b"missing command after -execdir" in got.stderr,
             "missing execdir command")
        got, out = run(".", "-execdir", PY, "-c", REPORT, "{}")
        c.ok(got.returncode == 1 and out == "" and b"missing ';' after -execdir" in got.stderr,
             "missing execdir terminator")
        got, out = run(".", "(", "-name", "a.txt", "-o", "-name", "c.txt", ")", *ex, "{}", ";")
        c.eq((got.returncode, out), (0, "work :: ./a.txt\nsub :: ./c.txt\n"),
             "grouped OR predicates feed execdir for distinct files")

        got, out = run(".", "-name", "a.txt", "-execdir", PY, "-c",
                       "import sys;sys.exit(4)", "{}", ";")
        c.eq((got.returncode, got.stdout, got.stderr), (0, b"", b""),
             "nonzero execdir child makes action false without printing, like semicolon -exec")
        got, out = run(".", "-name", "a.txt", "-execdir", "definitely-no-such-cmd", "{}", ";")
        c.ok(got.returncode == 1 and out == "" and len(got.stderr) > 0,
             "execdir spawn failure reports error and exit 1")
    return c.report()


if __name__ == "__main__":
    raise SystemExit(main())
