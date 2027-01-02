#!/usr/bin/env python3
"""Fast repository guards: shared renderer modules and synthetic test hooks."""
from __future__ import annotations

from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent / "lib"))
import prettytest as pt  # noqa: E402


def main() -> int:
    c = pt.Checks("source-layout")
    root = pt.REPO_ROOT
    shared = root / "shared" / "prettyui" / "src"
    for name in ("gfx.c", "font.c", "x11.c", "pui.c", "pui_modal.c"):
        c.ok((shared / name).is_file(), f"shared module present: {name}")
    duplicates = []
    for pattern in ("gfx.c", "font.c", "x11.c", "pui.c", "pui_modal.c"):
        for hit in root.rglob(pattern):
            if hit.parent != shared and "vendor" not in hit.parts and ".git" not in hit.parts:
                duplicates.append(str(hit.relative_to(root)))
    c.eq(duplicates, [], "no renderer/X11/shell copies outside shared/prettyui/src")
    third = [str(p.parent.relative_to(root)) for p in root.rglob("third_party")
             if p.is_dir() and "vendor" not in p.parts and ".git" not in p.parts
             and "shared" not in p.parts]
    c.eq(third, [], "no per-app third_party copies")
    c.ok("PRETTY_TEST_SYNTHETIC_ONLY" in (shared / "pui.c").read_text(encoding="utf-8"),
         "shared pui honors PRETTY_TEST_SYNTHETIC_ONLY")
    for app in ("mdpretty", "editpretty", "shrinkpretty"):
        src = (root / app / "src" / "app.c").read_text(encoding="utf-8")
        c.ok("PRETTY_TEST_SYNTHETIC_ONLY" in src, f"{app} honors shared synthetic hook")
        c.ok("ev->synthetic" in src, f"{app} filters physical input in synthetic mode")
    for wrapper in ("test-all.ps1", "test-all.sh"):
        c.ok((root / "scripts" / wrapper).is_file(), f"scripts/{wrapper} exists")
    c.ok((root / "tests" / "run_all.py").is_file(), "tests/run_all.py exists")
    return c.report()


if __name__ == "__main__":
    raise SystemExit(main())
