#!/usr/bin/env python3
"""editpretty headless compile tests: C, C++17 families and diagnostics."""
from __future__ import annotations

from pathlib import Path
import os
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent / "lib"))
import prettytest as pt  # noqa: E402


CPP_SOURCE = r'''
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>
int main() {
    std::vector<int> v{3, 4, 5};
    auto bump = [](int x) { return x + 1; };
    int total = 0;
    for (int x : v) total += bump(x);
    auto p = std::make_unique<int>(total);
    std::cout << "value=" << *p << " " << std::string("ok") << "\n";
    try { throw std::runtime_error("caught"); }
    catch (const std::exception &e) { std::cout << e.what() << "\n"; }
    return 0;
}
'''

C_SOURCE = r'''
#include <stdio.h>
int main(void) { printf("C-ok %d\n", 40 + 2); return 0; }
'''


def main() -> int:
    exe = pt.app_binary("editpretty")
    if exe is None or os.name != "nt":
        print("SKIP test_editpretty_compiler: needs built native Windows editpretty.exe")
        return 0
    vendor_cpp = pt.REPO_ROOT / "vendor" / "andoc" / "andoc++.exe"
    c = pt.Checks("editpretty-compiler")
    c.ok(vendor_cpp.is_file(), "vendored andoc++.exe exists")
    libs = ["lib/x86_64-windows-posix/libandocxx.a",
            "lib/x86_64-windows-posix/libandocstd.a"]
    for rel in libs:
        c.ok((pt.REPO_ROOT / "vendor" / "andoc" / rel).is_file(), f"vendored {rel} exists")
    c.ok(len(list((pt.REPO_ROOT / "vendor" / "andoc" / "include" / "c++").glob("*"))) >= 40,
         "C++ headers present")
    with pt.temp_dir("pretty-edit-") as tmp:
        # Native C++17 through editpretty's real --compile path.
        cases = [
            ("hello.cpp", CPP_SOURCE, "value=15 ok\ncaught\n"),
            ("mini.cc", 'int main(){return 7;}\n', ""),
            ("mini.cxx", 'int main(){return 8;}\n', ""),
            ("mini.c++", 'int main(){return 9;}\n', ""),
            ("mini.cp", 'int main(){return 10;}\n', ""),
            ("UPPER.CPP", 'int main(){return 11;}\n', ""),
        ]
        for idx, (name, source, want_out) in enumerate(cases):
            folder = tmp / f"case{idx}"
            folder.mkdir()
            src = folder / name
            src.write_text(source, encoding="ascii")
            shot = folder / "build.png"
            got = pt.run([exe, "--compile", "--render", shot, src], cwd=exe.parent,
                         timeout=90)
            exe_out = folder / ((name[:-4] if name.lower() != "mini.c++" else "mini") + ".exe")
            # All five test programs have a stem of four/five chars; locate the output.
            outs = list(folder.glob("*.exe"))
            c.eq(got.returncode, 0, f"{name}: editpretty --render exit")
            c.ok(pt.assert_png(shot) == (1180, 820), f"{name}: build screenshot PNG")
            if not c.ok(len(outs) == 1, f"{name}: exactly one built exe ({[p.name for p in outs]})"):
                continue
            ran = pt.run([outs[0]], timeout=15)
            want_rc = 0 if want_out else 7 + idx - 1
            c.eq((ran.returncode, ran.stdout.decode()), (want_rc, want_out),
                 f"{name}: program output")

        # C remains supported with the updated compiler.
        folder = tmp / "c"
        folder.mkdir()
        src = folder / "hello.c"
        src.write_text(C_SOURCE, encoding="ascii")
        got = pt.run([exe, "--compile", "--render", folder / "c.png", src],
                     cwd=exe.parent, timeout=90)
        ran = pt.run([folder / "hello.exe"], timeout=15)
        c.eq((got.returncode, ran.returncode, ran.out if hasattr(ran, "out") else
              ran.stdout.decode()), (0, 0, "C-ok 42\n"), "C compile still works")

        # A real AndoC++ error must fail the build and leave no executable.
        folder = tmp / "bad"
        folder.mkdir()
        src = folder / "bad.cpp"
        src.write_text("#include <iostream>\nint main(){ std::cout << missing_symbol; }\n",
                       encoding="ascii")
        got = pt.run([exe, "--compile", "--render", folder / "bad.png", src],
                     cwd=exe.parent, timeout=90)
        c.ok(got.returncode == 0 and pt.assert_png(folder / "bad.png") == (1180, 820),
             "failed build still renders diagnostics")
        c.ok(not list(folder.glob("*.exe")), "failed build leaves no executable")
    return c.report()


if __name__ == "__main__":
    raise SystemExit(main())
