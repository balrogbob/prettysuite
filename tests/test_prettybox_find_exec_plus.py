#!/usr/bin/env python3
"""prettybox find -exec ... {} + batched execution tests."""
from __future__ import annotations

from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent / "lib"))
import prettytest as pt  # noqa: E402

PY = sys.executable
REPORT = "import sys;print('COUNT',len(sys.argv)-1);print('|'.join(sys.argv[1:]))"


def main() -> int:
    exe = pt.app_binary("prettybox")
    if exe is None:
        print("SKIP test_prettybox_find_exec_plus: prettybox is not built")
        return 0
    c = pt.Checks("prettybox-find-exec-plus")
    with pt.temp_dir("pretty-pbfindexec-", root=pt.REPO_ROOT / ".test-tmp") as tmp:
        (tmp / "sub").mkdir()
        for name in ("a.txt", "b.log", "sub/c.txt", "sub/d.log"):
            (tmp / name).write_text(name + "\n", encoding="ascii")

        def run(*args):
            got = pt.run([exe, "find", *args], cwd=tmp, timeout=30)
            text = got.stdout.decode("utf-8", "replace").replace("\r\n", "\n")
            return got, text

        ex = ("-exec", PY, "-c", REPORT)
        got, out = run(".", "-name", "*.txt", *ex, "{}", "+")
        c.eq((got.returncode, got.stderr), (0, b""), "basic + exit")
        c.eq(out, "COUNT 2\n./a.txt|./sub/c.txt\n", "one invocation with both matched paths")

        got, out = run(".", "-name", "*.txt", *ex, "{}", ";")
        c.eq(got.returncode, 0, "semicolon form exit")
        c.eq(out, "COUNT 1\n./a.txt\nCOUNT 1\n./sub/c.txt\n",
             "semicolon form still runs once per matched path")

        got, out = run(".", "-name", "*.never", *ex, "{}", "+")
        c.eq((got.returncode, got.stdout, got.stderr), (0, b"", b""),
             "no matches means command is never invoked")

        got, out = run(".", "-name", "*.txt", *ex, "prefix", "{}", "+")
        c.eq(out, "COUNT 3\nprefix|./a.txt|./sub/c.txt\n",
             "fixed arguments precede appended matched paths")

        got, out = run(".", "-name", "*.txt", *ex, "one", "two", "{}", "+")
        c.eq(out, "COUNT 4\none|two|./a.txt|./sub/c.txt\n",
             "multiple fixed arguments preserved before batch")

        got, out = run(".", "-type", "f", *ex, "{}", "+")
        c.eq(out, "COUNT 4\n./a.txt|./b.log|./sub/c.txt|./sub/d.log\n",
             "traversal order includes nested files and all regular types")

        got, out = run(".", "(", "-name", "*.txt", "-o", "-name", "*.log", ")", *ex, "{}", "+")
        c.eq(out, "COUNT 4\n./a.txt|./b.log|./sub/c.txt|./sub/d.log\n",
             "OR-selected paths collected in one batch")

        got, out = run(".", "-name", "a.txt", *ex, "pre-{}-post", ";")
        c.eq(out, "COUNT 1\npre-./a.txt-post\n", "semicolon embedded {} replacement intact")

        got, out = run(".", "-name", "a.txt", *ex, "{}", "tail", "+")
        c.ok(got.returncode == 1 and out == "" and
             b"'{}' as the final argument immediately before '+'" in got.stderr,
             "trailing non-placeholder before + rejected")
        got, out = run(".", "-exec", "+")
        c.ok(got.returncode == 1 and out == "" and b"requires '{}'" in got.stderr,
             "empty + command rejected")
        got, out = run(".", "-exec", PY, "-c", REPORT, "{}")
        c.ok(got.returncode == 1 and b"missing" in got.stderr,
             "missing ; or + terminator still rejected")

        got, out = run(".", "-name", "a.txt", "-exec", PY, "-c", "import sys;sys.exit(3)", "{}", "+")
        c.eq((got.returncode, got.stdout, got.stderr), (1, b"", b""),
             "nonzero batched command exit makes find exit 1")

        got, out = run(".", "-name", "a.txt", "-exec", "definitely-no-such-neobalrog-cmd", "{}", "+")
        c.ok(got.returncode == 1 and out == "" and len(got.stderr) > 0,
             "spawn failure makes find exit 1 with diagnostic")

        many = tmp / "many"
        many.mkdir()
        for i in range(150):
            (many / f"f{i:03}.txt").write_text(str(i), encoding="ascii")
        got, out = run("many", "-name", "*.txt", "-exec", PY, "-c",
                       "import sys;print(len(sys.argv)-1)", "{}", "+")
        c.eq((got.returncode, got.stderr, out), (0, b"", "150\n"),
             "150 matched paths are passed in one batch")
        got, out = run("many", "-name", "f00[0-4].txt", "-exec", PY, "-c",
                       "import sys;print('|'.join(sys.argv[1:]))", "{}", "+")
        c.eq((got.returncode, out), (0, "many/f000.txt|many/f001.txt|many/f002.txt|many/f003.txt|many/f004.txt\n"),
             "shell-expanded character class predicate and order")
    return c.report()


if __name__ == "__main__":
    raise SystemExit(main())
