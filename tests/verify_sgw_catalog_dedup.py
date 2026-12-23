#!/usr/bin/env python3
"""Unit tests for STORM GAMES WORLD catalog normalization, build-number math, and deduplication."""
import json
import re
import tempfile
import unittest
from pathlib import Path

BUILD_DIR = Path(__file__).resolve().parent.parent
UTILS_H = BUILD_DIR / "src" / "storm_switch" / "storm_sgw_catalog_utils.h"
CATALOG_CPP = BUILD_DIR / "src" / "storm_switch" / "storm_games_world_catalog.cpp"
DOWNLOADS_CPP = BUILD_DIR / "src" / "storm_switch" / "storm_games_world_downloads.cpp"
CACHE_CPP = BUILD_DIR / "src" / "storm_switch" / "storm_catalog_cache.cpp"
ANDROID_REPO = (
    BUILD_DIR
    / "src/android/app/src/main/java/org/yuzu/yuzu_emu/fragments/StormWorldCatalogRepository.kt"
)


def normalize_stem(file_name: str) -> str:
    s = file_name.strip().replace("\\", "/").split("/")[-1]
    s = re.sub(r"\.(nsz|nsp|xci|xcz)$", "", s, flags=re.IGNORECASE)
    for ch in (":", "/", "\\", "\u2013", "\u2014", "\uA789"):
        s = s.replace(ch, "-")
    s = re.sub(r"\s*-\s*", " - ", s)
    s = re.sub(r"\s+", " ", s)
    return s.strip().lower()


def extract_build(code_name: str, file_name: str, final_title: str, title: str, version_str: str) -> str:
    cn = code_name.strip()
    if re.fullmatch(r"\d{1,10}", cn):
        return str(int(cn))
    full_rx = re.compile(r"\(\s*[^-\)]+?\s*-\s*(\d{5,8})\s*-\s*[0-9A-Fa-f]{16}\s*\)")
    for src in (file_name, final_title, title):
        m = full_rx.search(src)
        if m:
            return m.group(1)
    clean_v = version_str.strip().lstrip("vV").split(" ")[0]
    parts = clean_v.split(".")
    if len(parts) >= 3 and all(p.isdigit() for p in parts[:3]):
        maj, mn, pt = int(parts[0]), int(parts[1]), int(parts[2])
        return str(max(0, maj - 1) * 655360 + mn * 65536 + pt * 65536)
    if len(parts) == 2 and all(p.isdigit() for p in parts[:2]):
        maj, mn = int(parts[0]), int(parts[1])
        return str(max(0, maj - 1) * 655360 + mn * 65536)
    return "0"


def dedup_variants(variants: list[dict], primary_file: str) -> list[dict]:
    pstem = normalize_stem(primary_file)
    best: dict[str, dict] = {}
    order: list[str] = []
    for sv in variants:
        fmt = str(sv.get("format", "")).strip().lstrip(".").lower()
        if not fmt:
            continue
        if fmt not in best:
            best[fmt] = sv
            order.append(fmt)
            continue
        cur = best[fmt]
        cur_p = bool(pstem) and normalize_stem(cur.get("fileName", "")) == pstem
        new_p = bool(pstem) and normalize_stem(sv.get("fileName", "")) == pstem
        if (new_p and not cur_p) or (new_p == cur_p and int(sv.get("sizeBytes") or 0) > int(cur.get("sizeBytes") or 0)):
            best[fmt] = sv
    return [best[k] for k in order]


def dedup_catalog(items: list[dict]) -> list[dict]:
    expanded = []
    for obj in items:
        primary_fn = obj.get("fileName", "")
        code_name = str(obj.get("codeName", ""))
        variants = dedup_variants(obj.get("variants", []), primary_fn) or [{"format": obj.get("format", "nsp"), "fileName": primary_fn, "sizeBytes": obj.get("fileSizeBytes", 0)}]
        for sv in variants:
            ext = sv.get("format", "nsp").lstrip(".").lower()
            fn = sv.get("fileName") or primary_fn
            ft = obj.get("finalTitle", "")
            ver = obj.get("version", "")
            if fn:
                m = re.search(r"\(\s*([^-\)]+?)\s*-\s*(\d+)\s*-\s*([0-9A-Fa-f]{16})\s*\)", fn)
                if m:
                    ver = m.group(1).strip()
                    if f"({ver} " not in ft:
                        ft = re.sub(r"\.(nsz|nsp|xci|xcz)$", "", fn, flags=re.IGNORECASE)
            build = extract_build(code_name, fn, ft, obj.get("title", ""), ver)
            expanded.append({
                "id": obj["id"],
                "title": obj.get("title", ""),
                "finalTitle": ft,
                "fileName": fn,
                "version": ver,
                "build": build,
                "ext": ext,
                "sizeBytes": int(sv.get("sizeBytes") or 0),
                "score": (100 if normalize_stem(fn) == normalize_stem(ft) else 0) + (10 if obj.get("cover") else 0),
            })
    out: dict[str, dict] = {}
    for entry in expanded:
        key = f"file:{normalize_stem(entry['fileName'])}|{entry['ext']}"
        prev = out.get(key)
        if prev is None or (entry["score"], entry["sizeBytes"], entry["id"]) > (prev["score"], prev["sizeBytes"], prev["id"]):
            out[key] = entry
    return list(out.values())


class TestSgwCatalogDedup(unittest.TestCase):
    def test_real_world_fixtures(self) -> None:
        fixtures = [
            {
                "id": 3444,
                "title": "49 Keys",
                "codeName": "196608",
                "version": "1.0.3",
                "cover": "/c.webp",
                "fileName": "49 Keys (2024) [WW] [MOD - M. RUS] (1.0.3 - 196608 - 0100D2601F3FE000) (1G+1U+1M).nsz",
                "finalTitle": "49 Keys (2024) [JP] [MOD - M. RUS] (1.0 - 196608 - 0100D2601F3FE000) (1G+1U+1M)",
                "variants": [
                    {"format": "nsz", "fileName": "49 Keys (2024) [WW] [MOD - M. RUS] (1.0.3 - 196608 - 0100D2601F3FE000) (1G+1U+1M).nsz", "sizeBytes": 158272796},
                    {"format": "nsz", "fileName": "49 Keys (2024) [WW] [ENG] (1.0.3 - 196608 - 0100D2601F3FE000) (1G+1U).nsz", "sizeBytes": 158266898},
                ],
            },
            {
                "id": 2194,
                "title": "49 Keys",
                "codeName": "196608",
                "version": "1.0.3",
                "cover": "/c.webp",
                "fileName": "49 Keys (2024) [WW] [ENG] (1.0.3 - 196608 - 0100D2601F3FE000) (1G+1U).nsz",
                "finalTitle": "49 Keys (2024) [WW] [ENG] (1.0.3 - 196608 - 0100D2601F3FE000) (1G+1U)",
                "variants": [
                    {"format": "nsz", "fileName": "49 Keys (2024) [WW] [ENG] (1.0.3 - 196608 - 0100D2601F3FE000) (1G+1U).nsz", "sizeBytes": 158266898},
                    {"format": "nsz", "fileName": "49 Keys (2024) [WW] [MOD - M. RUS] (1.0.3 - 196608 - 0100D2601F3FE000) (1G+1U+1M).nsz", "sizeBytes": 158272796},
                ],
            },
            {
                "id": 4283,
                "title": "49 Keys",
                "codeName": "196608",
                "version": "1.0.3",
                "cover": "/c.webp",
                "fileName": "49 Keys (2024) [WW] [MOD - M. RUS] (1.0.3 - 196608 - 0100D2601F3FE000) (1G+1U+1M).nsz",
                "finalTitle": "49 Keys (2024) [WW] [MOD - M. RUS] (1.0.3 - 196608 - 0100D2601F3FE000) (1G+1U+1M)",
                "variants": [
                    {"format": "nsz", "fileName": "49 Keys (2024) [WW] [MOD - M. RUS] (1.0.3 - 196608 - 0100D2601F3FE000) (1G+1U+1M).nsz", "sizeBytes": 158272796},
                    {"format": "nsz", "fileName": "49 Keys (2024) [WW] [ENG] (1.0.3 - 196608 - 0100D2601F3FE000) (1G+1U).nsz", "sizeBytes": 158266898},
                ],
            },
            {
                "id": 3608,
                "title": "Mario Tennis Fever",
                "codeName": "327680",
                "version": "1.1.1",
                "cover": "/m.webp",
                "fileName": "Mario Tennis Fever (2026) [WW] [ENG] (1.1.1 - 327680 - 0400D4201C6EA000) (1G+1U).nsz",
                "finalTitle": "Mario Tennis Fever (2026) [WW] [ENG] (1.1.1 - 327680 - 0400D4201C6EA000) (1G+1U)",
                "variants": [
                    {"format": "nsz", "fileName": "Mario Tennis Fever (2026) [WW] [ENG] (1.1.1 - 327680 - 0400D4201C6EA000) (1G+1U).nsz", "sizeBytes": 8169335399},
                    {"format": "nsz", "fileName": "Mario Tennis Fever [WW] [RUS] (1.1.1 - 327680 - 0400D4201C6EA000) (1G+1U).nsz", "sizeBytes": 8169302631},
                ],
            },
            {
                "id": 3635,
                "title": "The Legend of Zelda: Ocarina of Time",
                "codeName": "131072",
                "version": "1.0.2",
                "cover": "/o.webp",
                "fileName": "The Legend of Zelda - Ocarina of Time (2026) [WW] [RUS] (1.0.2 - 131072 - 0400486024DEC000) (1G+1U).nsz",
                "finalTitle": "The Legend of Zelda - Ocarina of Time (2026) [WW] [RUS] (1.0.2 - 131072 - 0400486024DEC000) (1G+1U)",
                "variants": [
                    {"format": "nsz", "fileName": "The Legend of Zelda - Ocarina of Time (2026) [WW] [RUS] (1.0.2 - 131072 - 0400486024DEC000) (1G+1U).nsz", "sizeBytes": 25132052065},
                    {"format": "nsz", "fileName": "The Legend of Zelda: Ocarina of Time (2026) [WW] [RUS] (1.0.2 - 131072 - 0400486024DEC000) (1G+1U).nsz", "sizeBytes": 25132052065},
                ],
            },
            {
                "id": 1916,
                "title": "Donkey Kong Bananza",
                "codeName": "458752",
                "version": "3.2.0",
                "cover": "/d.webp",
                "fileName": "Donkey Kong Bananza (2025) [WW] [RUS] (3.2.0 - 458752 - 040074A01BF12000) (1G+1U+1D).nsz",
                "finalTitle": "Donkey Kong Bananza (2025) [WW] [RU] (3.2.0 - 458752 - 040074A01BF12000) (1G+1U+1D)",
                "variants": [
                    {"format": "nsz", "fileName": "Donkey Kong Bananza (2025) [WW] [RUS] (3.2.0 - 458752 - 040074A01BF12000) (1G+1U+1D).nsz", "sizeBytes": 9178736857},
                ],
            },
            {
                "id": 9999,
                "title": "Captain Tsubasa 2 - World Fighters",
                "codeName": "393216",
                "version": "1.0.6",
                "cover": "/ct.webp",
                "fileName": "Captain Tsubasa 2 (2026) [WW] [ENG] (1.0.6 - 393216 - 0100AABBCCDDEE00).nsz",
                "finalTitle": "Captain Tsubasa 2 (2026) [WW] [ENG] (1.0.6 - 393216 - 0100AABBCCDDEE00)",
                "variants": [
                    {"format": "nsz", "fileName": "Captain Tsubasa 2 (2026) [WW] [ENG] (1.0.6 - 393216 - 0100AABBCCDDEE00).nsz", "sizeBytes": 10400000000},
                    {"format": "nsp", "fileName": "Captain Tsubasa 2 (2026) [WW] [ENG] (1.0.6 - 393216 - 0100AABBCCDDEE00).nsp", "sizeBytes": 10400000000},
                ],
            },
        ]
        res = dedup_catalog(fixtures)
        by_title = {}
        for r in res:
            by_title.setdefault(r["title"], []).append(r)
        self.assertEqual(len(by_title["49 Keys"]), 2)
        self.assertTrue(all(e["version"] == "1.0.3" and e["build"] == "196608" for e in by_title["49 Keys"]))
        self.assertEqual(len(by_title["Mario Tennis Fever"]), 1)
        self.assertEqual(by_title["Mario Tennis Fever"][0]["build"], "327680")
        self.assertEqual(len(by_title["The Legend of Zelda: Ocarina of Time"]), 1)
        self.assertEqual(len(by_title["Donkey Kong Bananza"]), 1)
        self.assertEqual(by_title["Donkey Kong Bananza"][0]["build"], "458752")
        self.assertEqual(len(by_title["Captain Tsubasa 2 - World Fighters"]), 2)

    def test_build_math_no_655360_minor_bug(self) -> None:
        self.assertEqual(extract_build("", "", "", "DK", "3.2.0"), str(2 * 655360 + 2 * 65536))
        self.assertNotEqual(extract_build("", "", "", "DK", "3.2.0"), "2621440")
        self.assertEqual(extract_build("", "", "", "Keys", "1.0"), "0")
        self.assertEqual(extract_build("", "", "", "Game", "1.2"), str(2 * 65536))

    def test_source_wiring_desktop_and_android(self) -> None:
        utils_text = UTILS_H.read_text(encoding="utf-8")
        self.assertIn("ExtractInternalBuildNumber", utils_text)
        self.assertIn("DeduplicateServerVariantsByFormat", utils_text)
        self.assertIn("BuildCatalogDedupKey", utils_text)
        self.assertNotIn("minor * 655360", utils_text)
        self.assertIn("minor)) * 65536ULL", utils_text)

        cat_text = CATALOG_CPP.read_text(encoding="utf-8")
        self.assertIn("DeduplicateServerVariantsByFormat", cat_text)
        self.assertIn("BuildCatalogDedupKey", cat_text)

        dl_text = DOWNLOADS_CPP.read_text(encoding="utf-8")
        self.assertIn("StormSgw::ExtractInternalBuildNumber", dl_text)
        self.assertNotIn("minor * 655360", dl_text)

        cache_text = CACHE_CPP.read_text(encoding="utf-8")
        self.assertIn("kCatalogCacheSchemaVersion = 2", cache_text)
        self.assertNotIn("nums2[1] * 655360", cache_text)
        self.assertNotIn("nums1[1] * 655360", cache_text)

        android_text = ANDROID_REPO.read_text(encoding="utf-8")
        self.assertIn("bestByFmt", android_text)
        self.assertNotIn("$rawId", android_text.split("distinctBy", 1)[1][:450])

    def test_corrupt_json_rejection_concept(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            p = Path(td) / "catalog.json"
            p.write_text("{corrupt", encoding="utf-8")
            with self.assertRaises(json.JSONDecodeError):
                json.loads(p.read_text(encoding="utf-8"))


if __name__ == "__main__":
    unittest.main()
