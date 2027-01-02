#!/usr/bin/env python3
"""jsonpretty recursive object-key sorting: headless output, query and GUI render."""
from __future__ import annotations

from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent / "lib"))
import prettytest as pt  # noqa: E402

SOURCE = ('{"z":1,"a":{"c":3,"b":[{"y":2,"x":1},{"n":null,"m":true}]},'
          '"a":0,"B":2,"\u00e9":3,"E":4}\n')
ORIGINAL_COMPACT = ('{"z":1,"a":{"c":3,"b":[{"y":2,"x":1},{"n":null,"m":true}]},'
                    '"a":0,"B":2,"\u00e9":3,"E":4}\n')
ASC = ('{"B":2,"E":4,"a":{"b":[{"x":1,"y":2},{"m":true,"n":null}],"c":3},'
       '"a":0,"z":1,"\u00e9":3}\n')
DESC = ('{"\u00e9":3,"z":1,"a":{"c":3,"b":[{"y":2,"x":1},{"n":null,"m":true}]},'
        '"a":0,"E":4,"B":2}\n')


def main() -> int:
    exe = pt.app_binary("jsonpretty")
    if exe is None:
        print("SKIP test_json_sort: jsonpretty is not built")
        return 0
    c = pt.Checks("json-key-sort")
    with pt.temp_dir("pretty-json-sort-", root=pt.REPO_ROOT / ".test-tmp") as tmp:
        src = tmp / "sort.json"
        raw = SOURCE.encode("utf-8")
        src.write_bytes(raw)
        got = pt.run([exe, "--format", "--compact", "--sort-keys", src], cwd=tmp)
        c.eq((got.returncode, got.stdout, got.stderr),
             (0, ASC.encode("utf-8"), b""), "ascending recursive key sort")
        got = pt.run([exe, "--format", "--compact", "--sort-keys=asc", src], cwd=tmp)
        c.eq(got.stdout, ASC.encode("utf-8"), "explicit asc suffix")
        got = pt.run([exe, "--format", "--compact", "--sort-keys=desc", src], cwd=tmp)
        c.eq(got.stdout, DESC.encode("utf-8"), "descending recursive key sort")
        got = pt.run([exe, "--query", ".a", "--compact", "--sort-keys", src], cwd=tmp)
        c.eq(got.stdout,
             b'{"b":[{"x":1,"y":2},{"m":true,"n":null}],"c":3}\n',
             "query result reflects sorted nested keys")
        got = pt.run([exe, "--format", "--compact", src], cwd=tmp)
        c.eq(got.stdout, ORIGINAL_COMPACT.encode("utf-8"), "original order without flag")
        got = pt.run([exe, "--format", "--check", "--sort-keys", src], cwd=tmp)
        c.ok(got.returncode != 0, "--check still conflicts with --format/--compact")
        c.eq(src.read_bytes(), raw, "source file is read-only/unchanged")
        bad = pt.run([exe, "--sort-keys=sideways", src], cwd=tmp)
        c.ok(bad.returncode == 2 and b"--sort-keys must be asc or desc" in bad.stderr,
             "invalid sort direction rejected")
        # GUI Source render is deterministic offscreen proof the viewer state is sorted.
        r1 = pt.run([exe, "--render", "sorted.png", "--view", "source",
                     "--sort-keys=desc", src], cwd=tmp, timeout=60)
        c.eq(r1.returncode, 0, f"sorted GUI render exit: {r1.err!r}")
        c.eq(pt.assert_png(tmp / "sorted.png"), (1280, 840), "sorted render PNG")
        r2 = pt.run([exe, "--render", "sorted-transposed.png", "--view", "tree",
                     "--sort-keys=desc", src], cwd=tmp, timeout=60)
        c.eq(r2.returncode, 0, f"sorted Tree render exit: {r2.err!r}")
        c.eq(pt.assert_png(tmp / "sorted-transposed.png"), (1280, 840),
             "sorted Tree render PNG")
        r3 = pt.run([exe, "--render", "original.png", "--view", "source", src],
                    cwd=tmp, timeout=60)
        c.eq(r3.returncode, 0, "unsorted baseline render exit")
        c.ok((tmp / "sorted.png").read_bytes() != (tmp / "original.png").read_bytes(),
             "sorted and original Source renders visibly differ")
    return c.report()


if __name__ == "__main__":
    raise SystemExit(main())
