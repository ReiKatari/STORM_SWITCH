#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
# SPDX-License-Identifier: GPL-3.0-or-later
"""Verify offline STCH v1 cheats bundle integrity, sorting, lookup, and C++/Kotlin wiring."""
from __future__ import annotations

import struct
import sys
import zlib
from pathlib import Path

REPO = Path(r"F:\STORM SWITCH\Build")
BUNDLES = [
    REPO / "dist" / "cheats" / "cheats_bundle.szb",
    REPO / "src" / "android" / "app" / "src" / "main" / "assets" / "cheats_bundle.szb",
]


def verify_bundle(path: Path) -> dict:
    assert path.is_file(), f"Missing bundle: {path}"
    data = path.read_bytes()
    assert len(data) >= 16, f"Bundle too small: {len(data)}"
    assert len(data) < 25 * 1024 * 1024, f"Bundle unexpectedly large: {len(data)}"
    magic, version, count, reserved = struct.unpack_from("<4sIII", data, 0)
    assert magic == b"STCH", f"Bad magic: {magic!r}"
    assert version == 1, f"Bad version: {version}"
    assert count >= 2000, f"Too few titles: {count}"
    assert reserved == 0, f"Non-zero reserved: {reserved}"
    assert len(data) >= 16 + count * 20, "Truncated index"

    index = {}
    prev_tid = -1
    for i in range(count):
        tid, offset, comp_size, raw_size = struct.unpack_from("<QIII", data, 16 + i * 20)
        assert tid > prev_tid, f"Index not strictly sorted at {i}: {tid:#x} <= {prev_tid:#x}"
        prev_tid = tid
        assert offset >= 16 + count * 20, f"Bad offset at {i}: {offset}"
        assert comp_size > 0 and raw_size > 0 and raw_size <= 16 * 1024 * 1024
        assert offset + comp_size <= len(data), f"Payload OOB at {i}"
        index[tid] = (offset, comp_size, raw_size)

    def lookup(tid: int) -> str | None:
        ent = index.get(tid)
        if not ent:
            if (tid >> 48) == 0x0400:
                ent = index.get((0x0100 << 48) | (tid & 0x0000FFFFFFFFFFFF))
        if not ent:
            return None
        off, csz, rsz = ent
        raw = zlib.decompress(data[off : off + csz])
        assert len(raw) == rsz, f"Size mismatch for {tid:016X}"
        txt = raw.decode("utf-8")
        assert not ("52800001" in txt and "5280270F" in txt and "Infinite Health" in txt), (
            f"Bogus cheat leaked into {tid:016X}"
        )
        return txt

    # Spot check major titles + Switch 2 -> Switch 1 fallback
    must_have = {
        "Zelda TotK": 0x0100F2C0115B6000,
        "Zelda BotW": 0x01007EF00011E000,
        "Super Mario Odyssey": 0x0100000000010000,
        "Mario Kart 8 DX": 0x0100152000022000,
        "Smash Ultimate": 0x01006A800016E000,
        "Mortal Kombat 1": 0x01006560184E6000,
        "Fire Emblem Engage": 0x0100A6301214E000,
        "Zelda TotK (SW2 fallback)": 0x0400F2C0115B6000,
    }
    found = {}
    for label, tid in must_have.items():
        payload = lookup(tid)
        assert payload and "===BID:" in payload and "[" in payload, f"Missing {label} ({tid:016X})"
        found[label] = payload.count("===BID:")

    return {
        "path": str(path),
        "bytes": len(data),
        "titles": count,
        "spot_bids": found,
    }


def verify_wiring() -> None:
    cmake_common = (REPO / "src/common/CMakeLists.txt").read_text(encoding="utf-8")
    assert "cheat_bundle.cpp" in cmake_common and "ZLIB::ZLIB" in cmake_common

    cmake_qt = (REPO / "src/storm_switch/CMakeLists.txt").read_text(encoding="utf-8")
    assert "cheats_bundle.szb" in cmake_qt

    pkg = (REPO / "package_release.ps1").read_text(encoding="utf-8")
    assert pkg.count("cheats_bundle.szb") >= 4

    cheats_cpp = (REPO / "src/storm_switch/configuration/configure_per_game_cheats.cpp").read_text(
        encoding="utf-8"
    )
    assert "Common::CheatBundle::ExtractForTitle" in cheats_cpp
    assert "pm.PatchExeFS" in cheats_cpp
    assert "QStackedWidget" in cheats_cpp
    assert "enabled_cheats.txt" in cheats_cpp
    assert "setTransferTimeout" in cheats_cpp

    cheats_kt = (
        REPO / "src/android/app/src/main/java/org/yuzu/yuzu_emu/fragments/CheatsDialogFragment.kt"
    ).read_text(encoding="utf-8")
    assert "extractBundledCheatsIfNeeded" in cheats_kt
    assert "cheats_bundle.szb" in cheats_kt
    assert "java.util.zip.Inflater" in cheats_kt
    assert "compareUnsigned" in cheats_kt


def main() -> int:
    for b in BUNDLES:
        res = verify_bundle(b)
        print(f"[PASS] {res['path']}: {res['bytes']:,} bytes, {res['titles']} titles, spots={res['spot_bids']}")
    assert BUNDLES[0].read_bytes() == BUNDLES[1].read_bytes(), "Desktop and Android bundles differ!"
    verify_wiring()
    print("[PASS] C++/CMake/Kotlin/packaging wiring verified!")
    return 0


if __name__ == "__main__":
    sys.exit(main())
