#!/usr/bin/env python3
"""bcpretty calculator: base literals/output, bitwise ops, RPN and regressions."""
from __future__ import annotations

from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent / "lib"))
import prettytest as pt  # noqa: E402


def main() -> int:
    exe = pt.app_binary("bcpretty")
    if exe is None:
        print("SKIP test_bcpretty_engine: bcpretty is not built")
        return 0
    c = pt.Checks("bcpretty-engine")

    def ev(expr: str) -> bytes:
        got = pt.run([exe, "--eval", expr], timeout=15)
        if got.returncode != 0 or got.stderr:
            return b"ERROR:" + got.stderr
        return got.stdout

    for expr, want in [
        ("0xFF", b"255\n"), ("0X10", b"16\n"), ("0b101101", b"45\n"),
        ("0B1111", b"15\n"), ("0o17", b"15\n"), ("0O377", b"255\n"),
        ("0x10 + 0b10 + 0o7", b"25\n"),
        ("255 & 15", b"15\n"), ("0xF0 | 0x0F", b"255\n"),
        ("0xAA | 0x0F & 0xF0", b"170\n"), ("~0", b"-1\n"), ("~5", b"-6\n"),
        ("xor(12,10)", b"6\n"), ("bxor(0xF0,0xAA)", b"90\n"),
        ("1 << 8", b"256\n"), ("0x100 >> 4", b"16\n"),
        ("1 + 4 << 2", b"20\n"), ("(1 + 4) << 2", b"20\n"),
        ("!0 + !5", b"1\n"), ("!0", b"1\n"), ("!42", b"0\n"),
        ("3 ^ 4", b"81\n"), ("2 ^ 8", b"256\n"), ("-7 & 3", b"1\n"),
        ("sqrt(9) + 2^3", b"11\n"),
    ]:
        c.eq(ev(expr), want, f"--eval {expr}")

    for expr in ("1.5 & 1", "0b102", "0x", "1 << 64", "~1.2", "xor(1.5,2)"):
        got = pt.run([exe, "--eval", expr], timeout=15)
        c.ok(got.returncode == 1 and got.stdout == b"" and got.stderr.startswith(b"bcpretty:"),
             f"reject {expr}: {got.stderr[:90]!r}")

    for args, want in [
        (["--eval", "255", "--base", "16"], b"0xff\n"),
        (["--eval=255", "--base=8"], b"0o377\n"),
        (["--eval", "0xdeadbeef", "--base", "2"],
         b"0b11011110101011011011111011101111\n"),
        (["--eval", "-255", "--base", "16"], b"-0xff\n"),
        (["--eval", "0", "--base", "2"], b"0b0\n"),
        (["--eval", "35", "--base", "36"], b"z\n"),
        (["--eval", "255"], b"255\n"),
    ]:
        got = pt.run([exe, *args], timeout=15)
        c.eq((got.returncode, got.stdout, got.stderr), (0, want, b""),
             f"base output {args}")
    got = pt.run([exe, "--eval", "1.5", "--base", "16"], timeout=15)
    c.ok(got.returncode == 1 and b"needs an integer" in got.stderr, "non-integer base reject")
    got = pt.run([exe, "--eval", "30", "--base", "1"], timeout=15)
    c.eq(got.returncode, 2, "invalid base range")

    for expr, want in [
        ("3 4 +", b"7\n"), ("1 2 + 3 4 + *", b"21\n"), ("5 2 /", b"2.5\n"),
        ("0x10 2 <<", b"64\n"), ("255 15 &", b"15\n"), ("5 ~", b"-6\n"),
        ("12 10 xor", b"6\n"), ("0xF0 0xAA bxor", b"90\n"), ("9 3 neg +", b"6\n"),
        ("1 2 3 4 5 + + + +", b"15\n"), ("0o10 0b11 *", b"24\n"),
    ]:
        got = pt.run([exe, "--rpn", expr], timeout=15)
        c.eq((got.returncode, got.stdout, got.stderr), (0, want, b""), f"--rpn {expr}")
    got = pt.run([exe, "--rpn", "1 2 + 3 *", "--base", "16"], timeout=15)
    c.eq((got.returncode, got.stdout), (0, b"0x9\n"), "RPN + base output")
    for expr, needle in [("1 +", b"underflow"), ("1 2", b"left 2 values"),
                         ("", b"empty"), ("+", b"underflow at '+'")]:
        got = pt.run([exe, "--rpn", expr], timeout=15)
        c.ok(got.returncode == 1 and needle in got.stderr and got.stdout == b"",
             f"RPN error {expr!r}: {got.stderr!r}")
    conflicts = [
        (["--eval", "1", "--rpn", "1"], 2, b"choose only one"),
        (["--eval", "1+1", "--convert", "1 km"], 2, b"choose only one"),
        (["--base", "16", "--convert", "1 km"], 2, b"applies only"),
    ]
    for args, rc, needle in conflicts:
        got = pt.run([exe, *args], timeout=15)
        c.ok(got.returncode == rc and needle in got.stderr, f"CLI conflict {args}")
    for args, want in [
        (["--eval", "1/3", "--precision", "4"], b"0.3333\n"),
        (["--eval", "pi", "--precision=8"], b"3.1415927\n"),
        (["--eval", "pi", "--precision", "17"], b"3.1415926535897931\n"),
        (["--eval", "2.5", "--precision", "5"], b"2.5\n"),
        (["--eval", "1/3", "--precision", "1"], b"0.3\n"),
        (["--eval", "1/3"], b"0.333333333333\n"),
        (["--rpn", "1 3 /", "--precision", "5"], b"0.33333\n"),
        (["--rpn=2 7 *", "--precision=3"], b"14\n"),
    ]:
        got = pt.run([exe, *args], timeout=15)
        c.eq((got.returncode, got.stdout, got.stderr), (0, want, b""),
             f"decimal precision {args}")
    for args, needle in [
        (["--eval", "1", "--precision", "0"], b"1..17"),
        (["--eval", "1", "--precision=18"], b"1..17"),
        (["--eval", "1", "--precision=abc"], b"1..17"),
        (["--eval", "1", "--base", "16", "--precision", "4"], b"base-10"),
        (["--convert", "1 km", "--precision", "4"], b"applies only to Calculator"),
        (["--view", "calc", "--precision", "0", "--render", "bad.png"], b"1..17"),
    ]:
        got = pt.run([exe, *args], timeout=15)
        c.ok(got.returncode == 2 and got.stdout == b"" and needle in got.stderr,
             f"precision validation {args}: rc={got.returncode} err={got.stderr!r}")
    with pt.temp_dir("pretty-bcprec-", root=pt.REPO_ROOT / ".test-tmp") as tmp:
        def render(name, prec):
            return pt.run([exe, "--view", "calc", "--expr", "1/3", "--precision", str(prec),
                           "--width", "900", "--height", "600", "--render", name],
                          cwd=tmp, timeout=60)
        g4 = render("p4.png", 4)
        g12 = render("p12.png", 12)
        c.eq((g4.returncode, g4.stderr), (0, b""), "GUI render with precision 4 succeeds")
        c.eq((g12.returncode, g12.stderr), (0, b""), "GUI render with precision 12 succeeds")
        if g4.returncode == 0 and g12.returncode == 0:
            c.eq(pt.assert_png(tmp / "p4.png"), (900, 600), "precision 4 PNG dimensions")
            c.eq(pt.assert_png(tmp / "p12.png"), (900, 600), "precision 12 PNG dimensions")
            c.ok((tmp / "p4.png").read_bytes() != (tmp / "p12.png").read_bytes(),
                 "GUI Calculator reflects different precision values")
    return c.report()


if __name__ == "__main__":
    raise SystemExit(main())
