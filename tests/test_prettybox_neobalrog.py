#!/usr/bin/env python3
"""prettybox neobalrog: cross-platform fetch fields, artwork, color and JSON."""
from __future__ import annotations

import json
import os
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent / "lib"))
import prettytest as pt  # noqa: E402

ANSI = re.compile(r"\x1b\[[0-9;]*m")


def stable_json(text):
    """Drop live uptime/memory values that can change between subprocesses."""
    data = json.loads(text)
    for key in ("uptime", "memory"):
        data.pop(key, None)
    return data


def mask_dynamic(text):
    """Normalize live uptime/memory display values for cross-invocation compares."""
    out = []
    for line in text.splitlines():
        for label in ("Uptime:", "Memory:"):
            if label in line:
                line = line[:line.index(label) + len(label)] + " <live>"
        out.append(line)
    return "\n".join(out)


def main() -> int:
    exe = pt.app_binary("prettybox")
    if exe is None:
        print("SKIP test_prettybox_neobalrog: prettybox is not built")
        return 0
    c = pt.Checks("prettybox-neobalrog")
    with pt.temp_dir("pretty-pbneo-", root=pt.REPO_ROOT / ".test-tmp") as tmp:
        def run(*args, env=None):
            got = pt.run([exe, "neobalrog", *args], cwd=tmp, timeout=20, env=env)
            text = got.stdout.decode("utf-8", "replace").replace("\r\n", "\n")
            return got, text

        got = pt.run([exe, "--list"], cwd=tmp, timeout=20)
        modes = got.stdout.decode("utf-8", "replace").replace("\r\n", "\n").splitlines()
        c.eq((got.returncode, got.stderr), (0, b""), "--list exit")
        c.ok("neobalrog" in modes, "--list advertises neobalrog")
        c.eq(len(modes), len(set(modes)), "--list has no duplicate applets")
        c.ok(len(modes) == 69, f"--list has 69 applets including neobalrog (got {len(modes)})")

        got, text = run("--json")
        c.eq((got.returncode, got.stderr), (0, b""), "--json exit")
        try:
            info = json.loads(text)
        except json.JSONDecodeError as exc:
            info = {}
            c.ok(False, f"--json parses: {exc}")
        expected_keys = {"schema", "user", "host", "os", "arch", "kernel", "uptime",
                         "shell", "terminal", "cpu", "memory", "runtime"}
        c.eq(set(info), expected_keys, "--json exact keys")
        c.eq(info.get("schema"), "neobalrog/1", "JSON schema version")
        for key in expected_keys - {"schema"}:
            c.ok(isinstance(info.get(key), str) and len(info.get(key, "")) > 0,
                 f"JSON {key} is non-empty string")
        if os.name == "nt":
            c.ok(info.get("os", "").startswith("Windows"), "native Windows OS detection")
            c.ok(info.get("kernel", "").startswith("Windows "), "native kernel from uname")
            c.eq(info.get("arch"), "x86_64", "native architecture")
            c.eq(info.get("memory"), "n/a", "native memory unavailable reported honestly")
            c.eq(info.get("uptime"), "n/a", "native uptime unavailable reported honestly")
            c.ok("BP" in info.get("runtime", "") or "AndoC" in info.get("runtime", ""),
                 "native runtime identifies AndoC BP")
        else:
            c.eq(info.get("runtime"), "Linux libc", "Linux runtime label")
            c.ok(info.get("os") not in ("", "unknown"), "Linux OS from os-release/fallback")
            c.ok(info.get("kernel", "").startswith("Linux "), "Linux kernel release")
            c.ok(info.get("arch") in ("x86_64", "amd64", "aarch64", "arm64"),
                 "Linux architecture reported")
            c.ok(info.get("uptime") not in ("", "unknown", "n/a") and
                 re.search(r"(day|hour|min|sec)", info.get("uptime", "")) is not None,
                 "Linux uptime populated")
            c.ok(re.fullmatch(r"[0-9.]+ (KiB|MiB|GiB|TiB|PiB) / [0-9.]+ (KiB|MiB|GiB|TiB|PiB) \(\d+%\)",
                              info.get("memory", "")) is not None,
                 f"Linux memory used/total/percent: {info.get('memory')!r}")
            c.ok(len(info.get("cpu", "")) > 1, "Linux CPU model populated")

        got, out = run("--json", "--color", "--no-logo")
        c.ok(got.returncode == 0 and got.stderr == b"" and "\x1b" not in out and
             stable_json(out) == stable_json(text),
             "--json ignores color/logo switches; stable fields match")

        # Deterministic environment fields and JSON escaping (first USER wins on both OSes).
        env = dict(os.environ)
        env["USER"] = 'neo"user\\x'
        env["SHELL"] = "/opt/pretty/bin/neosh"
        env["TERM_PROGRAM"] = "PrettyTerm"
        env["TERM"] = "should-not-win"
        got, custom = run("--json", env=env)
        ci = json.loads(custom) if got.returncode == 0 else {}
        c.eq(ci.get("user"), 'neo"user\\x', "quoted/backslash USER round-trips through JSON")
        c.eq(ci.get("shell"), "neosh", "shell basename from SHELL")
        c.eq(ci.get("terminal"), "PrettyTerm", "TERM_PROGRAM preferred over TERM")

        env2 = {k: v for k, v in os.environ.items() if k not in ("TERM_PROGRAM", "SHELL")}
        env2["USER"] = "neo"
        env2["TERM"] = "xterm-256color"
        env2.pop("COMSPEC", None)
        got, custom2 = run("--json", env=env2)
        ci2 = json.loads(custom2) if got.returncode == 0 else {}
        c.eq(ci2.get("terminal"), "xterm-256color", "TERM fallback when TERM_PROGRAM absent")
        c.eq(ci2.get("user"), "neo", "USER override in child environment")
        if os.name == "nt":
            c.eq(ci2.get("shell"), "cmd.exe (BP)", "native shell fallback labels cmd.exe (BP)")

        got, plain = run()
        c.eq((got.returncode, got.stderr), (0, b""), "default plain invocation exit")
        c.ok("\x1b" not in plain, "non-terminal output is plain by default")
        plain_lines = plain.splitlines()
        c.eq(len(plain_lines), 14, "logo + info occupies fourteen rows")
        arts = [line[:15].rstrip() for line in plain_lines]
        c.ok(arts[0] == "       /\\" and arts[6] == " /  /______\\  \\" and
             arts[10] == "    \\  \\/  /" and arts[13] == "       \\/",
             "original Pretty Suite gem artwork rows")
        info_lines = [line[18:].rstrip() for line in plain_lines]
        c.eq(info_lines[1], f"{info['user']}@{info['host']}", "title user@host")
        c.eq(info_lines[2], "-" * len(info_lines[1]), "title underline length")
        for k, label in enumerate(("OS", "Host", "Kernel", "Uptime", "Shell",
                                   "Terminal", "CPU", "Memory", "Runtime")):
            line = info_lines[k + 3]
            if label == "Uptime":
                val = line[len(label) + 1:].strip()
                expected = bool(re.search(r"(day|hour|min|sec)", val) or val == "n/a")
            elif label == "Memory":
                val = line[len(label) + 1:].strip()
                expected = bool(re.fullmatch(r"[0-9.]+ (KiB|MiB|GiB|TiB|PiB) / [0-9.]+ (KiB|MiB|GiB|TiB|PiB) \(\d+%\)", val)
                                or val == "n/a")
            else:
                expected = line.endswith(info[{"Host": "arch"}.get(label, label.lower())])
            c.ok(line.startswith(label + ":") and expected,
                 f"plain field {label} aligned with info value")

        got, nologo = run("--no-logo")
        nl = nologo.splitlines()
        c.eq((got.returncode, len(nl)), (0, 11), "--no-logo emits title/separator/nine fields")
        c.eq(nl[0], info_lines[1], "--no-logo title has no art gutter")
        c.eq(nl[1], info_lines[2], "--no-logo separator")
        c.ok(all(nl[k + 2].startswith(f"{label}:") for k, label in enumerate(
            ("OS", "Host", "Kernel", "Uptime", "Shell", "Terminal", "CPU", "Memory", "Runtime"))),
             "--no-logo field order")
        c.eq(nl[2], f"OS:       {info['os']}", "--no-logo OS padding/value")

        got, colored = run("--color")
        c.eq((got.returncode, got.stderr), (0, b""), "--color exit")
        c.ok("\x1b[" in colored and "\x1b[0m" in colored, "--color emits ANSI SGR/reset")
        c.eq(mask_dynamic(ANSI.sub("", colored)), mask_dynamic(plain),
             "ANSI-stripped color output equals plain layout (live fields masked)")
        got, colored_nl = run("--no-logo", "--color")
        c.eq(mask_dynamic(ANSI.sub("", colored_nl)), mask_dynamic(nologo),
             "colored --no-logo strips to plain --no-logo layout (live fields masked)")
        got, plain_wins = run("--color", "--no-color")
        c.ok(got.returncode == 0 and "\x1b" not in plain_wins and
             mask_dynamic(plain_wins) == mask_dynamic(plain),
             "--no-color overrides earlier --color")
        got, color_wins = run("--no-color", "--color")
        c.ok(got.returncode == 0 and "\x1b[" in color_wins and
             mask_dynamic(ANSI.sub("", color_wins)) == mask_dynamic(plain),
             "later --color overrides --no-color")

        got, help_text = run("--help")
        c.ok(got.returncode == 0 and "neobalrog" in help_text and "Usage:" in help_text,
             "help exits zero and names applet")
        for bad in (["--bogus"], ["operand"], ["--", "operand"]):
            got, out = run(*bad)
            c.ok(got.returncode == 2 and out == "" and len(got.stderr) > 0,
                 f"reject {bad}: rc={got.returncode} err={got.stderr!r}")
        got = pt.run([exe, "--mode", "neobalrog", "--json"], cwd=tmp, timeout=20)
        c.ok(got.returncode == 0 and got.stderr == b"" and
             stable_json(got.stdout.decode()) == stable_json(text),
             "--mode neobalrog dispatch")
    return c.report()


if __name__ == "__main__":
    raise SystemExit(main())
