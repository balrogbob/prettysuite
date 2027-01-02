#!/usr/bin/env python3
"""Smoke-test the reusable raw-X11 driver against built Linux apps (WSLg/Xorg)."""
from __future__ import annotations

from pathlib import Path
import os
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parent / "lib"))
import prettytest as pt  # noqa: E402


def main() -> int:
    exe = pt.app_binary("editpretty")
    if exe is None or os.name == "nt" or not os.environ.get("DISPLAY"):
        print("SKIP test_x11_driver: needs a built Linux editpretty and DISPLAY")
        return 0
    try:
        from x11_driver import X11Driver
    except Exception as exc:  # pragma: no cover - missing libX11/ctypes
        print(f"SKIP test_x11_driver: cannot load raw-X11 driver ({exc})")
        return 0
    c = pt.Checks("raw-x11-driver")
    with pt.temp_dir("pretty-x11-") as tmp:
        proc = None
        try:
            env = pt.synthetic_env()
            proc = pt.popen([exe, "--width", "900", "--height", "640"], cwd=exe.parent,
                            env=env)
            with X11Driver() as x:
                win = x.find_window("editpretty", timeout=10)
                c.eq(x.geometry(win), (900, 640), "window discovery/geometry")
                c.ok("editpretty" in x.window_name(win), "window title")
                before = tmp / "before.png"
                after = tmp / "after.png"
                x.screenshot_png(win, before)
                c.eq(pt.assert_png(before), (900, 640), "XGetImage PNG dimensions")
                x.key(win, "n", ctrl=True, wait=0.25)
                x.type_text(win, "driver smoke 123", wait=0.035)
                time.sleep(0.35)
                x.screenshot_png(win, after)
                c.eq(pt.assert_png(after), (900, 640), "post-input PNG dimensions")
                c.ok(before.read_bytes() != after.read_bytes(),
                     "synthetic typing+cursor changed captured pixels")
        except RuntimeError as exc:
            # Headless CI runners can ship DISPLAY stale/unset; skip cleanly.
            if "cannot open X display" in str(exc) or "no X window" in str(exc):
                print(f"SKIP test_x11_driver: {exc}")
                return 0
            raise
        finally:
            if proc is not None:
                proc.terminate()
                try:
                    proc.wait(timeout=3)
                except Exception:
                    proc.kill()
    return c.report()


if __name__ == "__main__":
    raise SystemExit(main())
