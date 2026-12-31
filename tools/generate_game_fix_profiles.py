#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
# SPDX-License-Identifier: GPL-3.0-or-later

"""
Generates synchronized GameFix profile artifacts for both C++ and Android
from the single canonical JSON source:
  src/core/hle/service/game_fix_profiles.json

Outputs:
  1. src/android/app/src/main/assets/game_fix_profiles.json
     Minified UTF-8 JSON asset loaded lazily by GameFixDatabase.kt.
  2. src/core/hle/service/game_fix_profiles_data.inc
     Zlib-compressed UTF-8 JSON byte array loaded lazily by game_fix_profiles.cpp.

Usage:
  python tools/generate_game_fix_profiles.py          # Generate/update outputs
  python tools/generate_game_fix_profiles.py --check  # Verify outputs match source
"""

from __future__ import annotations

import argparse
import hashlib
import json
import pathlib
import sys
import zlib

REPO_ROOT = pathlib.Path(__file__).resolve().parent.parent
SOURCE_JSON = REPO_ROOT / "src" / "core" / "hle" / "service" / "game_fix_profiles.json"
ANDROID_ASSET = REPO_ROOT / "src" / "android" / "app" / "src" / "main" / "assets" / "game_fix_profiles.json"
CPP_DATA_INC = REPO_ROOT / "src" / "core" / "hle" / "service" / "game_fix_profiles_data.inc"
CPP_BIN_INC = REPO_ROOT / "src" / "core" / "hle" / "service" / "game_fix_profiles_bin.inc"

ALLOWED_VENDORS = {"nvidia", "amd", "intel", "adreno", "mali", "xclipse", "other"}
FORBIDDEN_DASHES = ("\u2012", "\u2013", "\u2014", "\u2015")


def parse_hex_u64(value: object, context: str) -> int:
    if isinstance(value, int):
        if 0 <= value <= 0xFFFFFFFFFFFFFFFF:
            return value
        raise ValueError(f"{context}: integer out of u64 range: {value}")
    if isinstance(value, str):
        s = value.strip()
        if s.lower().startswith("0x"):
            s = s[2:]
        if not s or len(s) > 16:
            raise ValueError(f"{context}: invalid hex title id: {value!r}")
        return int(s, 16)
    raise ValueError(f"{context}: expected hex string or int, got {type(value).__name__}")


def validate_database(data: object) -> dict:
    if not isinstance(data, dict):
        raise ValueError("Root JSON value must be an object")
    if data.get("schema_version") != 1:
        raise ValueError(f"Unsupported schema_version: {data.get('schema_version')!r}")
    profiles = data.get("profiles")
    if not isinstance(profiles, list) or not profiles:
        raise ValueError("'profiles' must be a non-empty list")

    for idx, profile in enumerate(profiles):
        ctx = f"profiles[{idx}]"
        if not isinstance(profile, dict):
            raise ValueError(f"{ctx}: must be an object")
        parse_hex_u64(profile.get("title_id"), f"{ctx}.title_id")
        for req_str in ("game_name", "issues_ru", "issues_en", "fixes_ru", "fixes_en"):
            val = profile.get(req_str)
            if not isinstance(val, str):
                raise ValueError(f"{ctx}.{req_str}: must be a string")
            for dash in FORBIDDEN_DASHES:
                if dash in val:
                    raise ValueError(f"{ctx}.{req_str}: contains forbidden dash U+{ord(dash):04X}")

        ini = profile.get("ini_settings", {})
        if not isinstance(ini, dict) or not all(
            isinstance(k, str) and isinstance(v, str) for k, v in ini.items()
        ):
            raise ValueError(f"{ctx}.ini_settings: must be object<string, string>")

        alts = profile.get("alt_title_ids", [])
        if not isinstance(alts, list):
            raise ValueError(f"{ctx}.alt_title_ids: must be a list")
        for a_idx, alt in enumerate(alts):
            parse_hex_u64(alt, f"{ctx}.alt_title_ids[{a_idx}]")

        vo = profile.get("vendor_overrides", {})
        if not isinstance(vo, dict):
            raise ValueError(f"{ctx}.vendor_overrides: must be an object")
        for vendor, kv in vo.items():
            if vendor not in ALLOWED_VENDORS:
                raise ValueError(f"{ctx}.vendor_overrides: unknown vendor {vendor!r}")
            if not isinstance(kv, dict) or not all(
                isinstance(k, str) and isinstance(v, str) for k, v in kv.items()
            ):
                raise ValueError(f"{ctx}.vendor_overrides[{vendor!r}]: must be object<string, string>")

        vps = profile.get("version_patches", [])
        if not isinstance(vps, list):
            raise ValueError(f"{ctx}.version_patches: must be a list")
        for vp_idx, vp in enumerate(vps):
            vctx = f"{ctx}.version_patches[{vp_idx}]"
            if not isinstance(vp, dict):
                raise ValueError(f"{vctx}: must be an object")
            for k in ("version_tag", "main_build_id", "notes_ru", "notes_en"):
                if not isinstance(vp.get(k), str):
                    raise ValueError(f"{vctx}.{k}: must be a string")
            fps = vp.get("supported_fps_targets")
            if not isinstance(fps, list) or not all(isinstance(x, int) and x >= 0 for x in fps):
                raise ValueError(f"{vctx}.supported_fps_targets: must be list<uint>")
            for off_k in (
                "timing_world_clock_offset",
                "render_scale_site_offset",
                "dynamic_res_multiplier_offset",
            ):
                parse_hex_u64(vp.get(off_k, 0), f"{vctx}.{off_k}")

    return data


def format_cpp_inc(raw_json_bytes: bytes, sha256_hex: str, profile_count: int) -> str:
    compressed = zlib.compress(raw_json_bytes, level=9)
    lines = [
        "// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT",
        "// SPDX-License-Identifier: GPL-3.0-or-later",
        "//",
        "// AUTO-GENERATED FILE - DO NOT EDIT DIRECTLY.",
        "// Source: src/core/hle/service/game_fix_profiles.json",
        "// Generator: python tools/generate_game_fix_profiles.py",
        f"// Profiles: {profile_count}",
        f"// Source JSON SHA-256: {sha256_hex}",
        f"// Uncompressed size: {len(raw_json_bytes)} bytes, Zlib size: {len(compressed)} bytes",
        "",
        f"constexpr std::size_t kGameFixProfilesJsonRawSize = {len(raw_json_bytes)}u;",
        f"constexpr std::size_t kGameFixProfilesJsonZlibSize = {len(compressed)}u;",
        "constexpr unsigned char kGameFixProfilesJsonZlib[] = {",
    ]
    chunk_size = 16
    for offset in range(0, len(compressed), chunk_size):
        chunk = compressed[offset : offset + chunk_size]
        hex_bytes = ", ".join(f"0x{b:02X}" for b in chunk)
        comma = "," if offset + chunk_size < len(compressed) else ""
        lines.append(f"    {hex_bytes}{comma}")
    lines.append("};")
    lines.append("")
    return "\n".join(lines)


def _pack_str(s: str) -> bytes:
    raw = s.encode("utf-8")
    return len(raw).to_bytes(4, "little") + raw


def build_sgfp_binary(data: dict) -> bytes:
    import struct

    records = bytearray()
    index_pairs: list[tuple[int, int]] = []
    for p in data["profiles"]:
        rel_off = len(records)
        tid = parse_hex_u64(p["title_id"], "sgfp.title_id")
        records.extend(struct.pack("<Q", tid))
        for k in ("game_name", "issues_ru", "issues_en", "fixes_ru", "fixes_en"):
            records.extend(_pack_str(p.get(k, "")))
        ini = p.get("ini_settings", {})
        records.extend(struct.pack("<I", len(ini)))
        for k, v in sorted(ini.items()):
            records.extend(_pack_str(k))
            records.extend(_pack_str(v))
        alts = [parse_hex_u64(a, "sgfp.alt") for a in p.get("alt_title_ids", [])]
        records.extend(struct.pack("<I", len(alts)))
        for a in alts:
            records.extend(struct.pack("<Q", a))
        vo = p.get("vendor_overrides", {})
        records.extend(struct.pack("<I", len(vo)))
        for vendor, kv in sorted(vo.items()):
            records.extend(_pack_str(vendor))
            records.extend(struct.pack("<I", len(kv)))
            for k, v in sorted(kv.items()):
                records.extend(_pack_str(k))
                records.extend(_pack_str(v))
        index_pairs.append((tid, rel_off))
        for a in alts:
            index_pairs.append((a, rel_off))
    index_pairs.sort(key=lambda x: x[0])
    index_bytes = bytearray()
    for tid, off in index_pairs:
        index_bytes.extend(struct.pack("<QII", tid, off, 0))
    header_size = 32
    index_offset = header_size
    records_offset = header_size + len(index_bytes)
    payload = bytes(index_bytes) + bytes(records)
    crc = zlib.crc32(payload) & 0xFFFFFFFF
    total_size = header_size + len(payload)
    header = struct.pack(
        "<IIIIIIII",
        0x50464753,
        1,
        len(data["profiles"]),
        len(index_pairs),
        index_offset,
        records_offset,
        crc,
        total_size,
    )
    return header + payload


def format_cpp_bin_inc(blob: bytes, sha256_hex: str, profile_count: int) -> str:
    lines = [
        "// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT",
        "// SPDX-License-Identifier: GPL-3.0-or-later",
        "//",
        "// AUTO-GENERATED FILE - DO NOT EDIT DIRECTLY.",
        "// Source: src/core/hle/service/game_fix_profiles.json",
        "// Generator: python tools/generate_game_fix_profiles.py",
        f"// Format: SGFP v1 binary registry ({profile_count} profiles, {len(blob)} bytes)",
        f"// Source JSON SHA-256: {sha256_hex}",
        "",
        f"constexpr std::size_t kGameFixProfilesBinSize = {len(blob)}u;",
        "constexpr unsigned char kGameFixProfilesBin[] = {",
    ]
    chunk_size = 16
    for offset in range(0, len(blob), chunk_size):
        chunk = blob[offset : offset + chunk_size]
        hex_bytes = ", ".join(f"0x{b:02X}" for b in chunk)
        comma = "," if offset + chunk_size < len(blob) else ""
        lines.append(f"    {hex_bytes}{comma}")
    lines.append("};")
    lines.append("")
    return "\n".join(lines)


def main() -> int:
    parser = argparse.ArgumentParser(description="Generate C++ and Android GameFix profile artifacts.")
    parser.add_argument(
        "--check",
        action="store_true",
        help="Verify generated files are up-to-date without modifying them.",
    )
    args = parser.parse_args()

    if not SOURCE_JSON.is_file():
        print(f"ERROR: Source JSON not found: {SOURCE_JSON}", file=sys.stderr)
        return 1

    raw_source = SOURCE_JSON.read_text(encoding="utf-8")
    data = validate_database(json.loads(raw_source))

    # Minified canonical JSON shared by both Android AssetManager and C++ zlib payload
    minified_str = json.dumps(data, ensure_ascii=False, separators=(",", ":"))
    minified_bytes = minified_str.encode("utf-8")
    sha256_hex = hashlib.sha256(minified_bytes).hexdigest()
    cpp_inc_str = format_cpp_inc(minified_bytes, sha256_hex, len(data["profiles"]))
    cpp_inc_bytes = cpp_inc_str.encode("utf-8")
    sgfp_blob = build_sgfp_binary(data)
    cpp_bin_bytes = format_cpp_bin_inc(sgfp_blob, sha256_hex, len(data["profiles"])).encode("utf-8")

    if args.check:
        mismatches = []
        if not ANDROID_ASSET.is_file() or ANDROID_ASSET.read_bytes() != minified_bytes:
            mismatches.append(str(ANDROID_ASSET.relative_to(REPO_ROOT)))
        if not CPP_DATA_INC.is_file() or CPP_DATA_INC.read_bytes() != cpp_inc_bytes:
            mismatches.append(str(CPP_DATA_INC.relative_to(REPO_ROOT)))
        if not CPP_BIN_INC.is_file() or CPP_BIN_INC.read_bytes() != cpp_bin_bytes:
            mismatches.append(str(CPP_BIN_INC.relative_to(REPO_ROOT)))
        if mismatches:
            print(
                "OUT OF SYNC: run 'python tools/generate_game_fix_profiles.py' to update: "
                + ", ".join(mismatches),
                file=sys.stderr,
            )
            return 1
        print(
            f"OK: {len(data['profiles'])} profiles in sync "
            f"(asset={len(minified_bytes)} B, sgfp={len(sgfp_blob)} B, zlib={len(zlib.compress(minified_bytes, 9))} B, sha256={sha256_hex[:12]})"
        )
        return 0

    ANDROID_ASSET.parent.mkdir(parents=True, exist_ok=True)
    ANDROID_ASSET.write_bytes(minified_bytes)
    CPP_DATA_INC.write_bytes(cpp_inc_bytes)
    CPP_BIN_INC.write_bytes(cpp_bin_bytes)
    print(
        f"Generated {len(data['profiles'])} profiles -> "
        f"{ANDROID_ASSET.relative_to(REPO_ROOT)} ({len(minified_bytes)} B), "
        f"{CPP_DATA_INC.relative_to(REPO_ROOT)} ({len(cpp_inc_bytes)} B), "
        f"{CPP_BIN_INC.relative_to(REPO_ROOT)} ({len(sgfp_blob)} B SGFP)"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
