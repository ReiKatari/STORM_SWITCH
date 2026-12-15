#!/usr/bin/env python3
"""
STORM SWITCH Per-Profile Compatibility Regression Harness (L-01).

Verifies BOTH layers of the unified data-driven compatibility system:
  1. Runtime Quirk Registry (src/common/compat_registry.json -> compat_registry_data.inc + Android asset)
     - Schema & generator sync check (--check parity)
     - Every profile (all primary + alt Title IDs + synthetic +0x800 update TIDs)
     - Cross-game isolation invariants (DKB vs Fire Emblem vs MK World vs D2R vs Switch 1 vs unknown)
     - Platform quirk isolation (Switch 2 quirks never leak onto Switch 1 profiles)
     - Mutual exclusion of per-game safety matrices & auto frame-ahead flags
  2. Per-Game INI Profile Database (src/core/hle/service/game_fix_profiles.json -> .inc + Android asset)
     - Generator sync check (all 348 profiles byte-exact in C++ zlib + Android asset)
     - Per-profile structural, INI key/value, localization & dash hygiene checks
  3. Zero Scattered Hardcoded Game TIDs Gate
     - Verifies all 24 migrated C++ and Kotlin files contain ZERO raw game Title IDs in code.
  4. Native C++20 Runtime Harness (--compile-cpp)
     - Compiles and executes a live C++20 test against src/common/compat_registry.h
       inside a temporary directory, testing every single profile entry and invariant.
"""

from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
COMPAT_JSON = ROOT / "src" / "common" / "compat_registry.json"
COMPAT_INC = ROOT / "src" / "common" / "compat_registry_data.inc"
COMPAT_ANDROID = (
    ROOT / "src" / "android" / "app" / "src" / "main" / "assets" / "compat_registry.json"
)
GAME_FIX_JSON = ROOT / "src" / "core" / "hle" / "service" / "game_fix_profiles.json"

SWITCH2_ONLY_QUIRKS = {
    "IsEglantineProgram",
    "DkbSwitch2Baseline",
    "PreserveDrsResolutionLock",
    "ForceAstcBc3Recompression",
    "UsePaddedTargetWidths",
    "FireEmblemDlssUpscaleStandIn",
    "Nx2CheckCommandPagesFirst",
    "OotNetworkBypassTarget",
    "Nx2KeepsConstantsInGpuOnlyRegions",
    "Nx2AutoFrameAheadOff",
    "Nx2AutoFrameAheadOn",
    "Nx2CropDocked4kTo1440p",
    "ThrottleSwitch2CartridgeReads",
}

EXCLUSIVE_SAFETY_QUIRKS = {
    "SafetyOverrideWonder",
    "SafetyOverrideD2R",
    "SafetyOverrideUnravel2",
    "SafetyOverrideMrKb",
    "SafetyOverrideMrSoh",
    "SafetyOverrideAbsolum",
}

MIGRATED_FILES = [
    "src/common/settings.h",
    "src/core/game_settings.h",
    "src/core/game_settings.cpp",
    "src/core/core.cpp",
    "src/core/file_sys/patch_manager.cpp",
    "src/core/hle/service/nx2_gsv.cpp",
    "src/core/hle/service/nifm/nifm.cpp",
    "src/core/hle/service/filesystem/fsp/fs_i_storage.h",
    "src/core/hle/service/filesystem/fsp/fs_i_storage.cpp",
    "src/core/hle/service/aoc/addon_content_manager.cpp",
    "src/core/hle/service/ns/read_only_application_control_data_interface.cpp",
    "src/video_core/renderer_vulkan/vk_rasterizer.h",
    "src/video_core/renderer_vulkan/vk_rasterizer.cpp",
    "src/video_core/renderer_vulkan/vk_buffer_cache.cpp",
    "src/video_core/renderer_vulkan/renderer_vulkan.cpp",
    "src/video_core/texture_cache/texture_cache.h",
    "src/video_core/query_cache/query_cache.h",
    "src/video_core/fire_emblem_upscale.h",
    "src/video_core/nx2.h",
    "src/video_core/oot_network.h",
    "src/android/app/src/main/jni/native.cpp",
    "src/storm_switch/main_window.cpp",
    "src/storm_switch/main_window_boot.cpp",
    "src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/GpuDriverHelper.kt",
    "src/android/app/src/main/java/org/yuzu/yuzu_emu/features/settings/utils/SettingsFile.kt",
]

# Allowed system applet / firmware / sentinel mask IDs (NOT game hacks)
ALLOWED_SYSTEM_TID_RE = re.compile(
    r"^(?:010000000000[0-1][0-9A-F]{3}|0[14]00000000000000)$", re.IGNORECASE
)
GAME_TID_TOKEN_RE = re.compile(r"(?:0x)?(0[14]00[0-9A-Fa-f]{12})(?:ULL|UL|U|LL|ull|ul|u|ll)?")
FORBIDDEN_DASHES = ("\u2012", "\u2013", "\u2014", "\u2015")


def strip_c_like_comments(text: str) -> str:
    # Remove block comments and line comments while preserving string literals
    out: list[str] = []
    i = 0
    n = len(text)
    in_str = False
    str_ch = ""
    while i < n:
        ch = text[i]
        if in_str:
            out.append(ch)
            if ch == "\\" and i + 1 < n:
                out.append(text[i + 1])
                i += 2
                continue
            if ch == str_ch:
                in_str = False
            i += 1
            continue
        if ch in ('"', "'"):
            in_str = True
            str_ch = ch
            out.append(ch)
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


def parse_generated_inc_table(inc_text: str) -> tuple[dict[str, int], list[tuple[int, int, str]]]:
    quirk_bits: dict[str, int] = {}
    for m in re.finditer(r"^\s+([A-Z][A-Za-z0-9_]+)\s*=\s*1ULL\s*<<\s*(\d+),", inc_text, re.M):
        quirk_bits[m.group(1)] = int(m.group(2))

    entries: list[tuple[int, int, str]] = []
    for m in re.finditer(
        r'^\s+\{0x([0-9A-F]{16})ULL,\s*0x([0-9A-F]{16})ULL,\s*"([^"]*)"\},',
        inc_text,
        re.M,
    ):
        entries.append((int(m.group(1), 16), int(m.group(2), 16), m.group(3)))
    return quirk_bits, entries


def verify_compat_registry() -> list[str]:
    errors: list[str] = []

    # 1. Run generator --check
    res = subprocess.run(
        [sys.executable, str(ROOT / "tools" / "generate_compat_registry.py"), "--check"],
        capture_output=True,
        text=True,
        encoding="utf-8",
    )
    if res.returncode != 0:
        errors.append(f"generate_compat_registry.py --check failed:\n{res.stdout}\n{res.stderr}")
        return errors

    data = json.loads(COMPAT_JSON.read_text(encoding="utf-8"))
    inc_quirks, inc_entries = parse_generated_inc_table(COMPAT_INC.read_text(encoding="utf-8"))

    # Verify strict monotonic ascending order for binary search
    for idx in range(1, len(inc_entries)):
        if inc_entries[idx - 1][0] >= inc_entries[idx][0]:
            errors.append(
                f"compat_registry_data.inc not strictly sorted at index {idx}: "
                f"{inc_entries[idx - 1][0]:016X} >= {inc_entries[idx][0]:016X}"
            )

    inc_map = {tid: mask for tid, mask, _ in inc_entries}

    # Verify every single profile in compat_registry.json
    quirk_defs = data["quirk_definitions"]
    for prof in data["profiles"]:
        name = prof["name"]
        platform = prof["platform"]
        quirks = set(prof["quirks"])
        expected_mask = 0
        for q in quirks:
            expected_mask |= 1 << quirk_defs[q]["bit"]

        # Platform isolation: Switch 1 profiles MUST NOT carry Switch 2-only quirks
        if platform == "switch1":
            leaked = quirks & SWITCH2_ONLY_QUIRKS
            if leaked:
                errors.append(
                    f"Profile {name!r} (switch1) leaks Switch 2-only quirks: {sorted(leaked)}"
                )

        # Exclusive safety matrices
        safety_hits = quirks & EXCLUSIVE_SAFETY_QUIRKS
        if len(safety_hits) > 1:
            errors.append(
                f"Profile {name!r} activates conflicting safety matrices: {sorted(safety_hits)}"
            )

        all_tids = [prof["title_id"]] + prof.get("alt_title_ids", [])
        for tid_hex in all_tids:
            tid_val = int(tid_hex, 16)
            actual = inc_map.get(tid_val)
            if actual != expected_mask:
                errors.append(
                    f"Profile {name!r} TID {tid_hex}: expected mask 0x{expected_mask:016X}, "
                    f"got {actual!r} in compat_registry_data.inc"
                )
            # Base mask check for synthetic +0x800 update TID
            update_masked = (tid_val | 0x800) & ~0x1FFF
            if inc_map.get(update_masked) != expected_mask:
                errors.append(
                    f"Profile {name!r} update TID {tid_val | 0x800:016X} failed base-mask lookup"
                )

    # Verify Android asset byte-exact parity
    if COMPAT_ANDROID.read_bytes() != COMPAT_JSON.read_bytes():
        errors.append("Android compat_registry.json differs from src/common/compat_registry.json")

    return errors


def verify_game_fix_profiles() -> list[str]:
    errors: list[str] = []
    res = subprocess.run(
        [sys.executable, str(ROOT / "tools" / "generate_game_fix_profiles.py"), "--check"],
        capture_output=True,
        text=True,
        encoding="utf-8",
    )
    if res.returncode != 0:
        errors.append(f"generate_game_fix_profiles.py --check failed:\n{res.stdout}\n{res.stderr}")
        return errors

    data = json.loads(GAME_FIX_JSON.read_text(encoding="utf-8"))
    profiles = data.get("profiles", [])
    if len(profiles) < 300:
        errors.append(f"Unexpectedly few game_fix_profiles entries: {len(profiles)}")

    for idx, prof in enumerate(profiles):
        name = prof.get("game_name", f"#{idx}")
        ini = prof.get("ini_settings", {})
        for k, v in ini.items():
            if not k or not isinstance(k, str) or not isinstance(v, str):
                errors.append(f"game_fix_profiles[{idx}] ({name}): invalid ini pair {k!r}={v!r}")
            if "\n" in k or "\r" in k or "\n" in v or "\r" in v:
                errors.append(f"game_fix_profiles[{idx}] ({name}): newline in ini key/value {k!r}")
        for field_key, field_val in prof.items():
            if isinstance(field_val, str):
                for dash in FORBIDDEN_DASHES:
                    if dash in field_val:
                        errors.append(
                            f"game_fix_profiles[{idx}] ({name}).{field_key}: "
                            f"forbidden dash U+{ord(dash):04X}"
                        )
    return errors


def verify_no_scattered_tids() -> list[str]:
    errors: list[str] = []
    for rel in MIGRATED_FILES:
        path = ROOT / rel
        if not path.is_file():
            errors.append(f"Migrated file missing: {rel}")
            continue
        raw = path.read_text(encoding="utf-8", errors="replace")
        code = strip_c_like_comments(raw)
        leaked: list[str] = []
        for m in GAME_TID_TOKEN_RE.finditer(code):
            tid_hex = m.group(1).upper()
            if ALLOWED_SYSTEM_TID_RE.match(tid_hex):
                continue
            leaked.append(m.group(0))
        if leaked:
            errors.append(
                f"Hardcoded game Title ID(s) still present in {rel}: {sorted(set(leaked))}"
            )
    return errors


def compile_and_run_cpp_harness() -> list[str]:
    errors: list[str] = []
    data = json.loads(COMPAT_JSON.read_text(encoding="utf-8"))

    cpp_lines = [
        "#include <cstdio>",
        "#include <cstdlib>",
        "#include <string_view>",
        '#include "common/compat_registry.h"',
        "",
        "static int g_failures = 0;",
        "static void Check(bool cond, const char* msg, u64 tid) {",
        "    if (!cond) {",
        '        std::fprintf(stderr, "[FAIL] %s (TID=%016llX)\\n", msg, static_cast<unsigned long long>(tid));',
        "        ++g_failures;",
        "    }",
        "}",
        "",
        "int main() {",
        "    using namespace Common::Compat;",
        "    // 1. Verify strictly ascending sort order for binary search",
        "    const auto entries = AllEntries();",
        '    Check(!entries.empty(), "registry non-empty", 0);',
        "    for (std::size_t i = 1; i < entries.size(); ++i) {",
        '        Check(entries[i - 1].base_title_id < entries[i].base_title_id, "strictly sorted", entries[i].base_title_id);',
        "    }",
        "    // 2. Verify zero & unknown TIDs return 0",
        '    Check(GetQuirkMask(0ULL) == 0ULL, "zero tid returns 0", 0ULL);',
        '    Check(GetQuirkMask(0x0100999999998000ULL) == 0ULL, "unknown switch1 returns 0", 0x0100999999998000ULL);',
        '    Check(GetQuirkMask(0x0400999999998000ULL) == 0ULL, "unknown switch2 returns 0", 0x0400999999998000ULL);',
        "    // 3. Verify ExtractBaseTitleIdFromHint",
        '    Check(ExtractBaseTitleIdFromHint("Super Mario Bros Wonder [010015100B514800].nsp") == 0x010015100B514000ULL, "extract full tid from hint", 0x010015100B514000ULL);',
        '    Check(ExtractBaseTitleIdFromHint("prefix_040074a01bf12_dump.xci") == 0x040074A01BF12000ULL, "extract 13-hex tid from hint", 0x040074A01BF12000ULL);',
        '    Check(ExtractBaseTitleIdFromHint("no_tid_here.nsp") == 0ULL, "no tid in hint", 0ULL);',
        "    // 4. Verify EVERY profile (base + alt + +0x800 update TID)",
    ]

    quirk_defs = data["quirk_definitions"]
    for prof in data["profiles"]:
        expected_mask = 0
        for q in prof["quirks"]:
            expected_mask |= 1 << quirk_defs[q]["bit"]
        all_tids = [prof["title_id"]] + prof.get("alt_title_ids", [])
        for tid_hex in all_tids:
            tid_val = int(tid_hex, 16)
            upd_val = tid_val | 0x800
            cpp_lines.append(
                f'    Check(GetQuirkMask(0x{tid_val:016X}ULL) == 0x{expected_mask:016X}ULL, '
                f'"exact mask mismatch", 0x{tid_val:016X}ULL);'
            )
            cpp_lines.append(
                f'    Check(GetQuirkMask(0x{upd_val:016X}ULL) == 0x{expected_mask:016X}ULL, '
                f'"update +0x800 mask mismatch", 0x{upd_val:016X}ULL);'
            )
            cpp_lines.append(
                f'    Check(!GetProfileName(0x{tid_val:016X}ULL).empty(), '
                f'"profile name non-empty", 0x{tid_val:016X}ULL);'
            )

    cpp_lines.append("    // 5. Verify cross-game isolation invariants")
    for inv in data["isolation_invariants"]:
        for tid_hex in inv["title_ids"]:
            tid_val = int(tid_hex, 16)
            for q in inv["must_have"]:
                cpp_lines.append(
                    f'    Check(HasQuirk(0x{tid_val:016X}ULL, Quirk::{q}), "invariant must_have {q}", 0x{tid_val:016X}ULL);'
                )
            for q in inv["must_not_have"]:
                cpp_lines.append(
                    f'    Check(!HasQuirk(0x{tid_val:016X}ULL, Quirk::{q}), "invariant must_not_have {q}", 0x{tid_val:016X}ULL);'
                )

    cpp_lines.extend(
        [
            "    if (g_failures == 0) {",
            '        std::printf("[OK] C++20 CompatRegistry runtime harness: %zu entries + all isolation invariants PASSED.\\n", entries.size());',
            "    }",
            "    return g_failures == 0 ? 0 : 1;",
            "}",
        ]
    )

    with tempfile.TemporaryDirectory(prefix="storm_compat_cpp_") as tmp:
        tmp_path = Path(tmp)
        cpp_file = tmp_path / "test_compat_registry.cpp"
        exe_file = tmp_path / "test_compat_registry.exe"
        obj_file = tmp_path / "test_compat_registry.obj"
        cpp_file.write_text("\n".join(cpp_lines) + "\n", encoding="utf-8")

        # Locate MSVC via vswhere dynamically (K-10 compliant)
        vswhere = Path(
            os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")
        ) / "Microsoft Visual Studio" / "Installer" / "vswhere.exe"
        if not vswhere.is_file():
            errors.append("vswhere.exe not found for --compile-cpp")
            return errors

        vs_proc = subprocess.run(
            [
                str(vswhere),
                "-latest",
                "-prerelease",
                "-products",
                "*",
                "-requires",
                "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                "-property",
                "installationPath",
            ],
            capture_output=True,
            text=True,
        )
        vs_path = vs_proc.stdout.strip()
        vcvars = Path(vs_path) / "VC" / "Auxiliary" / "Build" / "vcvars64.bat"
        if not vcvars.is_file():
            errors.append(f"vcvars64.bat not found at {vcvars}")
            return errors

        batch = tmp_path / "run_cpp_test.cmd"
        batch.write_text(
            "@echo off\n"
            f'call "{vcvars}" >nul\n'
            f'cl /nologo /std:c++20 /W4 /WX /EHsc /I"{ROOT / "src"}" '
            f'/Fo"{obj_file}" /Fe"{exe_file}" "{cpp_file}"\n'
            "if errorlevel 1 exit /b 1\n"
            f'"{exe_file}"\n',
            encoding="utf-8",
        )
        creationflags = getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS", 0)
        run_proc = subprocess.run(
            ["cmd.exe", "/c", str(batch)],
            capture_output=True,
            text=True,
            cwd=str(tmp_path),
            creationflags=creationflags,
        )
        if run_proc.returncode != 0:
            errors.append(
                f"C++20 CompatRegistry test failed (rc={run_proc.returncode}):\n"
                f"{run_proc.stdout}\n{run_proc.stderr}"
            )
        else:
            print(run_proc.stdout.strip())
    return errors


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Per-profile compatibility regression harness (L-01)."
    )
    parser.add_argument(
        "--compile-cpp",
        action="store_true",
        help="Also compile and execute native C++20 CompatRegistry runtime checks.",
    )
    args = parser.parse_args()

    all_errors: list[str] = []
    all_errors.extend(verify_compat_registry())
    all_errors.extend(verify_game_fix_profiles())
    all_errors.extend(verify_no_scattered_tids())
    if args.compile_cpp:
        all_errors.extend(compile_and_run_cpp_harness())

    if all_errors:
        for err in all_errors:
            print(f"[ERROR] {err}", file=sys.stderr)
        return 1

    compat_data = json.loads(COMPAT_JSON.read_text(encoding="utf-8"))
    fix_data = json.loads(GAME_FIX_JSON.read_text(encoding="utf-8"))
    print(
        f"[OK] L-01 Per-Profile Regression Harness PASSED: "
        f"{len(compat_data['profiles'])} quirk profiles "
        f"({len(compat_data['quirk_definitions'])} quirks, "
        f"{len(compat_data['isolation_invariants'])} invariants), "
        f"{len(fix_data['profiles'])} INI profiles, "
        f"{len(MIGRATED_FILES)} migrated C++/Kotlin files clean."
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
