#!/usr/bin/env python3
"""prettybox gzip extensions: -l listing, -S suffix and -r recursion."""
from __future__ import annotations

from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent / "lib"))
import prettytest as pt  # noqa: E402


def main() -> int:
    exe = pt.app_binary("prettybox")
    if exe is None:
        print("SKIP test_prettybox_gzip_ext: prettybox is not built")
        return 0
    c = pt.Checks("prettybox-gzip-ext")
    with pt.temp_dir("pretty-pbgzip-", root=pt.REPO_ROOT / ".test-tmp") as tmp:
        def run(*args):
            return pt.run([exe, "gzip", *args], cwd=tmp, timeout=30)

        payload = (b"hello gzip extensions\n" * 80) + bytes(range(32)) * 10
        plain = tmp / "foo.txt"
        plain.write_bytes(payload)
        got = run("-k", "foo.txt")
        c.eq((got.returncode, got.stdout, got.stderr), (0, b"", b""), "basic -k compress")
        c.ok((tmp / "foo.txt.gz").is_file() and plain.is_file(), "basic outputs .gz and keeps input")
        archive = tmp / "foo.txt.gz"
        comp = archive.stat().st_size
        got = run("-l", "foo.txt.gz")
        lines = got.stdout.decode().splitlines()
        c.eq((got.returncode, got.stderr, len(lines)), (0, b"", 2), "gzip -l header + row")
        c.ok("compressed" in lines[0] and "uncompressed" in lines[0] and
             "ratio" in lines[0] and "uncompressed_name" in lines[0], "-l header columns")
        if len(lines) == 2:
            cols = lines[1].split()
            c.eq(len(cols), 4, "-l row has four fields")
            c.eq(int(cols[0]), comp, "compressed size matches archive")
            c.eq(int(cols[1]), len(payload), "uncompressed ISIZE")
            c.ok(cols[2].endswith("%") and abs(float(cols[2][:-1]) -
                 (1.0 - comp / len(payload)) * 100.0) < 0.2, "compression ratio")
            c.eq(cols[3], "foo.txt", "-l strips .gz for original name")
        got = run("-dc", "foo.txt.gz")
        c.eq((got.returncode, got.stdout), (0, payload), "existing -dc roundtrip")

        # Custom suffix for compression, listing and decompression.
        bar = b"custom suffix data\n" * 33
        (tmp / "bar.txt").write_bytes(bar)
        got = run("-k", "-S", ".z", "bar.txt")
        c.eq((got.returncode, got.stderr), (0, b""), "-S .z compress")
        c.ok((tmp / "bar.txt.z").is_file() and not (tmp / "bar.txt.gz").exists() and
             (tmp / "bar.txt").is_file(), "custom suffix output/kept input")
        got = run("-l", "-S", ".z", "bar.txt.z")
        lines = got.stdout.decode().splitlines()
        c.ok(len(lines) == 2 and lines[1].split()[1] == str(len(bar)) and
             lines[1].rstrip().endswith("bar.txt"), "custom-suffix listing")
        got = run("-d", "-f", "-S", ".z", "bar.txt.z")
        c.eq((got.returncode, got.stdout, got.stderr), (0, b"", b""), "-S .z decompress")
        c.eq((tmp / "bar.txt").read_bytes(), bar, "custom suffix restored content")
        c.ok(not (tmp / "bar.txt.z").exists(), "custom archive removed after decompress")

        # Long --suffix forms and suffix already present refusal.
        (tmp / "long.bin").write_bytes(b"long suffix option\n" * 10)
        got = run("--suffix=.q", "--keep", "long.bin")
        c.eq((got.returncode, got.stderr), (0, b""), "--suffix=.q forms")
        c.ok((tmp / "long.bin.q").is_file(), "long custom suffix output")
        got = run("-k", "--suffix", ".q", "long.bin.q")
        c.ok(got.returncode == 1 and b"already has compression suffix" in got.stderr,
             "custom suffix already present rejected")

        # Recursive compression, listing and decompression with original verification.
        tree = tmp / "tree"
        (tree / "sub").mkdir(parents=True)
        files = {
            "a.txt": b"alpha\n" * 50,
            "sub/b.bin": bytes(range(256)) * 3,
            "sub/empty": b"",
        }
        for name, data in files.items():
            (tree / name).write_bytes(data)
        got = run("-r", "tree")
        c.eq((got.returncode, got.stdout, got.stderr), (0, b"", b""), "recursive compress")
        for name in files:
            c.ok((tree / (name + ".gz")).is_file(), f"recursive produced {name}.gz")
            c.ok(not (tree / name).exists(), f"recursive removed {name}")
        got = run("-rl", "tree")
        lines = got.stdout.decode().splitlines()
        c.eq((got.returncode, got.stderr, len(lines)), (0, b"", 4), "recursive -l three rows")
        named = {"/".join(line.split()[-1].replace("\\", "/").split("/")): line.split()
                 for line in lines[1:]}
        for name, data in files.items():
            key = "tree/" + name
            c.ok(key in named and named[key][1] == str(len(data)),
                 f"recursive listing original name/size {name}")
        got = run("-r", "-d", "-k", "tree")
        c.eq((got.returncode, got.stderr), (0, b""), "recursive decompress -k")
        for name, data in files.items():
            c.eq((tree / name).read_bytes(), data, f"recursive restored {name}")
            c.ok((tree / (name + ".gz")).is_file(), f"recursive -k kept {name}.gz")

        # Custom suffix works recursively too.
        tree2 = tmp / "tree2"
        (tree2 / "nested").mkdir(parents=True)
        (tree2 / "top.txt").write_bytes(b"top data")
        (tree2 / "nested" / "deep.txt").write_bytes(b"deep data")
        got = run("-r", "-S", ".zz", "tree2")
        c.eq((got.returncode, got.stderr), (0, b""), "recursive custom suffix compress")
        c.ok((tree2 / "top.txt.zz").is_file() and
             (tree2 / "nested" / "deep.txt.zz").is_file() and
             not (tree2 / "top.txt").exists(), "recursive custom suffix files")
        got = run("-rl", "-S", ".zz", "tree2")
        c.eq((got.returncode, len(got.stdout.decode().splitlines())), (0, 3),
             "recursive custom suffix listing")

        # Directory without -r is refused; bad compressed input fails listing.
        plain_dir = tmp / "plain_dir"
        plain_dir.mkdir()
        (plain_dir / "x.txt").write_bytes(b"unchanged")
        got = run("plain_dir")
        c.ok(got.returncode == 1 and b"is a directory -- ignored" in got.stderr and
             (plain_dir / "x.txt").read_bytes() == b"unchanged", "directory requires -r")
        bad = tmp / "bad.gz"
        bad.write_bytes(b"not really gzip")
        got = run("-l", "bad.gz")
        c.ok(got.returncode == 1 and b"not a gzip stream" in got.stderr,
             "listing invalid input errors")
    return c.report()


if __name__ == "__main__":
    raise SystemExit(main())
