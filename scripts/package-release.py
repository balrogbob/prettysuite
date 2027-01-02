#!/usr/bin/env python3
"""Package built Pretty Suite applications for release.

Creates one zip per built app (binary, app README/LICENSE/NOTICE, install guide
and the app's generated PNG/ICO brand icons), one combined suite zip, a release
manifest and SHA256SUMS. Windows release packages contain the native .exe
builds; Linux packages contain the ELF builds with executable permission bits
recorded in the zip entries. No external libraries are required (Python 3
standard library only); missing built binaries are skipped with a warning.

Usage:
  python scripts/package-release.py --target windows --version 1.0.0
  python scripts/package-release.py --target linux --out dist/v1.0.0 --apps prettybox,mdpretty
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
from datetime import datetime, timezone
import zipfile

APPS = [
    "bcpretty", "checksumpretty", "datepretty", "diffpretty", "docpretty",
    "dupretty", "editpretty", "filepretty", "hexpretty", "jsonpretty",
    "logpretty", "mdpretty", "netpretty", "paintpretty", "prettybox",
    "prettyhub", "searchpretty", "sedpretty", "shellpretty", "shrinkpretty",
    "slidepretty", "tablepretty", "toppretty",
]


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def add_bytes(zf: zipfile.ZipFile, arcname: str, data: bytes, mode: int = 0o100644, stamp=None):
    stamp = stamp or datetime.now(timezone.utc).timetuple()[:6]
    zi = zipfile.ZipInfo(arcname, date_time=stamp)
    zi.compress_type = zipfile.ZIP_DEFLATED
    zi.external_attr = (mode & 0xFFFF) << 16
    zi.create_system = 3  # Unix permissions in external_attr are meaningful
    zf.writestr(zi, data, compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)


def add_file(zf: zipfile.ZipFile, src: Path, arcname: str, mode: int = 0o100644, stamp=None):
    with src.open("rb") as f:
        data = f.read()
    add_bytes(zf, arcname, data, mode=mode, stamp=stamp)


def git_info(repo: Path):
    try:
        commit = subprocess.run(["git", "-C", str(repo), "rev-parse", "HEAD"],
                                capture_output=True, text=True, check=True).stdout.strip()
    except Exception:
        return "unknown", None
    try:
        status = subprocess.run(["git", "-C", str(repo), "status", "--porcelain"],
                                capture_output=True, text=True, check=True).stdout
        dirty = bool(status.strip())
    except Exception:
        dirty = None
    return commit, dirty


def main() -> int:
    repo_default = Path(__file__).resolve().parent.parent
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--target", choices=("windows", "linux"), default="windows",
                    help="package native .exe builds or Linux ELF builds (default: windows)")
    ap.add_argument("--version", default="1.0.0", help="release version (default: 1.0.0)")
    ap.add_argument("--repo", default=str(repo_default), help="repository root")
    ap.add_argument("--out", default=None, help="output directory (default: <repo>/dist/v<version>)")
    ap.add_argument("--apps", default=None, help="comma-separated app subset (default: all 23)")
    args = ap.parse_args()

    repo = Path(args.repo).resolve()
    version = args.version
    if not version or any(c not in "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-" for c in version):
        print("package-release.py: invalid --version (use letters/digits/._-)", file=sys.stderr)
        return 2
    if args.apps:
        selected = []
        for name in args.apps.split(","):
            name = name.strip()
            if not name:
                continue
            if name not in APPS:
                print(f"package-release.py: unknown app: {name}", file=sys.stderr)
                return 2
            selected.append(name)
    else:
        selected = list(APPS)
    out = Path(args.out).resolve() if args.out else (repo / "dist" / f"v{version}")
    out.mkdir(parents=True, exist_ok=True)
    target = args.target
    ext = ".exe" if target == "windows" else ""
    commit, dirty = git_info(repo)
    generated = datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    stamp = datetime.now(timezone.utc).timetuple()[:6]
    install_doc = repo / "docs" / "INSTALL.md"
    icons_dir = repo / "icons"

    packaged = []
    zips = []
    for app in selected:
        bin_src = repo / app / (app + ext)
        if not bin_src.is_file():
            print(f"skip missing built binary: {app}/{app + ext}", file=sys.stderr)
            continue
        app_readme = repo / app / "README.md"
        app_license = repo / app / "LICENSE"
        app_notice = repo / app / "NOTICE"
        if not app_license.is_file():
            app_license = repo / "LICENSE"
        if not app_notice.is_file():
            app_notice = repo / "NOTICE"
        zip_name = f"pretty-{app}-{version}-{target}.zip"
        zip_path = out / zip_name
        root = f"{app}-{version}"
        bin_sha = sha256_file(bin_src)
        package_note = (
            f"Pretty Suite - {app} {version} ({target})\n"
            f"binary: {app + ext}\n"
            f"binary_sha256: {bin_sha}\n"
            f"source_commit: {commit}\n"
            f"generated_utc: {generated}\n"
            "License: Apache-2.0 (see LICENSE and NOTICE).\n"
        )
        with zipfile.ZipFile(zip_path, "w") as zf:
            add_file(zf, bin_src, f"{root}/{app + ext}", mode=0o100755, stamp=stamp)
            if app_readme.is_file():
                add_file(zf, app_readme, f"{root}/README.md", stamp=stamp)
            add_file(zf, app_license, f"{root}/LICENSE", stamp=stamp)
            add_file(zf, app_notice, f"{root}/NOTICE", stamp=stamp)
            if install_doc.is_file():
                add_file(zf, install_doc, f"{root}/INSTALL.md", stamp=stamp)
            for icon_ext in (".png", ".ico"):
                icon = icons_dir / (app + icon_ext)
                if icon.is_file():
                    add_file(zf, icon, f"{root}/icons/{app}{icon_ext}", stamp=stamp)
            add_bytes(zf, f"{root}/PACKAGE.txt", package_note.encode("utf-8"), stamp=stamp)
        zip_sha = sha256_file(zip_path)
        zips.append((zip_name, zip_sha))
        packaged.append({
            "app": app,
            "binary": app + ext,
            "binary_sha256": bin_sha,
            "zip": zip_name,
            "zip_sha256": zip_sha,
            "size_bytes": bin_src.stat().st_size,
        })
        print(f"packaged {zip_name} ({zip_path.stat().st_size} bytes)")

    if not packaged:
        print("package-release.py: no built applications found for this target", file=sys.stderr)
        return 1

    # Combined suite package (all packaged apps plus shared docs and icons).
    suite_root = f"pretty-suite-{version}-{target}"
    suite_zip_name = f"pretty-suite-{version}-{target}.zip"
    suite_zip = out / suite_zip_name
    suite_manifest_lines = [
        "Pretty Suite combined release",
        f"version: {version}",
        f"target: {target}",
        f"generated_utc: {generated}",
        f"source_commit: {commit}",
        f"source_dirty: {dirty}",
        "apps:",
    ]
    for p in packaged:
        suite_manifest_lines.append(
            f"  {p['app']}: binary={p['binary']} size={p['size_bytes']} sha256={p['binary_sha256']}"
        )
    suite_manifest = "\n".join(suite_manifest_lines) + "\n"
    with zipfile.ZipFile(suite_zip, "w") as zf:
        for name in ("README.md", "LICENSE", "NOTICE"):
            src = repo / name
            if src.is_file():
                add_file(zf, src, f"{suite_root}/{name}", stamp=stamp)
        if install_doc.is_file():
            add_file(zf, install_doc, f"{suite_root}/docs/INSTALL.md", stamp=stamp)
        for p in packaged:
            app = p["app"]
            add_file(zf, repo / app / (app + ext), f"{suite_root}/apps/{app}/{app + ext}", mode=0o100755, stamp=stamp)
            if (repo / app / "README.md").is_file():
                add_file(zf, repo / app / "README.md", f"{suite_root}/apps/{app}/README.md", stamp=stamp)
            for icon_ext in (".png", ".ico"):
                icon = icons_dir / (app + icon_ext)
                if icon.is_file():
                    add_file(zf, icon, f"{suite_root}/icons/{app}{icon_ext}", stamp=stamp)
        add_bytes(zf, f"{suite_root}/MANIFEST.txt", suite_manifest.encode("utf-8"), stamp=stamp)
    suite_sha = sha256_file(suite_zip)
    zips.append((suite_zip_name, suite_sha))
    print(f"packaged {suite_zip_name} ({suite_zip.stat().st_size} bytes)")

    manifest = {
        "version": version,
        "target": target,
        "generated_utc": generated,
        "source_commit": commit,
        "source_dirty": dirty,
        "package_format": "zip (deflate); per-app root <app>-<version>/; suite root pretty-suite-<version>-<target>/; Linux binary entries carry mode 0755",
        "apps": packaged,
        "archives": [{"name": n, "sha256": h} for n, h in zips],
    }
    manifest_path = out / f"release-manifest-{version}-{target}.json"
    manifest_path.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    sums_path = out / "SHA256SUMS"
    existing = {}
    if sums_path.is_file():
        for line in sums_path.read_text(encoding="utf-8").splitlines():
            parts = line.split(None, 1)
            if len(parts) == 2:
                existing[parts[1].strip()] = parts[0]
    for n, h in zips:
        existing[n] = h
    sums_path.write_text("".join(f"{existing[n]}  {n}\n" for n in sorted(existing)), encoding="utf-8")
    print(f"wrote {manifest_path}")
    print(f"wrote {sums_path} ({len(existing)} archive checksum(s))")
    print(f"packaged {len(packaged)} application(s) for {target} into {out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
