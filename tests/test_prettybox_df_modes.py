#!/usr/bin/env python3
"""prettybox df extended modes: -i, -T, -a/-l, human inodes and --output."""
from __future__ import annotations

from pathlib import Path
import os
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent / "lib"))
import prettytest as pt  # noqa: E402


def main() -> int:
    exe = pt.app_binary("prettybox")
    if exe is None:
        print("SKIP test_prettybox_df_modes: prettybox is not built")
        return 0
    c = pt.Checks("prettybox-df-modes")
    with pt.temp_dir("pretty-pbdf-", root=pt.REPO_ROOT / ".test-tmp") as tmp:
        def run(*args):
            got = pt.run([exe, "df", *args], cwd=tmp, timeout=20)
            return got, got.stdout.decode("utf-8", "replace").replace("\r\n", "\n")

        base, base_out = run(".")
        c.eq((base.returncode, base.stderr), (0, b""), "default df exit")
        base_lines = base_out.splitlines()
        c.eq(len(base_lines), 2, "single operand -> header + row")
        c.ok(base_lines[0].startswith("Filesystem") and "1K-blocks" in base_lines[0] and
             "Mounted on" in base_lines[0], "default header unchanged")
        for flag in ("-k", "-P", "-a", "-l"):
            got, out = run(flag, ".")
            c.eq((got.returncode, got.stderr, out), (0, b"", base_out),
                 f"{flag} accepted without changing single filesystem output")

        got, out = run("-i", ".")
        lines = out.splitlines()
        c.eq((got.returncode, got.stderr, len(lines)), (0, b"", 2), "-i exit/header/row")
        c.ok(all(x in lines[0] for x in ("Filesystem", "Inodes", "IUsed", "IFree", "IUse%", "Mounted on")),
             "-i header columns")
        cols = lines[1].split()
        c.eq(len(cols), 6, "-i row has six fields")
        if len(cols) == 6:
            _, total, used, free, pct, mount = cols
            c.ok(total.isdigit() and used.lstrip("-").isdigit() and free.isdigit(),
                 "-i numeric inode counts")
            c.ok(int(total) == int(used) + int(free), "-i total = used + free")
            if int(total) > 0 and int(used) >= 0:
                c.ok(pct.endswith("%") and pct[:-1].isdigit(), "-i percentage syntax")
                expect = (int(used) * 100 + int(total) - 1) // int(total)
                c.eq(int(pct[:-1]), expect, "-i rounded inode percentage")
            else:
                c.eq(pct, "-", "-i unavailable percentage for inconsistent/zero counts")
            c.ok(len(mount) > 0, "-i mount point present")

        got, out = run("--inodes", ".")
        c.eq((got.returncode, out), (0, run("-i", ".")[1]), "--inodes equals -i")
        got, out = run("-hi", ".")
        cols = out.splitlines()[1].split()
        c.eq((got.returncode, len(cols)), (0, 6), "-hi exit/columns")
        c.ok(any(any(ch.isalpha() for ch in x) for x in cols[1:4]) and
             (cols[4].endswith("%") or cols[4] == "-"), "-hi human inode quantities")

        got, out = run("-T", ".")
        lines = out.splitlines()
        c.eq((got.returncode, got.stderr, len(lines)), (0, b"", 2), "-T exit/header/row")
        c.ok(lines[0].startswith("Filesystem") and lines[0].split()[1] == "Type" and
             "Mounted on" in lines[0], "-T header adds Type second column")
        cols = lines[1].split()
        c.eq(len(cols), 7, "-T row has seven fields")
        c.ok(len(cols) > 1 and len(cols[1]) > 0, "-T type value present")
        got, out = run("-hT", ".")
        cols = out.splitlines()[1].split()
        c.eq((got.returncode, len(cols)), (0, 7), "-hT exit/columns")
        c.ok("Size" in out.splitlines()[0] and any(ch.isalpha() for ch in cols[3]),
             "-hT Size header and human used value")
        got, out = run("-hiT", ".")
        lines = out.splitlines()
        c.ok(got.returncode == 0 and len(lines) == 2 and lines[0].split()[1] == "Type" and
             "Inodes" in lines[0] and len(lines[1].split()) == 7, "-hiT combines type/inodes")

        spec = "source,size,used,avail,pcent,target,file"
        got, out = run("--output=" + spec, ".")
        lines = out.splitlines()
        c.eq((got.returncode, got.stderr, len(lines)), (0, b"", 2), "--output custom exit")
        c.ok("Filesystem" in lines[0] and "1K-blocks" in lines[0] and "Mounted on" in lines[0] and
             "File" in lines[0], "--output header names")
        cols = lines[1].split()
        c.eq(len(cols), 7, "--output custom row seven values")
        if len(cols) == 7:
            _fs, sz, used, avail, pct, target, file = cols
            c.ok(sz.isdigit() and used.isdigit() and avail.isdigit(), "size columns numeric")
            c.ok(int(used) <= int(sz) and int(used) + int(avail) <= int(sz) + 1,
                 "used/available consistent with size")
            c.ok(pct.endswith("%") and "/" in target and file == ".", "percent/target/file values")

        got, out = run("--output=target,file", ".")
        cols = out.splitlines()[1].split()
        c.ok(got.returncode == 0 and len(cols) == 2 and "/" in cols[0] and cols[1] == ".",
             "--output respects requested order")
        got, out = run("--output=file,target", ".")
        cols = out.splitlines()[1].split()
        c.ok(got.returncode == 0 and len(cols) == 2 and cols[0] == "." and "/" in cols[1],
             "--output reversed order")

        got, out = run("--output=file,itotal,iused,iavail,ipcent", ".")
        cols = out.splitlines()[1].split()
        c.eq((got.returncode, len(cols)), (0, 5), "inode --output row fields")
        if len(cols) == 5:
            c.ok(cols[0] == "." and cols[1].isdigit() and cols[3].isdigit() and
                 cols[2].lstrip("-").isdigit() and
                 int(cols[1]) == int(cols[2]) + int(cols[3]) and
                 (cols[4].endswith("%") or cols[4] == "-"),
                 "inode output arithmetic")
        got, out = run("--output=source,fstype,itotal,size,target", ".")
        cols = out.splitlines()[1].split()
        c.eq((got.returncode, len(cols)), (0, 5), "mixed --output fields")
        c.ok(len(cols) == 5 and cols[2].isdigit() and cols[3].isdigit() and "/" in cols[4],
             "mixed output values")
        got, out = run("--output=size,avail", "-h", ".")
        lines = out.splitlines()
        c.eq((got.returncode, lines[0].split()), (0, ["Size", "Avail"]), "human --output header")
        c.ok(len(lines) == 2 and len(lines[1].split()) == 2 and any(ch.isalpha() for ch in lines[1]),
             "human --output values")
        got, out = run("--output", ".")
        c.ok(got.returncode == 0 and "Filesystem" in out and "Mounted on" in out and
             len(out.splitlines()) == 2, "--output without list uses defaults")
        got, out = run("--output=source,size,,target", ".")
        c.ok(got.returncode == 0 and len(out.splitlines()[1].split()) == 3,
             "empty --output entries skipped")

        for bad, needle in [("--output=bogus", b"unknown output field 'bogus'"),
                            ("--output=source,nope", b"unknown output field 'nope'"),
                            ("--output=,,,", b"at least one field")]:
            got, out = run(bad, ".")
            c.ok(got.returncode == 1 and out == "" and needle in got.stderr,
                 f"reject {bad}: {got.stderr!r}")
        if os.name == "nt":
            for flag in ("-a", "--all", "-l", "--local", "-al"):
                got, out = run(flag)
                c.eq((got.returncode, got.stderr, len(out.splitlines())), (0, b"", 2),
                     f"native {flag} falls back to current filesystem only")
                c.ok("/" in out.splitlines()[1] or ":" in out.splitlines()[1],
                     f"native {flag} reports current mount")
        else:
            got, out = run("-a")
            lines = out.splitlines()
            c.ok(got.returncode == 0 and got.stderr == b"" and len(lines) > 3,
                 "Linux -a enumerates mount table")
            got, out = run("--all", "--output=fstype,target")
            rows = out.splitlines()[1:]
            types = {line.split()[0] for line in rows if len(line.split()) == 2}
            c.ok(got.returncode == 0 and len(rows) > 2, "--all --output enumerates mounts")
            c.ok("proc" in types or "sysfs" in types, "-a includes pseudo filesystems")
            c.ok(any(t in types for t in ("overlay", "ext4", "btrfs", "xfs", "tmpfs")),
                 "-a includes local filesystems")
            got, out = run("-al", "--output=fstype,target")
            rows = out.splitlines()[1:]
            types_l = {line.split()[0] for line in rows if len(line.split()) == 2}
            c.ok(got.returncode == 0 and len(types_l) > 0 and
                 not any(t in types_l for t in ("9p", "nfs", "nfs4", "cifs", "sshfs", "ceph")),
                 "-al excludes network filesystem types")
            got, out = run("-l", "--output=source,size,used,avail,pcent,target")
            rows = out.splitlines()[1:]
            c.ok(got.returncode == 0 and len(rows) > 1 and
                 all(len(line.split()) == 6 for line in rows),
                 "-l enumeration custom columns")
            got, out = run("-a", "--output=file,size,target")
            rows = out.splitlines()[1:]
            c.ok(got.returncode == 0 and len(rows) > 2 and
                 all(len(line.split()) == 3 and line.split()[1].isdigit()
                     for line in rows), "-a custom file/size/target rows")
            c.ok(len(run(".")[1].splitlines()) == 2, "default remains single current filesystem")
        got, out = run(str(tmp / "missing"), "-i")
        c.eq(got.returncode, 1, "-i missing operand reports error")
        c.ok(b"No such file" in got.stderr or b"cannot find" in got.stderr or len(got.stderr) > 0,
             "-i missing diagnostic")
    return c.report()


if __name__ == "__main__":
    raise SystemExit(main())
