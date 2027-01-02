"""Shared stdlib-only helpers for prettysuite's headless tests.

Python is used for fixtures, process supervision and test orchestration only;
none of the shipped applications embed or require Python.
"""
from __future__ import annotations

from contextlib import contextmanager
from dataclasses import dataclass
from pathlib import Path
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import time
from typing import Mapping, Sequence

TESTS_DIR = Path(__file__).resolve().parent.parent
REPO_ROOT = TESTS_DIR.parent
APPS = (
    "bcpretty", "checksumpretty", "datepretty", "diffpretty", "docpretty",
    "dupretty", "editpretty", "filepretty", "hexpretty", "jsonpretty",
    "logpretty", "mdpretty", "netpretty", "paintpretty", "prettybox",
    "prettyhub", "searchpretty", "sedpretty", "shellpretty", "shrinkpretty",
    "slidepretty", "tablepretty", "toppretty",
)


def repo_root() -> Path:
    return REPO_ROOT


def app_binary(name: str, *, native: bool | None = None) -> Path | None:
    """Return a runnable app binary, or None when it has not been built.

    native defaults to True on Windows and False elsewhere. Linux ELF binaries
    live at <app>/<app>; native Windows binaries at <app>/<app>.exe.
    """
    if native is None:
        native = os.name == "nt"
    suffix = ".exe" if native else ""
    candidate = REPO_ROOT / name / (name + suffix)
    executable = os.access(candidate, os.R_OK if native else os.X_OK)
    if candidate.is_file() and executable:
        if native == (os.name == "nt"):
            # Cross-format files cannot be executed on the current host.
            return candidate
    return None


def synthetic_env(base: Mapping[str, str] | None = None) -> dict[str, str]:
    """Environment that makes GUI apps ignore physical input during tests."""
    env = dict(os.environ if base is None else base)
    env["PRETTY_TEST_SYNTHETIC_ONLY"] = "1"
    return env


def clean_env(base: Mapping[str, str] | None = None) -> dict[str, str]:
    """Environment isolated from user config and injected test variables."""
    env = dict(os.environ if base is None else base)
    env.pop("PRETTY_TEST_SYNTHETIC_ONLY", None)
    env["PRETTYHUB_CONFIG_DIR"] = ""
    return env


@contextmanager
def temp_dir(prefix: str = "prettytest-", root: Path | str | None = None):
    """Temporary directory removed on exit, used for fixtures and outputs.

    root may select a workspace-local directory when an app's atomic writer
    is happier on the repository drive than on the system profile drive.
    """
    base = Path(root) if root is not None else None
    if base is not None:
        base.mkdir(parents=True, exist_ok=True)
    path = Path(tempfile.mkdtemp(prefix=prefix, dir=str(base) if base else None))
    try:
        yield path
    finally:
        shutil.rmtree(path, ignore_errors=True)


@dataclass
class Completed:
    returncode: int
    stdout: bytes
    stderr: bytes
    seconds: float

    @property
    def out(self) -> str:
        return self.stdout.decode("utf-8", "replace")

    @property
    def err(self) -> str:
        return self.stderr.decode("utf-8", "replace")


def run(args: Sequence[str | os.PathLike[str]], *, cwd: Path | None = None,
        env: Mapping[str, str] | None = None, timeout: float = 60.0,
        input_bytes: bytes | None = None) -> Completed:
    """Run a process to completion and capture exact stdout/stderr bytes."""
    argv = [str(a) for a in args]
    started = time.monotonic()
    proc = subprocess.run(argv, cwd=str(cwd) if cwd else None,
                          env=dict(env) if env is not None else None,
                          input=input_bytes, stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE, timeout=timeout)
    return Completed(proc.returncode, proc.stdout, proc.stderr,
                     time.monotonic() - started)


def popen(args: Sequence[str | os.PathLike[str]], *, cwd: Path | None = None,
          env: Mapping[str, str] | None = None,
          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL):
    """Start a background process (caller owns cleanup)."""
    return subprocess.Popen([str(a) for a in args], cwd=str(cwd) if cwd else None,
                            env=dict(env) if env is not None else None,
                            stdin=subprocess.DEVNULL, stdout=stdout, stderr=stderr)


def png_dimensions(path: Path) -> tuple[int, int]:
    """Read PNG IHDR dimensions; raises AssertionError for a missing/bad PNG."""
    data = Path(path).read_bytes()
    if len(data) < 24 or data[:8] != b"\x89PNG\r\n\x1a\n" or data[12:16] != b"IHDR":
        raise AssertionError(f"{path}: not a PNG")
    return struct.unpack(">II", data[16:24])


def assert_png(path: Path, min_bytes: int = 1000) -> tuple[int, int]:
    size = Path(path).stat().st_size
    if size < min_bytes:
        raise AssertionError(f"{path}: PNG is only {size} bytes")
    return png_dimensions(path)


class Checks:
    """Tiny assertion/report helper shared by test modules."""
    def __init__(self, name: str):
        self.name = name
        self.passed = 0
        self.failures: list[str] = []

    def ok(self, condition: bool, label: str) -> bool:
        if condition:
            self.passed += 1
        else:
            self.failures.append(label)
            print(f"FAIL [{self.name}] {label}", file=sys.stderr)
        return bool(condition)

    def eq(self, got, want, label: str) -> bool:
        return self.ok(got == want, f"{label}: got {got!r}, want {want!r}")

    def report(self) -> int:
        if self.failures:
            print(f"FAILED {self.name}: {self.passed} passed, {len(self.failures)} failed")
            return 1
        print(f"OK {self.name}: {self.passed} checks")
        return 0
