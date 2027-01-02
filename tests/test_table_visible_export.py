#!/usr/bin/env python3
"""Headless tablepretty visible-row export with filtering and numeric sorting."""
from __future__ import annotations

from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent / "lib"))
import prettytest as pt  # noqa: E402


HEADER = b"Name,Dept,Score\n"
ALICE = b"Alice,Eng,10\n"
BOB = b"bob,Sales,2\n"
CARA = b"Cara,Eng,30\n"
DAN = b"Dan,Eng,7\n"
SOURCE = HEADER + ALICE + BOB + CARA + DAN


def main() -> int:
    exe = pt.app_binary("tablepretty")
    if exe is None:
        print("SKIP test_table_visible_export: tablepretty is not built")
        return 0
    c = pt.Checks("table-visible-export")
    with pt.temp_dir("pretty-table-vis-", root=pt.REPO_ROOT / ".test-tmp") as tmp:
        src = tmp / "team.csv"
        src.write_bytes(SOURCE)

        def run(*args):
            return pt.run([exe, *args], cwd=tmp, timeout=30)

        got = run("--export-visible", "-", src)
        c.eq((got.returncode, got.stdout, got.stderr), (0, SOURCE, b""),
             "unfiltered export is the original table")
        c.ok(src.read_bytes() == SOURCE, "source CSV is unchanged")

        got = run("--export-visible", "-", "--filter", "eng", src)
        c.eq(got.stdout, HEADER + ALICE + CARA + DAN, "case-insensitive all-column filter")

        got = run("--export-visible=-", "--filter=a", "--filter-col=Name", src)
        c.eq(got.stdout, HEADER + ALICE + CARA + DAN, "scoped filter by header name")

        got = run("--export-visible", "-", "--filter", "sales", "--filter-col", "2", src)
        c.eq(got.stdout, HEADER + BOB, "scoped filter by 1-based column index")

        got = run("--export-visible", "-", "--sort", "Score", src)
        c.eq(got.stdout, HEADER + BOB + DAN + ALICE + CARA, "numeric ascending sort")

        got = run("--export-visible", "-", "--sort", "Score:desc", src)
        c.eq(got.stdout, HEADER + CARA + ALICE + DAN + BOB, "numeric descending sort")

        got = run("--export-visible", "-", "--sort", "#3", "--sort-dir", "desc", src)
        c.eq(got.stdout, HEADER + CARA + ALICE + DAN + BOB, "sort by #index with --sort-dir")

        got = run("--export-visible", "-", "--filter", "eng", "--sort", "Score:desc", src)
        c.eq(got.stdout, HEADER + CARA + ALICE + DAN, "filter then sort visible rows")

        got = run("--export-visible", "-", "--filter", "zzz", src)
        c.eq(got.stdout, HEADER, "no matches exports header only")

        out = tmp / "visible.tsv"
        got = run("--export-visible", out, "--filter", "eng", "--sort", "Score:desc", src)
        c.eq((got.returncode, got.stdout, got.stderr), (0, b"", b""),
             "file export quiet and successful")
        c.eq(out.read_bytes(), b"Name\tDept\tScore\nCara\tEng\t30\nAlice\tEng\t10\nDan\tEng\t7\n",
             "TSV extension selects tab delimiter")

        # Headerless input: only matching data rows, no synthesized header.
        nohead = tmp / "nohead.csv"
        nohead.write_bytes(b"x,1\ny,2\nx,3\n")
        got = run("--no-header", "--export-visible", "-", "--filter", "x", "--sort", "2:desc", nohead)
        c.eq(got.stdout, b"x,3\nx,1\n", "headerless filtering keeps no header row")

        bad = [
            (("--filter", "eng", src), 2, b"require --export-visible"),
            (("--sort-dir", "desc", src), 2, b"require --export-visible"),
            (("--export-visible", "-"), 2, b"needs an input table"),
            (("--export-visible", "-", "--sort", "Nope", src), 1, b"no column matches"),
            (("--export-visible", "-", "--filter-col", "99", "--filter", "eng", src), 1,
             b"is not a valid 1-based index"),
            (("--export-visible", "-", "--filter-col", "Dept", src), 1,
             b"requires a non-empty --filter"),
            (("--export-visible", "-", "--sort", "Score", "--sort-dir", "sideways", src), 1,
             b"--sort-dir must be asc or desc"),
            (("--export-visible", "-", "--sort-dir", "desc", src), 1,
             b"requires --sort COLUMN"),
            (("--export-visible", tmp / "x.csv", "--filter", "eng", tmp / "missing.csv"), 1,
             b"tablepretty:"),
        ]
        for args, rc, needle in bad:
            got = run(*args)
            c.ok(got.returncode == rc and needle in got.stderr and not got.stdout,
                 f"error {args[:3]}: rc={got.returncode} err={got.stderr[:100]!r}")
    return c.report()


if __name__ == "__main__":
    raise SystemExit(main())
