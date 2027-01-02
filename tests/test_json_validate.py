#!/usr/bin/env python3
"""jsonpretty strict UTF-8 validation option (raw string values and keys)."""
from __future__ import annotations

from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent / "lib"))
import prettytest as pt  # noqa: E402


def main() -> int:
    exe = pt.app_binary("jsonpretty")
    if exe is None:
        print("SKIP test_json_validate: jsonpretty is not built")
        return 0
    c = pt.Checks("json-validate-utf8")
    with pt.temp_dir("pretty-json-utf8-", root=pt.REPO_ROOT / ".test-tmp") as tmp:
        valid_docs = [
            b'{"ascii":"hello"}',
            b'{"escaped":"\\u00e9 \\ud83d\\ude00"}',
            '{"raw":"é ☃ 😀"}'.encode("utf-8"),
            '{"kéy":"vàl"}'.encode("utf-8"),
            b'{"nul":"a\\u0000b"}',
            b'{"empty":""}',
            b'["\x7f","\xc2\x80","\xdf\xbf","\xe0\xa0\x80","\xed\x9f\xbf","\xee\x80\x80","\xf0\x90\x80\x80","\xf4\x8f\xbf\xbf"]',
        ]
        for i, raw in enumerate(valid_docs):
            f = tmp / f"valid{i}.json"
            f.write_bytes(raw)
            got = pt.run([exe, "--format", "--compact", "--validate-utf8", f], cwd=tmp)
            c.ok(got.returncode == 0 and got.stderr == b"" and got.stdout.endswith(b"\n"),
                 f"valid UTF-8 case {i}: {got.stderr!r}")
        invalid_values = [
            (b'{"x":"\xff"}', "lone FF"),
            (b'{"x":"\x80"}', "lone continuation"),
            (b'{"x":"\xc0\xaf"}', "overlong slash"),
            (b'{"x":"\xe0\x80\xaf"}', "overlong NUL"),
            (b'{"x":"\xed\xa0\x80"}', "UTF-8 surrogate"),
            (b'{"x":"\xf4\x90\x80\x80"}', "above U+10FFFF"),
            (b'{"x":"\xf5\x80\x80\x80"}', "bad lead F5"),
            (b'{"x":"\xe2\x82"}', "truncated 3-byte"),
            (b'{"x":"\xe2\x82A"}', "bad continuation"),
            (b'{"x":"ok\xc3\xa9\xfe"}', "bad after valid"),
            (b'{"\xff":"value"}', "invalid raw key"),
            (b'{"ok":"a","bad":"\xef\xbb"}', "nested late invalid"),
        ]
        for i, (raw, label) in enumerate(invalid_values):
            f = tmp / f"invalid{i}.json"
            f.write_bytes(raw)
            got = pt.run([exe, "--format", "--compact", "--validate-utf8", f], cwd=tmp)
            c.ok(got.returncode == 1 and got.stdout == b"" and
                 b"invalid UTF-8 in JSON string or object key" in got.stderr,
                 f"reject {label}: rc={got.returncode} out={got.stdout!r} err={got.stderr!r}")
            # Default stays permissive for raw bytes (documented legacy behavior).
            got = pt.run([exe, "--format", "--compact", f], cwd=tmp)
            c.ok(got.returncode == 0, f"without flag remains permissive: {label}")
            # --check validates without stdout.
            got = pt.run([exe, "--check", "--validate-utf8", f], cwd=tmp)
            c.ok(got.returncode == 1 and got.stdout == b"" and b"invalid UTF-8" in got.stderr,
                 f"--check rejects {label}")
        # Syntax errors still report their own parse diagnostics.
        broken = tmp / "broken.json"
        broken.write_bytes(b'{"x":"unterminated}')
        got = pt.run([exe, "--check", "--validate-utf8", broken], cwd=tmp)
        c.ok(got.returncode == 1 and b"invalid UTF-8" not in got.stderr,
             "JSON syntax errors are reported before UTF-8 validation")
        # GUI startup with --validate-utf8 refuses an invalid file cleanly.
        bad = tmp / "bad-gui.json"
        bad.write_bytes(b'{"x":"\xff"}')
        got = pt.run([exe, "--validate-utf8", "--render", "bad-gui.png", bad], cwd=tmp, timeout=60)
        c.eq(got.returncode, 0, f"GUI error-state render exit: {got.err!r}")
        c.eq(pt.assert_png(tmp / "bad-gui.png"), (1280, 840), "GUI invalid-UTF8 error state PNG")
        got = pt.run([exe, "--validate-utf8", "--render", "good.png",
                      tmp / "valid2.json"], cwd=tmp, timeout=60)
        c.eq(got.returncode, 0, f"GUI valid UTF8 render exit: {got.err!r}")
        c.ok((tmp / "bad-gui.png").read_bytes() != (tmp / "good.png").read_bytes(),
             "invalid GUI state visibly differs from valid document")
    return c.report()


if __name__ == "__main__":
    raise SystemExit(main())
