#!/usr/bin/env python3
"""prettybox grep context options (-A/-B/-C, long forms, grouping, max-count)."""
from __future__ import annotations

from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent / "lib"))
import prettytest as pt  # noqa: E402

TEXT = (
    "1 before\n"
    "2 MATCH first\n"
    "3 between\n"
    "4 MATCH second\n"
    "5 after\n"
    "6 gap\n"
    "7 gap\n"
    "8 MATCH third\n"
    "9 after\n"
    "10 tail\n"
)


def main() -> int:
    exe = pt.app_binary("prettybox")
    if exe is None:
        print("SKIP test_prettybox_grep_context: prettybox is not built")
        return 0
    c = pt.Checks("prettybox-grep-context")
    with pt.temp_dir("pretty-pbgrepctx-", root=pt.REPO_ROOT / ".test-tmp") as tmp:
        (tmp / "a.txt").write_text(TEXT, encoding="ascii", newline="\n")
        (tmp / "b.txt").write_text("b0\nb1 MATCH b\nb2\n", encoding="ascii", newline="\n")

        def run(*args, rc=None):
            got = pt.run([exe, "grep", *args], cwd=tmp, timeout=20)
            out = got.stdout.decode("utf-8", "replace").replace("\r\n", "\n")
            if rc is not None:
                c.eq(got.returncode, rc, f"exit {args}")
            return got, out

        _, out = run("MATCH", "a.txt", rc=0)
        c.eq(out, "2 MATCH first\n4 MATCH second\n8 MATCH third\n", "baseline no context")
        _, out = run("-nA1", "MATCH", "a.txt", rc=0)
        c.eq(out, "2:2 MATCH first\n3-3 between\n4:4 MATCH second\n5-5 after\n--\n"
                  "8:8 MATCH third\n9-9 after\n", "-A1 includes after, separator, merged groups")
        _, out = run("-n", "-B2", "MATCH", "a.txt", rc=0)
        c.eq(out, "1-1 before\n2:2 MATCH first\n3-3 between\n4:4 MATCH second\n--\n"
                  "6-6 gap\n7-7 gap\n8:8 MATCH third\n",
             "-B2 before lines, skips already printed selected line")
        _, out = run("-nC1", "MATCH", "a.txt", rc=0)
        c.eq(out, "1-1 before\n2:2 MATCH first\n3-3 between\n4:4 MATCH second\n5-5 after\n--\n"
                  "7-7 gap\n8:8 MATCH third\n9-9 after\n", "-C1 both sides and group separator")
        _, out = run("--after-context=1", "--before-context=1", "MATCH", "a.txt", rc=0)
        c.eq(out, "1 before\n2 MATCH first\n3 between\n4 MATCH second\n5 after\n--\n"
                  "7 gap\n8 MATCH third\n9 after\n", "long context forms without line numbers")
        # -H forces the filename prefix even for one file; context uses '-' separators.
        got, out = run("-HnC1", "MATCH", "a.txt", rc=0)
        c.eq(out, "a.txt-1-1 before\na.txt:2:2 MATCH first\na.txt-3-3 between\n"
                  "a.txt:4:4 MATCH second\na.txt-5-5 after\n--\n"
                  "a.txt-7-7 gap\na.txt:8:8 MATCH third\na.txt-9-9 after\n",
             "filename + line number prefix for context and selected")
        got, out = run("-H", "-A1", "MATCH", "a.txt", rc=0)
        c.eq(out, "a.txt:2 MATCH first\na.txt-3 between\na.txt:4 MATCH second\n"
                  "a.txt-5 after\n--\na.txt:8 MATCH third\na.txt-9 after\n",
             "filename-only prefix for context and selected")
        # Multiple operands automatically show filenames, independently per file.
        got, out = run("-C0", "-n", "MATCH", "a.txt", "b.txt", rc=0)
        c.eq(out, "a.txt:2:2 MATCH first\na.txt:4:4 MATCH second\na.txt:8:8 MATCH third\n"
                  "b.txt:2:b1 MATCH b\n", "multiple files with zero context keep prior format")
        got, out = run("-nA1", "MATCH", "b.txt", rc=0)
        c.eq(out, "2:b1 MATCH b\n3-b2\n", "after context at EOF")
        _, out = run("-n", "-C1", "b1", "b.txt", rc=0)
        c.eq(out, "1-b0\n2:b1 MATCH b\n3-b2\n", "both sides within small file")
        # Legacy numeric context and explicit zero behave like GNU options.
        got, out = run("-n", "-1", "MATCH", "a.txt", rc=0)
        _, expect = run("-nC1", "MATCH", "a.txt", rc=0)
        c.eq(out, expect, "legacy -NUM context equals -C N")
        got, out = run("-n", "--context", "MATCH", "a.txt", rc=0)
        c.ok(got.returncode == 0 and out.startswith("1-1 before\n2:2 MATCH first\n3-3 between\n")
             and "8:8 MATCH third\n9-9 after\n10-10 tail\n" in out,
             "--context without value defaults to three")

        # Max count still emits trailing context for the accepted selected line.
        got, out = run("-n", "-m1", "-A2", "MATCH", "a.txt", rc=0)
        c.eq(out, "2:2 MATCH first\n3-3 between\n4-4 MATCH second\n",
             "-m1 -A2 prints only trailing after context, even a matching line")
        got, out = run("-n", "-m1", "-B2", "MATCH", "a.txt", rc=0)
        c.eq(out, "1-1 before\n2:2 MATCH first\n", "-m1 -B2 before context only")
        got, out = run("-n", "-m2", "-A3", "MATCH", "a.txt", rc=0)
        c.eq(out, "2:2 MATCH first\n3-3 between\n4:4 MATCH second\n5-5 after\n6-6 gap\n7-7 gap\n",
             "-m2 includes selected second then trailing after lines")

        # Context is intentionally ignored by summary/alternate output modes.
        _, out = run("-n", "-A2", "-c", "MATCH", "a.txt", rc=0)
        c.eq(out, "3\n", "-c ignores context")
        _, out = run("-n", "-A2", "-l", "MATCH", "a.txt", rc=0)
        c.eq(out, "a.txt\n", "-l ignores context")
        got, out = run("-n", "-A2", "-q", "MATCH", "a.txt", rc=0)
        c.eq(out, "", "-q ignores context and prints nothing")
        _, out = run("-n", "-A2", "-o", "MATCH", "a.txt", rc=0)
        c.eq(out, "2:MATCH\n4:MATCH\n8:MATCH\n", "-o keeps only matches without context lines")
        got, out = run("-n", "-A2", "NO_SUCH", "a.txt", rc=1)
        c.eq(out, "", "no matches with context emits nothing and exits 1")

        # Malformed or negative context lengths are diagnosed.
        for bad in (["-A", "bad"], ["-B", "-1"], ["-C"], ["--after-context=x"],
                    ["--before-context=1000001"], ["--context=abc"]):
            got, out = run(*bad, "MATCH", "a.txt")
            c.ok(got.returncode == 2 and out == "" and len(got.stderr) > 0,
                 f"reject context arguments {bad}: rc={got.returncode} err={got.stderr!r}")
    return c.report()


if __name__ == "__main__":
    raise SystemExit(main())
