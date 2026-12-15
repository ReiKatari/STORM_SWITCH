#!/usr/bin/env python3
"""
STORM SWITCH Source File Modularity & 1500-Line CI Limit Gate (L-02).

Enforces a hard 1500-line ceiling on all source files under src/ with a
strictly downward-only ratchet baseline for pre-existing legacy/upstream files:
  - Any file NOT in tools/file_line_limits_baseline.json MUST have <= 1500 lines.
  - Any file IN the baseline MUST NOT grow beyond its recorded ceiling.
  - Decomposed STORM UI monoliths (main_window.cpp, storm_i18n_dict.h,
    storm_games_world_dialog.cpp, configure_input_player_widget.cpp and their
    split modules) are forbidden from appearing in the baseline.

Usage:
  python tools/check_file_line_limits.py --check
  python tools/check_file_line_limits.py --update-baseline
"""

from __future__ import annotations

import argparse
import json
import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC_DIR = ROOT / "src"
BASELINE_PATH = ROOT / "tools" / "file_line_limits_baseline.json"

MAX_LINES = 1500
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
SOURCE_EXTS = {".cpp", ".cc", ".cxx", ".c", ".h", ".hpp", ".kt", ".java"}

# Permanently graduated L-02 modules: must NEVER re-enter the legacy baseline
FORBIDDEN_IN_BASELINE_PREFIXES = (
    "src/storm_switch/common/storm_i18n_dict",
    "src/storm_switch/storm_games_world_",
    "src/storm_switch/configuration/configure_input_player_widget",
    "src/storm_switch/main_window.cpp",
    "src/storm_switch/main_window_applets.cpp",
    "src/storm_switch/main_window_boot.cpp",
    "src/storm_switch/main_window_connections.cpp",
    "src/storm_switch/main_window_dialogs.cpp",
    "src/storm_switch/main_window_gamelist_actions.cpp",
    "src/storm_switch/main_window_menus.cpp",
    "src/storm_switch/main_window_statusbar.cpp",
    "src/storm_switch/main_window_theme_tray.cpp",
    "src/storm_switch/main_window_updates.cpp",
)


def scan_source_line_counts() -> dict[str, int]:
    counts: dict[str, int] = {}
    for dp, dns, fns in os.walk(SRC_DIR):
        dns[:] = [d for d in dns if d not in SKIP_DIRS]
        for fn in fns:
            p = Path(dp) / fn
            if p.suffix.lower() not in SOURCE_EXTS:
                continue
            rel = str(p.relative_to(ROOT)).replace("\\", "/")
            with p.open("rb") as fh:
                counts[rel] = sum(1 for _ in fh)
    return counts


def is_forbidden_in_baseline(rel: str) -> bool:
    return any(rel.startswith(pref) for pref in FORBIDDEN_IN_BASELINE_PREFIXES)


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Enforce 1500-line file size budget with downward ratchet baseline (L-02)."
    )
    parser.add_argument(
        "--check",
        action="store_true",
        help="Validate all source files against the 1500-line limit and ratchet baseline.",
    )
    parser.add_argument(
        "--update-baseline",
        action="store_true",
        help="Regenerate tools/file_line_limits_baseline.json from current legacy >1500-line files.",
    )
    args = parser.parse_args()

    counts = scan_source_line_counts()

    if args.update_baseline:
        oversized = {
            rel: n for rel, n in sorted(counts.items()) if n > MAX_LINES
        }
        forbidden_hits = [rel for rel in oversized if is_forbidden_in_baseline(rel)]
        if forbidden_hits:
            print(
                f"[ERROR] Graduated L-02 modules exceed {MAX_LINES} lines: {forbidden_hits}",
                file=sys.stderr,
            )
            return 1
        payload = {
            "schema_version": 1,
            "max_lines": MAX_LINES,
            "description": (
                "Downward-only ratchet baseline for legacy/upstream source files exceeding "
                "1500 lines. New files and graduated L-02 modules must remain <= 1500 lines."
            ),
            "legacy_ceilings": oversized,
        }
        BASELINE_PATH.write_text(
            json.dumps(payload, indent=2, sort_keys=False) + "\n",
            encoding="utf-8",
            newline="\n",
        )
        print(
            f"[OK] Wrote {BASELINE_PATH.relative_to(ROOT)} "
            f"({len(oversized)} legacy files > {MAX_LINES} lines out of {len(counts)} total files)."
        )
        return 0

    if not BASELINE_PATH.is_file():
        print(
            f"[ERROR] Baseline file missing: {BASELINE_PATH}. Run with --update-baseline first.",
            file=sys.stderr,
        )
        return 1

    baseline_data = json.loads(BASELINE_PATH.read_text(encoding="utf-8"))
    if baseline_data.get("max_lines") != MAX_LINES:
        print(
            f"[ERROR] Baseline max_lines mismatch: expected {MAX_LINES}, got {baseline_data.get('max_lines')}",
            file=sys.stderr,
        )
        return 1

    ceilings: dict[str, int] = baseline_data.get("legacy_ceilings", {})
    errors: list[str] = []

    for rel in sorted(ceilings):
        if is_forbidden_in_baseline(rel):
            errors.append(
                f"Graduated L-02 file {rel} must NOT appear in legacy baseline"
            )
        if rel not in counts:
            errors.append(
                f"Stale baseline entry (file removed): {rel}; run --update-baseline"
            )
        elif counts[rel] <= MAX_LINES:
            errors.append(
                f"Graduated file still in baseline ({counts[rel]} <= {MAX_LINES} lines): {rel}; "
                "run --update-baseline to ratchet down"
            )

    for rel, n in sorted(counts.items()):
        if n <= MAX_LINES:
            continue
        if rel not in ceilings:
            errors.append(
                f"NEW MONOLITH VIOLATION: {rel} has {n} lines (limit {MAX_LINES})"
            )
        elif n > ceilings[rel]:
            errors.append(
                f"LEGACY RATCHET VIOLATION: {rel} grew to {n} lines (ceiling {ceilings[rel]})"
            )

    if errors:
        for err in errors:
            print(f"[ERROR] {err}", file=sys.stderr)
        return 1

    over_4k = [rel for rel, n in counts.items() if n > 4000]
    storm_ui_over_1500 = [
        rel for rel, n in counts.items()
        if rel.startswith("src/storm_switch/") and n > MAX_LINES
    ]
    print(
        f"[OK] L-02 Line-Limit Gate PASSED: {len(counts)} source files checked, "
        f"0 new monoliths > {MAX_LINES}L, 0 ratchet regressions "
        f"({len(ceilings)} legacy baseline entries, {len(over_4k)} legacy >4000L, "
        f"{len(storm_ui_over_1500)} legacy in src/storm_switch/)."
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
