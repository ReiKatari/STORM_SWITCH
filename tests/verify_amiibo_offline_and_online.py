#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
# SPDX-License-Identifier: GPL-3.0-or-later

"""Verify Amiibo offline bundled DB, mirror hygiene, hard timeouts, and SWR invariants."""

from __future__ import annotations

import json
import pathlib
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent

ANDROID_DB = ROOT / "src" / "android" / "app" / "src" / "main" / "assets" / "amiibo_database.json"
DESKTOP_DB = ROOT / "dist" / "amiibo" / "amiibo_database.json"
YUZU_QRC = ROOT / "src" / "storm_switch" / "yuzu.qrc"

AMIIBO_SOURCES = [
    ROOT / "src" / "storm_switch" / "amiibo_browser_dialog.h",
    ROOT / "src" / "storm_switch" / "amiibo_browser_dialog.cpp",
    ROOT / "src" / "storm_switch" / "configuration" / "configure_per_game_amiibo.h",
    ROOT / "src" / "storm_switch" / "configuration" / "configure_per_game_amiibo.cpp",
    ROOT / "src" / "storm_switch" / "applets" / "qt_amiibo_settings.cpp",
    ROOT / "src" / "android" / "app" / "src" / "main" / "java" / "org" / "yuzu" / "yuzu_emu" / "utils" / "AmiiboHelper.kt",
    ROOT / "src" / "android" / "app" / "src" / "main" / "java" / "org" / "yuzu" / "yuzu_emu" / "fragments" / "AmiiboDialogFragment.kt",
]


def count_entries(payload: object) -> int:
    if not isinstance(payload, dict):
        return 0
    if isinstance(payload.get("amiibos"), dict):
        return len(payload["amiibos"])
    if isinstance(payload.get("amiibos"), list):
        return len(payload["amiibos"])
    if isinstance(payload.get("amiibo"), list):
        return len(payload["amiibo"])
    return 0


def main() -> int:
    errors: list[str] = []

    if not ANDROID_DB.is_file():
        errors.append(f"Missing bundled Android DB: {ANDROID_DB}")
    if not DESKTOP_DB.is_file():
        errors.append(f"Missing bundled Desktop DB: {DESKTOP_DB}")

    if ANDROID_DB.is_file() and DESKTOP_DB.is_file():
        a_bytes = ANDROID_DB.read_bytes()
        d_bytes = DESKTOP_DB.read_bytes()
        if a_bytes != d_bytes:
            errors.append(f"Bundled DB mismatch: android={len(a_bytes)} B vs desktop={len(d_bytes)} B")

        t0 = time.perf_counter()
        data = json.loads(a_bytes.decode("utf-8"))
        elapsed_ms = (time.perf_counter() - t0) * 1000.0
        n = count_entries(data)
        if n < 800:
            errors.append(f"Expected >= 800 Amiibo entries, got {n}")
        if elapsed_ms >= 100.0:
            errors.append(f"Bundled DB parse too slow: {elapsed_ms:.2f} ms (limit < 100 ms)")
        print(f"OK: bundled DB ({len(a_bytes)} B, {n} entries) parsed in {elapsed_ms:.2f} ms")

        # Validate both dict and array schemas
        sample_array = {"amiibo": [{"name": "Mario", "head": "00000000", "tail": "00000002"}]}
        if count_entries(sample_array) != 1:
            errors.append("Array schema check failed")

    qrc_text = YUZU_QRC.read_text("utf-8") if YUZU_QRC.is_file() else ""
    if 'prefix="/amiibo"' not in qrc_text or "amiibo_database.json" not in qrc_text:
        errors.append("yuzu.qrc missing :/amiibo/amiibo_database.json embedding")

    for path in AMIIBO_SOURCES:
        if not path.is_file():
            errors.append(f"Missing Amiibo source file: {path}")
            continue
        text = path.read_text("utf-8", errors="replace")
        rel = path.relative_to(ROOT)
        if "amiiboapi.com" in text:
            errors.append(f"{rel}: dead amiiboapi.com reference remains")
        if "www.amiiboapi.org/images" in text:
            errors.append(f"{rel}: broken www.amiiboapi.org/images reference remains")
        if path.name in ("amiibo_browser_dialog.cpp", "configure_per_game_amiibo.cpp"):
            if "setTransferTimeout(" not in text:
                errors.append(f"{rel}: missing setTransferTimeout()")
            if ":/amiibo/amiibo_database.json" not in text:
                errors.append(f"{rel}: missing bundled Qt resource fallback")
            if "Http2AllowedAttribute" not in text:
                errors.append(f"{rel}: missing Http2AllowedAttribute=false guard")
            if "m_db_watchdog" not in text:
                errors.append(f"{rel}: missing m_db_watchdog")
            if "amiibo_cache.json" not in text:
                errors.append(f"{rel}: missing unified amiibo_cache.json")
        if path.name == "AmiiboHelper.kt":
            if "callTimeout(" not in text:
                errors.append(f"{rel}: missing OkHttp callTimeout()")
            if "getCachedOrBundledAmiiboDatabase" not in text:
                errors.append(f"{rel}: missing SWR getCachedOrBundledAmiiboDatabase")
            if "revalidateAmiiboDatabase" not in text:
                errors.append(f"{rel}: missing SWR revalidateAmiiboDatabase")
            if ".use {" not in text:
                errors.append(f"{rel}: missing .use {{}} response closing")
        if path.name == "AmiiboDialogFragment.kt":
            if "Semaphore(4)" not in text:
                errors.append(f"{rel}: missing Semaphore(4) image throttling")
            if "imageJob?.cancel()" not in text:
                errors.append(f"{rel}: missing imageJob cancellation")

    if errors:
        for err in errors:
            print(f"FAIL: {err}", file=sys.stderr)
        return 1

    print("PASS: all Amiibo offline/online, timeout, mirror, and SWR checks passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
