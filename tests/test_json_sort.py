#!/usr/bin/env python3
"""jsonpretty recursive object-key sorting: headless output, query and GUI render."""
from __future__ import annotations

from pathlib import Path
import os
import sys
import time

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
        if os.name != "nt" and os.environ.get("DISPLAY"):
            try:
                from x11_driver import X11Driver
                proc = pt.popen([exe, "--width", "1000", "--height", "700",
                                 "--view", "tree", src], cwd=exe.parent,
                                env=pt.synthetic_env())
                try:
                    with X11Driver() as x:
                        win = x.find_window("jsonpretty", timeout=10)
                        c.eq(x.geometry(win), (1000, 700), "interactive tree window")

                        def shot(name):
                            p = tmp / name
                            x.screenshot_png(win, p)
                            time.sleep(0.18)
                            return p.read_bytes()

                        initial = shot("tree-initial.png")
                        x.key(win, "e", ctrl=True, wait=0.35)
                        expanded = shot("tree-expanded.png")
                        x.key(win, "e", ctrl=True, shift=True, wait=0.35)
                        collapsed = shot("tree-collapsed.png")
                        x.key(win, "c", ctrl=True, shift=True, wait=0.35)
                        copied = shot("tree-copied.png")
                        c.ok(initial != expanded, "Ctrl+E expands all nested nodes")
                        c.ok(expanded != collapsed, "Ctrl+Shift+E collapses tree to root")
                        c.ok(collapsed != copied,
                             "Ctrl+Shift+C whole-document copy changes status")
                        c.eq(pt.assert_png(tmp / "tree-collapsed.png"), (1000, 700),
                             "collapsed tree capture valid PNG")
                finally:
                    proc.terminate()
                    try:
                        proc.wait(timeout=3)
                    except Exception:
                        proc.kill()
            except RuntimeError as exc:
                if "cannot open X display" not in str(exc) and "no X window" not in str(exc):
                    raise
                print("SKIP interactive jsonpretty actions: no usable X display")
    return c.report()


if __name__ == "__main__":
    raise SystemExit(main())
