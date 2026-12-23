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
DIALOG_CPP = BUILD_DIR / "src" / "storm_switch" / "storm_games_world_dialog.cpp"
HELPERS_CPP = BUILD_DIR / "src" / "storm_switch" / "storm_games_world_helpers.cpp"
DOWNLOADS_CPP = BUILD_DIR / "src" / "storm_switch" / "storm_games_world_downloads.cpp"
CACHE_CPP = BUILD_DIR / "src" / "storm_switch" / "storm_catalog_cache.cpp"
ANDROID_MODELS = (
    BUILD_DIR
    / "src/android/app/src/main/java/org/yuzu/yuzu_emu/fragments/StormWorldModels.kt"
)
ANDROID_REPO = (
    BUILD_DIR
    / "src/android/app/src/main/java/org/yuzu/yuzu_emu/fragments/StormWorldCatalogRepository.kt"
)
ANDROID_DIALOG = (
    BUILD_DIR
    / "src/android/app/src/main/java/org/yuzu/yuzu_emu/fragments/StormGamesWorldDialogFragment.kt"
)
ANDROID_VM = (
    BUILD_DIR
    / "src/android/app/src/main/java/org/yuzu/yuzu_emu/fragments/StormGamesWorldViewModel.kt"
)


def normalize_unicode_dashes_ascii(value: str) -> str:
    for ch in ("\u2012", "\u2013", "\u2014", "\u2015", "\uA789"):
        value = value.replace(ch, "-")
    return value


def normalize_ru_tag_in_title(value: str) -> str:
    if not value:
        return value

    def _repl(m: re.Match[str]) -> str:
        inner_trim = m.group(1).strip()
        if inner_trim.lower() == "ru":
            return "[RUS]"
        if re.search(r"\bmod\b", inner_trim, flags=re.IGNORECASE):
            inner = normalize_unicode_dashes_ascii(inner_trim)
            inner = re.sub(r"\s*-\s*", " - ", inner)
            inner = re.sub(r"\s+", " ", inner)
            inner = re.sub(r"\bru\b", "RUS", inner, flags=re.IGNORECASE)
            return f"[{inner.strip()}]"
        return m.group(0)

    return re.sub(r"\[([^\]\r\n]+)\]", _repl, value)


def clean_mod_lang_tag(raw: str) -> str:
    s = normalize_unicode_dashes_ascii(raw).strip()
    while s.startswith("[") and s.endswith("]") and len(s) >= 2:
        s = s[1:-1].strip()
    s = re.sub(r"\s+", " ", s.replace("[", "").replace("]", "")).strip()
    if not s:
        return ""
    if re.fullmatch(r"mod", s, flags=re.IGNORECASE):
        return "MOD"
    m = re.fullmatch(r"mod(?:\s*-\s*|\s+)(.+)", s, flags=re.IGNORECASE)
    if m:
        body = m.group(1).strip()
        body = re.sub(r"\s*-\s*", " - ", body)
        body = re.sub(r"\b(?:ru|rus)\b", "RUS", body, flags=re.IGNORECASE)
        body = re.sub(r"\beng\b", "ENG", body, flags=re.IGNORECASE)
        body = re.sub(r"\bm\.\s*(?=(?:RUS|ENG)\b)", "M. ", body, flags=re.IGNORECASE)
        body = re.sub(r"\s+", " ", body).strip()
        return f"MOD - {body}" if body else "MOD"
    if re.search(r"\bmod\b", s, flags=re.IGNORECASE) and "-" in s:
        s = re.sub(r"\bmod\b", "MOD", s, flags=re.IGNORECASE)
        s = re.sub(r"\s*-\s*", " - ", s)
        s = re.sub(r"\b(?:ru|rus)\b", "RUS", s, flags=re.IGNORECASE)
        s = re.sub(r"\beng\b", "ENG", s, flags=re.IGNORECASE)
        s = re.sub(r"\bm\.\s*(?=(?:RUS|ENG)\b)", "M. ", s, flags=re.IGNORECASE)
        s = re.sub(r"\s+", " ", s).strip()
        return s
    return ""


def is_mod_language_tag(raw: str) -> bool:
    return bool(clean_mod_lang_tag(raw))


def normalize_language_token(raw: str) -> str:
    s = normalize_unicode_dashes_ascii(raw).strip()
    while s.startswith("[") and s.endswith("]") and len(s) >= 2:
        s = s[1:-1].strip()
    s = re.sub(r"\s+", " ", s.replace("[", "").replace("]", "")).strip()
    if not s:
        return ""
    mod_clean = clean_mod_lang_tag(s)
    if mod_clean:
        return mod_clean
    upper = s.upper()
    if upper in ("RU", "RUS"):
        return "RUS"
    if upper in ("EN", "ENG"):
        return "ENG"
    if upper == "MULTI":
        return "Multi"
    if 2 <= len(s) <= 3 and all(("a" <= ch <= "z") or ("A" <= ch <= "Z") for ch in s):
        return upper
    return s


def normalize_text_langs(
    raw_langs: list[str], title: str = "", final_title: str = "", file_name: str = ""
) -> list[str]:
    official: list[str] = []
    mods: list[str] = []
    has_official_rus = False

    def add_token(candidate: str) -> None:
        nonlocal has_official_rus
        norm = normalize_language_token(candidate)
        if not norm:
            return
        if is_mod_language_tag(norm):
            if not any(x.lower() == norm.lower() for x in mods):
                mods.append(norm)
            return
        if norm.upper() == "RUS":
            has_official_rus = True
        if not any(x.lower() == norm.lower() for x in official):
            official.append(norm)

    def add_segment(seg: str, strict_official_only: bool) -> None:
        trimmed = normalize_unicode_dashes_ascii(seg).strip()
        if not trimmed:
            return
        if re.match(r"^mod\b", trimmed, flags=re.IGNORECASE):
            add_token(trimmed)
            return
        if "+" in trimmed:
            parts = trimmed.split("+")
            for idx, part in enumerate(parts):
                p = part.strip()
                if not p:
                    continue
                if re.match(r"^mod\b", p, flags=re.IGNORECASE):
                    add_token(" + ".join(x.strip() for x in parts[idx:]))
                    break
                if not strict_official_only or re.fullmatch(r"ru|rus|en|eng", p, flags=re.IGNORECASE):
                    add_token(p)
            return
        if not strict_official_only or re.fullmatch(r"ru|rus|en|eng", trimmed, flags=re.IGNORECASE):
            add_token(trimmed)

    for raw in raw_langs:
        entry = raw.strip()
        if not entry:
            continue
        if "[" in entry and "]" in entry:
            last_pos = 0
            for m in re.finditer(r"\[([^\]\r\n]+)\]", entry):
                outside = entry[last_pos : m.start()]
                for part in outside.split(","):
                    if part.strip():
                        add_segment(part, False)
                add_segment(m.group(1), False)
                last_pos = m.end()
            for part in entry[last_pos:].split(","):
                if part.strip():
                    add_segment(part, False)
        elif "," in entry and not re.match(r"^mod\b", entry, flags=re.IGNORECASE):
            for part in entry.split(","):
                if part.strip():
                    add_segment(part, False)
        else:
            add_segment(entry, False)

    for src in (final_title, title, file_name):
        if not src:
            continue
        for m in re.finditer(r"\[([^\]\r\n]+)\]", src):
            add_segment(m.group(1), True)

    out: list[str] = []
    if has_official_rus:
        out.extend(["RUS", "ENG"])
        for lang in official:
            if lang.upper() not in ("RUS", "ENG"):
                out.append(lang)
    else:
        out.extend(official)
    for mod in mods:
        if not any(x.lower() == mod.lower() for x in out):
            out.append(mod)
    return out


def matches_rus_filter(text_langs: list[str], title: str, final_title: str) -> bool:
    if any(
        re.search(r"\b(?:ru|rus|russian)\b", lang, flags=re.IGNORECASE) or "рус" in lang.lower()
        for lang in text_langs
    ):
        return True
    rx = re.compile(
        r"\[\s*ru(?:s)?\s*\]|\(\s*ru(?:s)?\s*\)|\bmod\s*-\s*(?:m\.\s*)?ru(?:s)?\b|рус|русификатор|озвучка",
        flags=re.IGNORECASE,
    )
    return bool(rx.search(title) or rx.search(final_title))


def matches_eng_filter(
    text_langs: list[str], title: str, final_title: str, regions: list[str] | None = None
) -> bool:
    if any(re.search(r"\b(?:en|eng|english)\b", lang, flags=re.IGNORECASE) for lang in text_langs):
        return True
    rx = re.compile(r"\[\s*en(?:g)?\s*\]|\(\s*en(?:g)?\s*\)|\benglish\b", flags=re.IGNORECASE)
    if rx.search(title) or rx.search(final_title):
        return True
    return any(r.upper() in ("US", "USA", "EUR") for r in (regions or []))


def matches_mod_filter(
    text_langs: list[str], title: str, final_title: str, mod_count: int = 0
) -> bool:
    if mod_count > 0:
        return True
    rx = re.compile(r"\bmod\b|русификатор|озвучка", flags=re.IGNORECASE)
    return any(rx.search(lang) for lang in text_langs) or bool(rx.search(title) or rx.search(final_title))


def matches_language_search(text_langs: list[str], query: str) -> bool:
    q = normalize_unicode_dashes_ascii(query).strip().lower()
    if not q:
        return False
    while q.startswith("[") and q.endswith("]") and len(q) >= 2:
        q = q[1:-1].strip()
    if q == "ru":
        q = "rus"
    elif q == "en":
        q = "eng"
    return any(q in normalize_unicode_dashes_ascii(lang).lower() for lang in text_langs)


def normalize_catalog_object(obj: dict) -> tuple[dict, bool]:
    out = dict(obj)
    changed = False
    raw_title = str(out.get("title", ""))
    norm_title = normalize_ru_tag_in_title(raw_title)
    if norm_title != raw_title:
        out["title"] = norm_title
        changed = True
    raw_final = str(out.get("finalTitle", ""))
    norm_final = normalize_ru_tag_in_title(raw_final)
    if norm_final != raw_final:
        out["finalTitle"] = norm_final
        changed = True
    raw_langs = [str(x) for x in (out.get("textLangs") or [])]
    norm_langs = normalize_text_langs(raw_langs, norm_title, norm_final, str(out.get("fileName", "")))
    if norm_langs != raw_langs:
        out["textLangs"] = norm_langs
        changed = True
    return out, changed


def normalize_stem(file_name: str) -> str:
    s = file_name.strip().replace("\\", "/").split("/")[-1]
    s = re.sub(r"\.(nsz|nsp|xci|xcz)$", "", s, flags=re.IGNORECASE)
    for ch in (":", "/", "\\"):
        s = s.replace(ch, "-")
    s = normalize_unicode_dashes_ascii(s)
    s = normalize_ru_tag_in_title(s)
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

    def test_ru_to_rus_normalization_and_dedup(self) -> None:
        self.assertEqual(
            normalize_ru_tag_in_title("Donkey Kong Bananza (2025) [WW] [RU] (3.2.0)"),
            "Donkey Kong Bananza (2025) [WW] [RUS] (3.2.0)",
        )
        self.assertEqual(
            normalize_ru_tag_in_title("Game [ru]"),
            "Game [RUS]",
        )
        self.assertEqual(
            normalize_ru_tag_in_title("Game [ Ru ]"),
            "Game [RUS]",
        )
        self.assertEqual(
            normalize_ru_tag_in_title("Run Away [EN]"),
            "Run Away [EN]",
        )
        self.assertEqual(
            normalize_ru_tag_in_title("Game [MOD - M. RU]"),
            "Game [MOD - M. RUS]",
        )
        self.assertEqual(
            normalize_ru_tag_in_title("Game [MOD \u2013 ru]"),
            "Game [MOD - RUS]",
        )
        self.assertEqual(
            normalize_stem("Donkey Kong [WW] [RU] (3.2.0).nsz"),
            normalize_stem("Donkey Kong [WW] [RUS] (3.2.0).nsz"),
        )

    def test_auto_eng_for_official_rus_without_duplicates(self) -> None:
        self.assertEqual(normalize_text_langs(["RUS"]), ["RUS", "ENG"])
        self.assertEqual(normalize_text_langs(["RU"]), ["RUS", "ENG"])
        self.assertEqual(normalize_text_langs(["ru"]), ["RUS", "ENG"])
        self.assertEqual(normalize_text_langs(["ENG", "RUS"]), ["RUS", "ENG"])
        self.assertEqual(normalize_text_langs(["en", "ru"]), ["RUS", "ENG"])
        self.assertEqual(normalize_text_langs(["RUS", "ENG"]), ["RUS", "ENG"])
        self.assertEqual(normalize_text_langs(["ENG", "FRA", "RUS"]), ["RUS", "ENG", "FRA"])
        self.assertEqual(
            normalize_text_langs([], "", "Donkey Kong Bananza (2025) [WW] [RU] (3.2.0)"),
            ["RUS", "ENG"],
        )
        # Non-RUS games must not gain RUS or ENG unexpectedly
        self.assertEqual(normalize_text_langs(["ENG"]), ["ENG"])
        self.assertEqual(normalize_text_langs(["JPN"]), ["JPN"])
        self.assertEqual(normalize_text_langs(["Multi"]), ["Multi"])

    def test_mod_tags_strip_brackets_and_no_false_eng(self) -> None:
        self.assertEqual(
            normalize_text_langs(
                [],
                "49 Keys",
                "49 Keys (2024) [WW] [MOD - M. RUS] (1.0.3 - 196608 - 0100D2601F3FE000) (1G+1U+1M)",
            ),
            ["MOD - M. RUS"],
        )
        self.assertEqual(
            normalize_text_langs(["[MOD - M. RUS]"]),
            ["MOD - M. RUS"],
        )
        self.assertEqual(
            normalize_text_langs(["[MOD - RUS]"]),
            ["MOD - RUS"],
        )
        self.assertEqual(
            normalize_text_langs(["[mod \u2013 m. ru]"]),
            ["MOD - M. RUS"],
        )
        self.assertEqual(
            normalize_text_langs(["MOD-RUS"]),
            ["MOD - RUS"],
        )
        # Official RUS + MOD together must auto-add ENG and keep MOD tag without brackets
        self.assertEqual(
            normalize_text_langs(
                ["RUS"],
                "It Takes Two",
                "It Takes Two [WW] [RUS + MOD - RUS VOICE] (1.0.3 - 196608 - 010092A0172E4000) (1G+1U+2D+1M)",
            ),
            ["RUS", "ENG", "MOD - RUS VOICE"],
        )
        self.assertEqual(
            normalize_text_langs(["RU", "[MOD - M. RUS]"]),
            ["RUS", "ENG", "MOD - M. RUS"],
        )

    def test_language_filters_and_search(self) -> None:
        keys_title = "49 Keys (2024) [WW] [MOD - M. RUS] (1.0.3)"
        keys_langs = normalize_text_langs([], "49 Keys", keys_title)
        self.assertTrue(matches_rus_filter(keys_langs, "49 Keys", keys_title))
        self.assertFalse(matches_eng_filter(keys_langs, "49 Keys", keys_title, []))
        self.assertTrue(matches_mod_filter(keys_langs, "49 Keys", keys_title, 0))
        self.assertTrue(matches_language_search(keys_langs, "mod"))
        self.assertTrue(matches_language_search(keys_langs, "mod - m. rus"))
        self.assertTrue(matches_language_search(keys_langs, "ru"))
        self.assertTrue(matches_language_search(keys_langs, "[RU]"))
        self.assertFalse(matches_language_search(keys_langs, "eng"))

        dk_title = "Donkey Kong Bananza (2025) [WW] [RUS] (3.2.0)"
        dk_langs = normalize_text_langs(["RU"], "Donkey Kong Bananza", dk_title)
        self.assertTrue(matches_rus_filter(dk_langs, "Donkey Kong Bananza", dk_title))
        self.assertTrue(matches_eng_filter(dk_langs, "Donkey Kong Bananza", dk_title, []))
        self.assertFalse(matches_mod_filter(dk_langs, "Donkey Kong Bananza", dk_title, 0))
        self.assertTrue(matches_language_search(dk_langs, "rus"))
        self.assertTrue(matches_language_search(dk_langs, "ru"))
        self.assertTrue(matches_language_search(dk_langs, "eng"))
        self.assertTrue(matches_language_search(dk_langs, "en"))
        self.assertGreaterEqual(len(dk_langs), 2)

        # Ensure words containing "ru" or "mod" do not falsely match
        self.assertFalse(matches_rus_filter(["ENG"], "Run Away", "Run Away [WW] [ENG]"))
        self.assertFalse(matches_mod_filter(["ENG"], "Modern Life", "Modern Life [WW] [ENG]", 0))

    def test_cache_reload_roundtrip_self_heal(self) -> None:
        stale_cache = [
            {
                "id": 1916,
                "title": "Donkey Kong Bananza",
                "finalTitle": "Donkey Kong Bananza (2025) [WW] [RU] (3.2.0 - 458752 - 040074A01BF12000) (1G+1U+1D)",
                "textLangs": ["RU"],
            },
            {
                "id": 3444,
                "title": "49 Keys",
                "finalTitle": "49 Keys (2024) [WW] [MOD - M. RUS] (1.0.3 - 196608 - 0100D2601F3FE000) (1G+1U+1M)",
                "textLangs": ["[MOD - M. RUS]"],
            },
            {
                "id": 1308,
                "title": "It Takes Two",
                "finalTitle": "It Takes Two [WW] [RUS + MOD - RUS VOICE] (1.0.3 - 196608 - 010092A0172E4000) (1G+1U+2D+1M)",
                "textLangs": ["RUS"],
            },
        ]
        with tempfile.TemporaryDirectory() as td:
            p = Path(td) / "catalog.json"
            p.write_text(json.dumps(stale_cache, ensure_ascii=False), encoding="utf-8")

            loaded = json.loads(p.read_text(encoding="utf-8"))
            healed = []
            any_changed = False
            for obj in loaded:
                norm_obj, changed = normalize_catalog_object(obj)
                healed.append(norm_obj)
                any_changed = any_changed or changed
            self.assertTrue(any_changed)
            p.write_text(json.dumps(healed, ensure_ascii=False), encoding="utf-8")

            reloaded = json.loads(p.read_text(encoding="utf-8"))
            self.assertEqual(
                reloaded[0]["finalTitle"],
                "Donkey Kong Bananza (2025) [WW] [RUS] (3.2.0 - 458752 - 040074A01BF12000) (1G+1U+1D)",
            )
            self.assertEqual(reloaded[0]["textLangs"], ["RUS", "ENG"])
            self.assertEqual(reloaded[1]["textLangs"], ["MOD - M. RUS"])
            self.assertEqual(reloaded[2]["textLangs"], ["RUS", "ENG", "MOD - RUS VOICE"])

            # Second pass must be idempotent (no further changes needed)
            any_changed_second = any(normalize_catalog_object(obj)[1] for obj in reloaded)
            self.assertFalse(any_changed_second)

    def test_language_normalization_wiring_and_ascii_dashes(self) -> None:
        utils_text = UTILS_H.read_text(encoding="utf-8")
        for sym in (
            "NormalizeRuTagInTitle",
            "CleanModLangTag",
            "NormalizeTextLangs",
            "NormalizeCatalogJsonObject",
            "NormalizeCatalogJsonArray",
            "MatchesRusFilter",
            "MatchesModFilter",
            "MatchesLanguageSearch",
        ):
            self.assertIn(sym, utils_text)

        cat_text = CATALOG_CPP.read_text(encoding="utf-8")
        self.assertIn("StormSgw::NormalizeCatalogJsonObject", cat_text)
        self.assertIn("StormSgw::NormalizeRuTagInTitle", cat_text)
        self.assertIn("StormSgw::NormalizeTextLangs", cat_text)
        self.assertIn("StormSgw::MatchesRusFilter", cat_text)
        self.assertIn("StormSgw::MatchesModFilter", cat_text)
        self.assertIn("StormSgw::MatchesLanguageSearch", cat_text)

        dlg_text = DIALOG_CPP.read_text(encoding="utf-8")
        self.assertIn("StormSgw::NormalizeCatalogJsonArray", dlg_text)

        helpers_text = HELPERS_CPP.read_text(encoding="utf-8")
        self.assertIn("StormSgw::MatchesModFilter", helpers_text)

        models_text = ANDROID_MODELS.read_text(encoding="utf-8")
        for sym in (
            "normalizeRuTagInTitle",
            "cleanModLangTag",
            "normalizeTextLangs",
            "matchesRusFilter",
            "matchesEngFilter",
            "matchesModFilter",
            "matchesLanguageSearch",
        ):
            self.assertIn(sym, models_text)

        repo_text = ANDROID_REPO.read_text(encoding="utf-8")
        self.assertIn("cacheNeedsHeal", repo_text)
        self.assertIn("StormWorldGameItem.normalizeTextLangs", repo_text)
        self.assertIn("StormWorldGameItem.normalizeRuTagInTitle", repo_text)

        android_dlg_text = ANDROID_DIALOG.read_text(encoding="utf-8")
        self.assertNotIn('filterNot { it.contains("MOD", ignoreCase = true) }', android_dlg_text)
        self.assertIn("StormWorldGameItem.normalizeTextLangs", android_dlg_text)

        vm_text = ANDROID_VM.read_text(encoding="utf-8")
        self.assertIn("StormWorldGameItem.matchesRusFilter", vm_text)
        self.assertIn("StormWorldGameItem.matchesEngFilter", vm_text)
        self.assertIn("StormWorldGameItem.matchesModFilter", vm_text)
        self.assertIn("StormWorldGameItem.matchesLanguageSearch", vm_text)

        # Ensure zero literal forbidden unicode dashes in all edited source files
        forbidden = ("\u2012", "\u2013", "\u2014", "\u2015")
        for path in (
            UTILS_H,
            CATALOG_CPP,
            DIALOG_CPP,
            HELPERS_CPP,
            ANDROID_MODELS,
            ANDROID_REPO,
            ANDROID_DIALOG,
            ANDROID_VM,
        ):
            txt = path.read_text(encoding="utf-8")
            for ch in forbidden:
                self.assertNotIn(ch, txt, f"Forbidden dash U+{ord(ch):04X} found in {path}")


if __name__ == "__main__":
    unittest.main()
