#!/usr/bin/env python3
"""Headless xlsx-to-csv CLI integration tests (built native Windows app)."""
from __future__ import annotations

from pathlib import Path
import os
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent / "lib"))
import prettytest as pt  # noqa: E402


def main() -> int:
    exe = pt.app_binary("tablepretty")
    if exe is None or os.name != "nt":
        print("SKIP test_cli_xlsx: needs the built native Windows tablepretty.exe")
        return 0
    c = pt.Checks("xlsx-to-csv")
    sample = pt.REPO_ROOT / "tablepretty" / "examples" / "sample.xlsx"
    c.ok(sample.is_file(), "sample workbook exists")
    with pt.temp_dir("pretty-xlsx-") as tmp:
        got = pt.run([exe, "--xlsx-to-csv", sample], timeout=30)
        expected = (b"Item,Qty,Unit,Total,Due\n"
                    b"Design,2,45.5,91,2026-01-15\n"
                    b"Hosting,12,9.99,119.88,2026-02-01\n"
                    b"Total,,,210.88,\nApproved,TRUE,,,\n")
        c.eq(got.returncode, 0, "stdout conversion rc")
        c.eq(got.stdout, expected, "active sheet recalculated CSV")
        c.eq(got.stderr, b"", "stdout conversion stderr")

        out = tmp / "budget.csv"
        got = pt.run([exe, "--xlsx-to-csv", sample, out], timeout=30)
        c.eq(got.returncode, 0, "file conversion rc")
        c.eq(got.stdout, b"", "file conversion quiet stdout")
        c.ok(out.is_file() and out.read_bytes() == expected, "file equals stdout CSV")

        got = pt.run([exe, "--xlsx-to-csv", sample], timeout=30)
        c.ok(got.stdout == expected, "stdout reproducible")

        got = pt.run([exe, "--xlsx-to-csv", sample, "--list-sheets"], timeout=30)
        c.eq((got.returncode, got.stdout), (0, b"Budget\nNotes\n"), "list sheets")

        got = pt.run([exe, "--xlsx-to-csv", sample, "--sheet-name", "Notes"], timeout=30)
        c.eq(got.returncode, 0, "named Notes rc")
        c.ok(b'"Edit values, formulas or formats, then Save As .xlsx"' in got.stdout,
             "Notes CSV quotes embedded comma")
        c.ok(b"A & <B> escapes are preserved\n" in got.stdout, "Notes XML unescape")

        got = pt.run([exe, "--xlsx-to-csv", sample, "--sheet-index", "2"], timeout=30)
        c.ok(got.returncode == 0 and
             got.stdout.startswith(b"Sample workbook for tablepretty\n") and
             b'"Edit values, formulas or formats, then Save As .xlsx"' in got.stdout,
             "sheet-index selects Notes")

        got = pt.run([exe, "--xlsx-to-csv", sample, "--delimiter", "tab"], timeout=30)
        c.ok(got.returncode == 0 and
             got.stdout.startswith(b"Item\tQty\tUnit\tTotal\tDue\nDesign\t2\t") and
             b"Hosting\t12\t9.99\t119.88\t2026-02-01" in got.stdout,
             "tab delimiter uses real tabs")

        out2 = tmp / "notes.tsv"
        got = pt.run([exe, "--xlsx-to-csv=" + str(out2), sample,
                      "--delimiter=tab"], timeout=30)
        c.eq(got.returncode, 0, "option=value file rc")
        c.eq(got.stdout, b"", "option=value file is quiet")
        c.ok(out2.is_file() and out2.read_bytes().startswith(b"Item\tQty\tUnit\t"),
             "option=value output is tab-delimited")

        got = pt.run([exe, sample, "--xlsx-to-csv", "-"], timeout=30)
        c.eq((got.returncode, got.stdout), (0, expected), "input-first form")

        bad_cases = [
            (["--xlsx-to-csv"], 2, b"needs an input"),
            (["--xlsx-to-csv", pt.REPO_ROOT / "README.md"], 2, b"expects an .xlsx"),
            (["--xlsx-to-csv", sample, tmp / "x.csv", "--sheet-name", "Nope"], 1,
             b"no worksheet named 'Nope'"),
            (["--xlsx-to-csv", sample, "--sheet-index", "9"], 2, b"between 1 and 2"),
            (["--xlsx-to-csv", sample, tmp / "x.csv", "--sheet-name", "Budget",
              "--sheet-index", "1"], 2, b"either --sheet-name or --sheet-index"),
            (["--xlsx-to-csv", sample, tmp / "x.csv", "--bogus"], 2, b"unknown option"),
        ]
        for args, rc, needle in bad_cases:
            got = pt.run([exe, *args], timeout=30)
            c.ok(got.returncode == rc and needle in got.stderr and not got.stdout,
                 f"error {args[-2:]}: rc={got.returncode} stderr={got.stderr[:100]!r}")

        corrupt = tmp / "corrupt.xlsx"
        corrupt.write_bytes(b"not a zip workbook")
        got = pt.run([exe, "--xlsx-to-csv", corrupt, tmp / "out.csv"], timeout=30)
        c.ok(got.returncode == 1 and got.stderr.startswith(b"tablepretty:") and
             not (tmp / "out.csv").exists(), "corrupt xlsx rejected without output")
    return c.report()


if __name__ == "__main__":
    raise SystemExit(main())
