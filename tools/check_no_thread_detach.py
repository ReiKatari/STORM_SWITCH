#!/usr/bin/env python3
"""
STORM SWITCH Thread Detach Prohibition & Clang-Tidy Runner (L-04).

Enforces:
  1. Zero `.detach()` / `->detach()` calls across all C/C++ sources under src/
     (strips C/C++ comments and string literals to avoid false positives).
  2. Root .clang-tidy configuration exists and enables bugprone-* checks.
  3. Optional --run-clang-tidy mode runs LLVM clang-tidy (auto-discovered via
     vswhere / NDK / PATH) using build_ninja/compile_commands.json on specified
     files at BelowNormal priority.

Usage:
  python tools/check_no_thread_detach.py --check
  python tools/check_no_thread_detach.py --run-clang-tidy src/core/debugger/debugger.cpp src/core/hle/service/services.cpp
"""

from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC_DIR = ROOT / "src"
CLANG_TIDY_CFG = ROOT / ".clang-tidy"
COMPILE_COMMANDS_DIR = ROOT / "build_ninja"

SKIP_DIRS = {
    ".git",
    ".cache",
    "build",
    "build_ninja",
    "build_ninja_avx2",
    ".cxx",
    ".gradle",
    "externals",
    "dynarmic",
}
CPP_EXTS = {".cpp", ".cc", ".cxx", ".c", ".h", ".hpp"}
DETACH_CALL_RE = re.compile(r"(?:\.|->)\s*detach\s*\(\s*\)")


def strip_comments_and_strings(text: str) -> str:
    out: list[str] = []
    i = 0
    n = len(text)
    while i < n:
        ch = text[i]
        if ch == '"':
            out.append('""')
            i += 1
            while i < n:
                if text[i] == "\\" and i + 1 < n:
                    i += 2
                    continue
                if text[i] == '"':
                    i += 1
                    break
                if text[i] == "\n":
                    out.append("\n")
                i += 1
            continue
        if ch == "'":
            out.append("''")
            i += 1
            while i < n:
                if text[i] == "\\" and i + 1 < n:
                    i += 2
                    continue
                if text[i] == "'":
                    i += 1
                    break
                i += 1
            continue
        if ch == "/" and i + 1 < n and text[i + 1] == "/":
            while i < n and text[i] != "\n":
                i += 1
            continue
        if ch == "/" and i + 1 < n and text[i + 1] == "*":
            i += 2
            while i + 1 < n and not (text[i] == "*" and text[i + 1] == "/"):
                if text[i] == "\n":
                    out.append("\n")
                i += 1
            i += 2
            continue
        out.append(ch)
        i += 1
    return "".join(out)


def check_no_detach() -> list[str]:
    errors: list[str] = []

    if not CLANG_TIDY_CFG.is_file():
        errors.append(f"Missing root .clang-tidy configuration: {CLANG_TIDY_CFG}")
    else:
        cfg_txt = CLANG_TIDY_CFG.read_text(encoding="utf-8", errors="replace")
        if "bugprone-*" not in cfg_txt:
            errors.append(".clang-tidy must enable bugprone-* checks")

    checked_files = 0
    for dp, dns, fns in os.walk(SRC_DIR):
        dns[:] = [d for d in dns if d not in SKIP_DIRS]
        for fn in fns:
            p = Path(dp) / fn
            if p.suffix.lower() not in CPP_EXTS:
                continue
            checked_files += 1
            raw = p.read_text(encoding="utf-8", errors="replace")
            if "detach" not in raw:
                continue
            stripped = strip_comments_and_strings(raw)
            rel = str(p.relative_to(ROOT)).replace("\\", "/")
            for idx, line in enumerate(stripped.splitlines(), 1):
                if DETACH_CALL_RE.search(line):
                    errors.append(
                        f"Forbidden .detach() call at {rel}:{idx}: use owned std::jthread / worker pool instead"
                    )

    if not errors:
        print(
            f"[OK] L-04 No-Detach & Clang-Tidy Gate PASSED: {checked_files} C/C++ files checked, "
            "0 .detach() calls, .clang-tidy (bugprone-*) present."
        )
    return errors


def find_clang_tidy() -> Path | None:
    on_path = shutil.which("clang-tidy")
    if on_path:
        return Path(on_path)

    vswhere = (
        Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"))
        / "Microsoft Visual Studio"
        / "Installer"
        / "vswhere.exe"
    )
    if vswhere.is_file():
        proc = subprocess.run(
            [
                str(vswhere),
                "-latest",
                "-prerelease",
                "-products",
                "*",
                "-property",
                "installationPath",
            ],
            capture_output=True,
            text=True,
        )
        vs_root = proc.stdout.strip()
        if vs_root:
            for sub in (
                "VC/Tools/Llvm/x64/bin/clang-tidy.exe",
                "VC/Tools/Llvm/bin/clang-tidy.exe",
            ):
                cand = Path(vs_root) / sub
                if cand.is_file():
                    return cand

    local_app = os.environ.get("LOCALAPPDATA", "")
    if local_app:
        ndk_root = Path(local_app) / "Android" / "Sdk" / "ndk"
        if ndk_root.is_dir():
            for cand in sorted(
                ndk_root.glob("*/toolchains/llvm/prebuilt/*/bin/clang-tidy.exe"),
                reverse=True,
            ):
                if cand.is_file():
                    return cand
    return None


def run_clang_tidy(files: list[str]) -> int:
    exe = find_clang_tidy()
    if exe is None:
        print("[ERROR] clang-tidy executable not found via PATH, vswhere, or Android NDK.", file=sys.stderr)
        return 1
    if not (COMPILE_COMMANDS_DIR / "compile_commands.json").is_file():
        print(f"[ERROR] Missing compile_commands.json in {COMPILE_COMMANDS_DIR}", file=sys.stderr)
        return 1

    abs_files = [str((ROOT / f).resolve()) for f in files]
    cmd = [
        str(exe),
        f"-p={COMPILE_COMMANDS_DIR}",
        f"--config-file={CLANG_TIDY_CFG}",
        "--quiet",
        *abs_files,
    ]
    creationflags = getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS", 0)
    proc = subprocess.run(
        cmd,
        cwd=str(ROOT),
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        creationflags=creationflags,
    )
    if proc.stdout.strip():
        print(proc.stdout.strip())
    if proc.stderr.strip():
        print(proc.stderr.strip(), file=sys.stderr)
    return proc.returncode


def main() -> int:
    parser = argparse.ArgumentParser(
        description="STORM SWITCH thread .detach() prohibition and clang-tidy runner (L-04)."
    )
    parser.add_argument(
        "--check",
        action="store_true",
        help="Verify 0 .detach() calls in src/ and valid .clang-tidy configuration.",
    )
    parser.add_argument(
        "--run-clang-tidy",
        nargs="+",
        metavar="FILE",
        help="Run clang-tidy with root .clang-tidy on one or more repo-relative C++ files.",
    )
    args = parser.parse_args()

    rc = 0
    if args.check or not args.run_clang_tidy:
        errs = check_no_detach()
        if errs:
            for e in errs:
                print(f"[ERROR] {e}", file=sys.stderr)
            return 1

    if args.run_clang_tidy:
        rc = run_clang_tidy(args.run_clang_tidy)
    return rc


if __name__ == "__main__":
    raise SystemExit(main())
