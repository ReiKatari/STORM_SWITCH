#!/usr/bin/env python3
"""J-04: CI verification gate for Qt dist/languages/*.ts completeness and UI locale allowlist."""

from __future__ import annotations

import pathlib
import re
import sys
import xml.etree.ElementTree as ET

COMPLETE_QT_LOCALES = (
    "ar",
    "be",
    "bn",
    "de",
    "es",
    "fr",
    "hi_IN",
    "it",
    "ja_JP",
    "ko_KR",
    "pt_BR",
    "pt_PT",
    "ru_RU",
    "uk",
    "ur",
    "vi",
    "zh_CN",
)

MIN_COVERAGE_RATIO = 0.99


def load_ts_messages(ts_path: pathlib.Path) -> tuple[set[tuple[str, str]], int]:
    root = ET.parse(str(ts_path)).getroot()
    keys: set[tuple[str, str]] = set()
    unfinished = 0
    for ctx in root.findall("context"):
        cname = ctx.findtext("name") or ""
        for msg in ctx.findall("message"):
            tr = msg.find("translation")
            ttype = tr.attrib.get("type", "") if tr is not None else ""
            if ttype in ("vanished", "obsolete"):
                continue
            src = msg.findtext("source") or ""
            keys.add((cname, src))
            if ttype == "unfinished" or tr is None or (not (tr.text or "").strip() and len(list(tr)) == 0):
                unfinished += 1
    return keys, unfinished


def verify_qt_localization(repo_root: pathlib.Path) -> tuple[int, list[str]]:
    ts_dir = repo_root / "dist" / "languages"
    ref_keys, ref_unf = load_ts_messages(ts_dir / "ru_RU.ts")
    errors: list[str] = []
    if ref_unf > 0:
        errors.append(f"ru_RU.ts has {ref_unf} unfinished message(s)")

    for loc in COMPLETE_QT_LOCALES:
        p = ts_dir / f"{loc}.ts"
        if not p.is_file():
            errors.append(f"Missing mandatory Qt translation file: {p.name}")
            continue
        keys, unf = load_ts_messages(p)
        if unf > 0:
            errors.append(f"{p.name}: {unf} unfinished/empty message(s)")
        missing = sorted(ref_keys - keys)
        if missing:
            errors.append(f"{p.name}: missing {len(missing)} message(s) vs ru_RU.ts (first={missing[0]})")
        ratio = len(keys) / max(1, len(ref_keys))
        if ratio < MIN_COVERAGE_RATIO:
            errors.append(f"{p.name}: coverage {ratio:.1%} below {MIN_COVERAGE_RATIO:.0%}")

    # Verify CMakeLists.txt bundles ONLY complete locales (no GLOB_RECURSE over incomplete .ts)
    cmake = (repo_root / "src" / "storm_switch" / "CMakeLists.txt").read_text(encoding="utf-8")
    if "file(GLOB_RECURSE LANGUAGES_TS" in cmake:
        errors.append("src/storm_switch/CMakeLists.txt still globs incomplete .ts files")
    m_cm = re.search(r"set\(STORM_COMPLETE_QT_LOCALES([\s\S]*?)\)", cmake)
    if not m_cm:
        errors.append("src/storm_switch/CMakeLists.txt missing STORM_COMPLETE_QT_LOCALES")
    else:
        bundled = tuple(sorted(m_cm.group(1).split()))
        if bundled != tuple(sorted(COMPLETE_QT_LOCALES)):
            errors.append(f"CMakeLists STORM_COMPLETE_QT_LOCALES mismatch: {bundled}")

    # Verify ConfigureUi::InitializeLanguageComboBox restricts UI choices to complete locales
    cui = (repo_root / "src" / "storm_switch" / "configuration" / "configure_ui.cpp").read_text(encoding="utf-8")
    if "kSupportedCompleteLocales" not in cui:
        errors.append("configure_ui.cpp missing kSupportedCompleteLocales allowlist")
    else:
        for loc in COMPLETE_QT_LOCALES:
            if f'QStringLiteral("{loc}")' not in cui:
                errors.append(f"configure_ui.cpp missing complete locale '{loc}'")
        for incomplete in ("ca", "da", "el", "fi", "hu", "nb", "nl", "sv", "vi_VN", "zh_TW"):
            if f'QStringLiteral("{incomplete}")' in cui:
                errors.append(f"configure_ui.cpp exposes incomplete locale '{incomplete}'")

    return len(ref_keys), errors


def main() -> int:
    repo_root = pathlib.Path(__file__).resolve().parent.parent
    ref_count, errors = verify_qt_localization(repo_root)
    if errors:
        print(f"FAIL [J-04]: Qt localization completeness gate failed ({len(errors)} error(s)):")
        for e in errors:
            print(f"  {e}")
        return 1
    print(
        f"PASS: Qt localization gate OK (J-04: {len(COMPLETE_QT_LOCALES)}/{len(COMPLETE_QT_LOCALES)} "
        f"bundled locales at 100% parity, {ref_count}/{ref_count} messages, 0 incomplete locales exposed)."
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
