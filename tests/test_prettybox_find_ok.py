#!/usr/bin/env python3
"""prettybox find -ok interactive command confirmation tests."""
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
        print("SKIP test_prettybox_find_ok: prettybox is not built")
        return 0
    c = pt.Checks("prettybox-find-ok")
    with pt.temp_dir("pretty-pbfindok-", root=pt.REPO_ROOT / ".test-tmp") as tmp:
        work = tmp / "work"
        (work / "sub").mkdir(parents=True)
        for name in ("a.txt", "b.txt", "sub/c.txt"):
            (work / name).write_text(name, encoding="ascii")

        def run(args, answers=b""):
            got = pt.run([exe, "find", *args], cwd=work, input_bytes=answers, timeout=30)
            out = got.stdout.decode("utf-8", "replace").replace("\r\n", "\n")
            err = got.stderr.decode("utf-8", "replace").replace("\r\n", "\n")
            return got, out, err

        cmd = ("-ok", PY, "-c", REPORT, "{}", ";")
        got, out, err = run((".", "-name", "*.txt", *cmd), b"y\nn\ny\n")
        c.eq((got.returncode, out), (0, "work :: ./a.txt\nwork :: ./sub/c.txt\n"),
             "only confirmed matches execute in caller cwd")
        lines = err.splitlines()
        c.eq(len(lines), 3, "-ok prompts once for every candidate")
        c.ok(all(line.endswith("?...") for line in lines), "prompts end with ?...")
        c.ok("./a.txt ?..." in lines[0] and "./b.txt ?..." in lines[1] and "./sub/c.txt ?..." in lines[2],
             "prompts show substituted path")

        got, out, err = run((".", "-name", "*.txt", *cmd), b"Y\nyes\nyellow\n")
        c.eq((got.returncode, out), (0, "work :: ./a.txt\nwork :: ./b.txt\nwork :: ./sub/c.txt\n"),
             "Y/yes/yellow answers accept; -ok keeps caller cwd for nested path")
        got, out, err = run((".", "-name", "*.txt", *cmd), b"n\nno\n y\n")
        c.eq((got.returncode, out), (0, ""), "negative or leading-space answers decline")
        c.eq(len(err.splitlines()), 3, "declined prompts still shown")
        got, out, err = run((".", "-name", "*.txt", *cmd), b"y\n")
        c.eq((got.returncode, out), (0, "work :: ./a.txt\n"), "EOF declines remaining candidates")
        c.eq(len(err.splitlines()), 3, "remaining candidate prompts printed at EOF")

        got, out, err = run((".", "-name", "a.txt", "-ok", PY, "-c", REPORT,
                             "pre-{}-post", "x{}", ";"), b"y\n")
        c.eq((got.returncode, out), (0, "work :: pre-./a.txt-post|x./a.txt\n"),
             "embedded placeholders replaced in prompt and command")
        c.ok("pre-./a.txt-post" in err and "x./a.txt ?..." in err,
             "prompt reflects all replacements")

        got, out, err = run((".", "-name", "a.txt", "-ok", PY, "-c", REPORT, "{}", "+"), b"y\n")
        c.ok(got.returncode == 1 and out == "" and b"-ok ... + is not supported" in got.stderr,
             "-ok plus rejected")
        got, out, err = run((".", "-ok", ";"))
        c.ok(got.returncode == 1 and out == "" and b"missing command after -ok" in got.stderr,
             "missing -ok command")
        got, out, err = run((".", "-ok", PY, "-c", REPORT, "{}"))
        c.ok(got.returncode == 1 and out == "" and b"missing ';' after -ok" in got.stderr,
             "missing -ok terminator")
        okdir = ("-okdir", PY, "-c", REPORT, "{}", ";")
        got, out, err = run((".", "-name", "c.txt", *okdir), b"y\n")
        c.eq((got.returncode, out), (0, "sub :: ./c.txt\n"),
             "-okdir accepted prompt runs from containing directory with ./basename")
        c.ok(err.endswith("./c.txt ?...\n") and "sub/c.txt ?..." not in err,
             "-okdir prompt displays per-directory ./basename argument")
        got, out, err = run((".", "-name", "*.txt", *okdir), b"y\nn\ny\n")
        c.eq((got.returncode, out), (0, "work :: ./a.txt\nsub :: ./c.txt\n"),
             "-okdir selective execution across root/sub directories")
        c.eq(len(err.splitlines()), 3, "-okdir prompts each candidate once")
        got, out, err = run((".", "-name", "*.txt", *okdir), b"n\ny\nn\n")
        c.eq((got.returncode, out), (0, "work :: ./b.txt\n"), "-okdir declines selected entries")
        got, out, err = run((".", "-name", "a.txt", "-okdir", PY, "-c", REPORT, "{}", "+"), b"y\n")
        c.ok(got.returncode == 1 and out == "" and b"-okdir ... + is not supported" in got.stderr,
             "-okdir plus rejected")
        got, out, err = run((".", "-okdir", ";"))
        c.ok(got.returncode == 1 and b"missing command after -okdir" in got.stderr,
             "missing -okdir command")
        got, out, err = run((".", "-okdir", PY, "-c", REPORT, "{}"))
        c.ok(got.returncode == 1 and b"missing ';' after -okdir" in got.stderr,
             "missing -okdir terminator")

        got, out, err = run((".", "-name", "a.txt", "-ok", PY, "-c", "import sys;sys.exit(4)", "{}", ";"), b"y\n")
        c.ok(got.returncode == 0 and out == "" and err.endswith(" ?...\n") and "./a.txt" in err,
             "accepted nonzero child makes -ok false quietly (only prompt on stderr)")
        got, out, err = run((".", "-name", "a.txt", "-ok", "definitely-no-such-cmd", "{}", ";"), b"y\n")
        c.ok(got.returncode == 1 and out == "" and len(got.stderr) > 0,
             "accepted spawn failure reports error and exit 1")
    return c.report()


if __name__ == "__main__":
    raise SystemExit(main())
