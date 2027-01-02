#!/usr/bin/env python3
"""Write SHA256SUMS for the regular release files in a directory (stdlib only)."""
import hashlib
import os
from pathlib import Path
import sys

def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()

def main() -> int:
    if len(sys.argv) != 2:
        print("usage: scripts/merge-release-checksums.py DIR", file=sys.stderr)
        return 2
    root = Path(sys.argv[1]).resolve()
    if not root.is_dir():
        print(f"merge-release-checksums.py: not a directory: {root}", file=sys.stderr)
        return 1
    files = sorted(p for p in root.iterdir()
                   if p.is_file() and p.name not in ("SHA256SUMS", "SHA256SUMS.txt"))
    if not files:
        print("merge-release-checksums.py: no release files found", file=sys.stderr)
        return 1
    lines = [f"{sha256(p)}  {p.name}\n" for p in files]
    (root / "SHA256SUMS").write_text("".join(lines), encoding="ascii", newline="\n")
    print(f"wrote {root / 'SHA256SUMS'} ({len(files)} files)")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
