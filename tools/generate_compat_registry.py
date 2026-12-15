#!/usr/bin/env python3
"""
STORM SWITCH Compatibility Registry Generator & Validator (L-01).

Single source of truth: src/common/compat_registry.json
Generates:
  - src/common/compat_registry_data.inc  (constexpr sorted table for O(log N) C++ lookup)
  - src/android/app/src/main/assets/compat_registry.json  (byte-exact synced Android asset)

Usage:
  python tools/generate_compat_registry.py          # Validate and regenerate outputs
  python tools/generate_compat_registry.py --check  # Fail-closed drift & schema check
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC_JSON = ROOT / "src" / "common" / "compat_registry.json"
OUT_INC = ROOT / "src" / "common" / "compat_registry_data.inc"
ANDROID_ASSET = (
    ROOT / "src" / "android" / "app" / "src" / "main" / "assets" / "compat_registry.json"
)

HEX16_RE = re.compile(r"^[0-9A-F]{16}$")
FORBIDDEN_DASHES = ("\u2012", "\u2013", "\u2014", "\u2015")
ALLOWED_PLATFORMS = {"switch1", "switch2"}
ALLOWED_TURNIP_HINTS = {"nolrz", "sysmem", "gmem", "nobin", "noubwc", "flushall", "syncdraw"}
ALLOWED_INI_GROUPS = {
    "wonder",
    "mr_kb",
    "mr_soh",
    "d2r",
    "absolum",
    "unravel2",
    "darkest_dungeon",
}


def check_no_forbidden_dashes(obj: object, path: str = "root") -> None:
    if isinstance(obj, str):
        for ch in FORBIDDEN_DASHES:
            if ch in obj:
                raise ValueError(f"{path}: contains forbidden dash U+{ord(ch):04X}")
    elif isinstance(obj, list):
        for idx, item in enumerate(obj):
            check_no_forbidden_dashes(item, f"{path}[{idx}]")
    elif isinstance(obj, dict):
        for k, v in obj.items():
            check_no_forbidden_dashes(k, f"{path}.{k}")
            check_no_forbidden_dashes(v, f"{path}.{k}")


def parse_base_tid(raw: object, ctx: str) -> int:
    if not isinstance(raw, str) or not HEX16_RE.match(raw):
        raise ValueError(f"{ctx}: expected 16 uppercase hex chars, got {raw!r}")
    val = int(raw, 16)
    if (val & 0x1FFF) != 0:
        raise ValueError(
            f"{ctx}: title_id {raw} must be a base program ID (low 13 bits zero)"
        )
    return val


def validate_registry(data: object) -> tuple[dict[str, int], list[tuple[int, int, str]]]:
    if not isinstance(data, dict):
        raise ValueError("Root JSON value must be an object")
    if data.get("schema_version") != 1:
        raise ValueError(f"Unsupported schema_version: {data.get('schema_version')!r}")
    check_no_forbidden_dashes(data)

    quirk_defs = data.get("quirk_definitions")
    if not isinstance(quirk_defs, dict) or not quirk_defs:
        raise ValueError("'quirk_definitions' must be a non-empty object")

    quirk_bits: dict[str, int] = {}
    used_bits: set[int] = set()
    for name, meta in quirk_defs.items():
        if not isinstance(name, str) or not re.match(r"^[A-Z][A-Za-z0-9_]+$", name):
            raise ValueError(f"Invalid quirk identifier: {name!r}")
        if not isinstance(meta, dict):
            raise ValueError(f"quirk_definitions.{name}: must be an object")
        bit = meta.get("bit")
        if not isinstance(bit, int) or not (0 <= bit < 64):
            raise ValueError(f"quirk_definitions.{name}.bit: must be int in [0, 63]")
        if bit in used_bits:
            raise ValueError(f"quirk_definitions.{name}: duplicate bit {bit}")
        used_bits.add(bit)
        quirk_bits[name] = bit

    profiles = data.get("profiles")
    if not isinstance(profiles, list) or not profiles:
        raise ValueError("'profiles' must be a non-empty list")

    seen_tids: dict[int, str] = {}
    expanded_entries: list[tuple[int, int, str]] = []

    for idx, prof in enumerate(profiles):
        ctx = f"profiles[{idx}]"
        if not isinstance(prof, dict):
            raise ValueError(f"{ctx}: must be an object")
        name = prof.get("name")
        if not isinstance(name, str) or not name.strip():
            raise ValueError(f"{ctx}.name: must be a non-empty string")
        platform = prof.get("platform")
        if platform not in ALLOWED_PLATFORMS:
            raise ValueError(f"{ctx}.platform: invalid {platform!r}")

        tids = [parse_base_tid(prof.get("title_id"), f"{ctx}.title_id")]
        alts = prof.get("alt_title_ids", [])
        if not isinstance(alts, list):
            raise ValueError(f"{ctx}.alt_title_ids: must be a list")
        for a_idx, alt in enumerate(alts):
            tids.append(parse_base_tid(alt, f"{ctx}.alt_title_ids[{a_idx}]"))

        for tid in tids:
            if platform == "switch2" and (tid >> 48) != 0x0400:
                raise ValueError(
                    f"{ctx}: switch2 profile has non-0400 TID {tid:016X}"
                )
            if platform == "switch1" and (tid >> 48) != 0x0100:
                raise ValueError(
                    f"{ctx}: switch1 profile has non-0100 TID {tid:016X}"
                )

        quirks = prof.get("quirks")
        if not isinstance(quirks, list):
            raise ValueError(f"{ctx}.quirks: must be a list")
        mask = 0
        seen_q: set[str] = set()
        for q in quirks:
            if not isinstance(q, str) or q not in quirk_bits:
                raise ValueError(f"{ctx}.quirks: unknown quirk {q!r}")
            if q in seen_q:
                raise ValueError(f"{ctx}.quirks: duplicate quirk {q!r}")
            seen_q.add(q)
            mask |= 1 << quirk_bits[q]

        if "Nx2AutoFrameAheadOff" in seen_q and "Nx2AutoFrameAheadOn" in seen_q:
            raise ValueError(
                f"{ctx}: contradictory Nx2AutoFrameAheadOff + Nx2AutoFrameAheadOn"
            )

        hints = prof.get("turnip_debug_hints")
        if hints is not None:
            if not isinstance(hints, list) or not all(
                isinstance(h, str) and h in ALLOWED_TURNIP_HINTS for h in hints
            ):
                raise ValueError(f"{ctx}.turnip_debug_hints: invalid value {hints!r}")

        ini_group = prof.get("ini_sanitize_group")
        if ini_group is not None and ini_group not in ALLOWED_INI_GROUPS:
            raise ValueError(f"{ctx}.ini_sanitize_group: unknown group {ini_group!r}")

        del_stale = prof.get("delete_stale_ini")
        if del_stale is not None and not isinstance(del_stale, bool):
            raise ValueError(f"{ctx}.delete_stale_ini: must be bool")

        for tid in tids:
            if tid in seen_tids:
                raise ValueError(
                    f"Duplicate base Title ID {tid:016X} in {name!r} and {seen_tids[tid]!r}"
                )
            seen_tids[tid] = name
            expanded_entries.append((tid, mask, name))

    # Validate isolation invariants against expanded map
    tid_to_mask = {tid: mask for tid, mask, _ in expanded_entries}
    invariants = data.get("isolation_invariants", [])
    if not isinstance(invariants, list) or not invariants:
        raise ValueError("'isolation_invariants' must be a non-empty list")

    for idx, inv in enumerate(invariants):
        ctx = f"isolation_invariants[{idx}]"
        if not isinstance(inv, dict):
            raise ValueError(f"{ctx}: must be an object")
        inv_name = inv.get("name", ctx)
        inv_tids = inv.get("title_ids", [])
        must_have = inv.get("must_have", [])
        must_not_have = inv.get("must_not_have", [])
        for raw_tid in inv_tids:
            tid = parse_base_tid(raw_tid, f"{ctx}.title_ids")
            actual_mask = tid_to_mask.get(tid, 0)
            for q in must_have:
                if q not in quirk_bits:
                    raise ValueError(f"{ctx}: unknown must_have quirk {q!r}")
                if (actual_mask & (1 << quirk_bits[q])) == 0:
                    raise ValueError(
                        f"Invariant failed ({inv_name}): {tid:016X} missing quirk {q}"
                    )
            for q in must_not_have:
                if q not in quirk_bits:
                    raise ValueError(f"{ctx}: unknown must_not_have quirk {q!r}")
                if (actual_mask & (1 << quirk_bits[q])) != 0:
                    raise ValueError(
                        f"Invariant failed ({inv_name}): {tid:016X} must NOT have quirk {q}"
                    )

    expanded_entries.sort(key=lambda item: item[0])
    return quirk_bits, expanded_entries


def render_inc(quirk_bits: dict[str, int], entries: list[tuple[int, int, str]]) -> str:
    lines: list[str] = [
        "// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT",
        "// SPDX-License-Identifier: GPL-3.0-or-later",
        "//",
        "// AUTO-GENERATED by tools/generate_compat_registry.py from src/common/compat_registry.json",
        "// DO NOT EDIT DIRECTLY. Edit src/common/compat_registry.json and re-run the generator.",
        "",
        "enum class Quirk : u64 {",
    ]
    for name, bit in sorted(quirk_bits.items(), key=lambda kv: kv[1]):
        lines.append(f"    {name} = 1ULL << {bit},")
    lines.append("};")
    lines.append("")
    lines.append(
        f"inline constexpr std::array<ProfileEntry, {len(entries)}> kCompatRegistryEntries = {{{{"
    )
    for tid, mask, name in entries:
        safe_name = name.replace("\\", "\\\\").replace('"', '\\"')
        lines.append(f'    {{0x{tid:016X}ULL, 0x{mask:016X}ULL, "{safe_name}"}},')
    lines.append("}};")
    lines.append("")
    return "\n".join(lines)


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Validate and generate STORM SWITCH compatibility registry tables."
    )
    parser.add_argument(
        "--check",
        action="store_true",
        help="Verify generated C++ include and Android asset are up-to-date without writing.",
    )
    args = parser.parse_args()

    raw_json_bytes = SRC_JSON.read_bytes()
    data = json.loads(raw_json_bytes.decode("utf-8"))
    quirk_bits, entries = validate_registry(data)
    inc_text = render_inc(quirk_bits, entries)
    inc_bytes = inc_text.encode("utf-8")

    if args.check:
        errors: list[str] = []
        if not OUT_INC.exists() or OUT_INC.read_bytes() != inc_bytes:
            errors.append(
                f"{OUT_INC} is out of date; run: python tools/generate_compat_registry.py"
            )
        if not ANDROID_ASSET.exists() or ANDROID_ASSET.read_bytes() != raw_json_bytes:
            errors.append(
                f"{ANDROID_ASSET} differs from {SRC_JSON}; run: python tools/generate_compat_registry.py"
            )
        if errors:
            for err in errors:
                print(f"[ERROR] {err}", file=sys.stderr)
            return 1
        print(
            f"[OK] compat_registry verified: {len(quirk_bits)} quirks, "
            f"{len(entries)} base Title IDs, {len(data['isolation_invariants'])} invariants."
        )
        return 0

    OUT_INC.write_bytes(inc_bytes)
    ANDROID_ASSET.parent.mkdir(parents=True, exist_ok=True)
    ANDROID_ASSET.write_bytes(raw_json_bytes)
    print(
        f"[OK] Generated {OUT_INC.relative_to(ROOT)} and synced "
        f"{ANDROID_ASSET.relative_to(ROOT)} ({len(quirk_bits)} quirks, {len(entries)} Title IDs)."
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
