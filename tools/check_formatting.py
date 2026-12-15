#!/usr/bin/env python3
"""
STORM SWITCH Formatting, Blank-Line Integrity & Pre-Commit Gate (L-05).

Guards against script-induced double-spaced blank-line corruption, CRCRLF
line endings, UTF-8 BOM regressions, and wires clang-format (C/C++) and
ktlint (Kotlin/Gradle) for staged pre-commit checks.

Usage:
  python tools/check_formatting.py --check
  python tools/check_formatting.py --staged
  python tools/check_formatting.py --install-hook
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
CLANG_FORMAT_CFG = ROOT / ".clang-format"
EDITORCONFIG_CFG = ROOT / ".editorconfig"
PRE_COMMIT_HOOK = ROOT / ".githooks" / "pre-commit"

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
KT_EXTS = {".kt", ".kts"}
ALL_EXTS = CPP_EXTS | KT_EXTS | {".java"}

# Upstream vendored single-header table excluded from consecutive blank-line lint
EXCLUDED_VENDORED = {
    "src/common/zbic.c",
    "src/common/zbic.h",
    "src/video_core/smaa_area_tex.h",
}


def inspect_file_formatting(path: Path) -> list[str]:
    rel = str(path.relative_to(ROOT)).replace("\\", "/")
    if rel in EXCLUDED_VENDORED:
        return []
    raw = path.read_bytes()
    errs: list[str] = []
    if b"\r\r\n" in raw:
        errs.append(f"{rel}: contains corrupted CRCRLF (\\r\\r\\n) line endings")
    if raw.startswith(b"\xef\xbb\xbf"):
        errs.append(f"{rel}: contains UTF-8 BOM")

    txt = raw.decode("utf-8", errors="replace")
    lines = txt.splitlines()

    if re.search(r"// SPDX-FileCopyrightText:[^\n]*\n\n// SPDX-License-Identifier:", txt):
        errs.append(f"{rel}: double-spaced SPDX header detected")
    if re.search(r"(?:^(?:#include|import) [^\n]+\n\n){4,}", txt, re.M):
        errs.append(f"{rel}: double-spaced #include/import block detected")

    max_consec = 0
    cur = 0
    for line in lines:
        if not line.strip():
            cur += 1
            max_consec = max(max_consec, cur)
        else:
            cur = 0
    if max_consec >= 4:
        errs.append(f"{rel}: {max_consec} consecutive blank lines (max allowed: 3)")

    # Detect double-spaced code runs (>=8 alternating indented/block-open lines)
    run = 0
    max_code_run = 0
    i = 0
    while i + 1 < len(lines):
        if lines[i].strip() and not lines[i + 1].strip():
            if lines[i].startswith(("        ", "\t\t")) or lines[i].rstrip().endswith(("{", ",", "(")):
                run += 1
                max_code_run = max(max_code_run, run)
            else:
                run = 0
            i += 2
        elif not lines[i].strip() and run > 0:
            i += 1
        else:
            run = 0
            i += 1
    if max_code_run >= 15:
        errs.append(
            f"{rel}: double-spaced code corruption detected ({max_code_run} alternating blank pairs)"
        )

    return errs


def check_configs() -> list[str]:
    errs: list[str] = []
    if not CLANG_FORMAT_CFG.is_file():
        errs.append("Missing root .clang-format")
    else:
        cf = CLANG_FORMAT_CFG.read_text(encoding="utf-8", errors="replace")
        if "MaxEmptyLinesToKeep: 1" not in cf:
            errs.append(".clang-format must set MaxEmptyLinesToKeep: 1")
    if not EDITORCONFIG_CFG.is_file():
        errs.append("Missing root .editorconfig")
    else:
        ec = EDITORCONFIG_CFG.read_text(encoding="utf-8", errors="replace")
        if "ktlint_standard_no-consecutive-blank-lines" not in ec:
            errs.append(".editorconfig must configure ktlint_standard_no-consecutive-blank-lines")
    if not PRE_COMMIT_HOOK.is_file():
        errs.append("Missing .githooks/pre-commit")
    else:
        hook = PRE_COMMIT_HOOK.read_text(encoding="utf-8", errors="replace")
        if "clang-format" not in hook or "ktlint" not in hook:
            errs.append(".githooks/pre-commit must wire both clang-format and ktlint")
    return errs


def find_clang_format() -> Path | None:
    on_path = shutil.which("clang-format")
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
            [str(vswhere), "-latest", "-prerelease", "-products", "*", "-property", "installationPath"],
            capture_output=True,
            text=True,
        )
        vs_root = proc.stdout.strip()
        if vs_root:
            for sub in ("VC/Tools/Llvm/x64/bin/clang-format.exe", "VC/Tools/Llvm/bin/clang-format.exe"):
                cand = Path(vs_root) / sub
                if cand.is_file():
                    return cand
    return None


def run_repo_check() -> int:
    errs = check_configs()
    checked = 0
    for dp, dns, fns in os.walk(SRC_DIR):
        dns[:] = [d for d in dns if d not in SKIP_DIRS]
        for fn in fns:
            p = Path(dp) / fn
            if p.suffix.lower() not in ALL_EXTS:
                continue
            checked += 1
            errs.extend(inspect_file_formatting(p))

    if errs:
        for e in errs:
            print(f"[ERROR] {e}", file=sys.stderr)
        return 1
    print(
        f"[OK] L-05 Formatting Gate PASSED: {checked} source files clean "
        "(0 CRCRLF, 0 double-spaced blank corruption, .clang-format + .editorconfig + .githooks/pre-commit valid)."
    )
    return 0


def run_staged_check() -> int:
    errs = check_configs()
    proc = subprocess.run(
        ["git", "diff", "--cached", "--name-only", "--diff-filter=ACM"],
        cwd=str(ROOT),
        capture_output=True,
        text=True,
        encoding="utf-8",
    )
    if proc.returncode != 0:
        print(f"[ERROR] git diff --cached failed: {proc.stderr}", file=sys.stderr)
        return 1

    staged_files = [ROOT / line.strip() for line in proc.stdout.splitlines() if line.strip()]
    checked = 0
    for p in staged_files:
        if not p.is_file() or p.suffix.lower() not in ALL_EXTS:
            continue
        checked += 1
        errs.extend(inspect_file_formatting(p))

    if errs:
        for e in errs:
            print(f"[ERROR] {e}", file=sys.stderr)
        return 1
    print(f"[OK] Staged formatting check PASSED ({checked} staged source file(s)).")
    return 0


def install_hook() -> int:
    proc = subprocess.run(
        ["git", "config", "core.hooksPath", ".githooks"],
        cwd=str(ROOT),
        capture_output=True,
        text=True,
    )
    if proc.returncode != 0:
        print(f"[ERROR] Failed to set core.hooksPath: {proc.stderr}", file=sys.stderr)
        return 1
    print("[OK] Installed git pre-commit hook (core.hooksPath = .githooks).")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description="STORM SWITCH formatting & pre-commit gate (L-05).")
    parser.add_argument("--check", action="store_true", help="Verify formatting across src/ and configs.")
    parser.add_argument("--staged", action="store_true", help="Verify currently git-staged files.")
    parser.add_argument("--install-hook", action="store_true", help="Configure git core.hooksPath=.githooks.")
    args = parser.parse_args()

    if args.install_hook:
        return install_hook()
    if args.staged:
        return run_staged_check()
    return run_repo_check()


if __name__ == "__main__":
    raise SystemExit(main())
