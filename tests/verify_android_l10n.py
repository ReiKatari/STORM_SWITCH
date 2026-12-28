#!/usr/bin/env python3
"""J-01..J-03, J-05..J-07, J-11, J-12, J-15: Android localization CI gate and obsolete-key cleaner."""

from __future__ import annotations

import argparse
import pathlib
import re
import sys
import xml.etree.ElementTree as ET

MANDATORY_LOCALES = (
    "values-ru",
    "values-de",
    "values-fr",
    "values-ja",
    "values-zh-rCN",
    "values-zh",
    "values-zh-rTW",
    "values-es",
    "values-it",
    "values-ko",
    "values-pt",
    "values-pt-rBR",
    "values-hi",
    "values-ar",
    "values-uk",
    "values-vi",
    "values-be",
    "values-ur",
    "values-bn",
)

URL_RE = re.compile(r"^https?://\S+$")
UNIT_OR_FMT_RE = re.compile(
    r"^(?:"
    r"[:\s]*(?:%\d*\$?[sdfox%][\s/.,:\-•°CGBMBKBHzms%]*)+|"
    r"[\s%0-9$.:#/+xX°C\-_•|()\[\],;=<>]+(?:Hz|MHz|GHz|FPS|MB|GB|KB|TB|PB|EB|B|ms|dp|px|p|K|x|X)?"
    r")$"
)

# Universal brand, hardware, protocol, unit, and format-only values legitimately identical to EN.
BRAND_ALLOWLIST_VALUES: frozenset[str] = frozenset(
    {
        "STORM",
        "STORM SWITCH",
        "STORM GAMES WORLD",
        "STORM TRANSLATOR",
        "STORM DRIVER",
        "STORM COMPILER (NCE)",
        "STORM COMPILER (JIT)",
        "STORM SmartDNS (87.255.6.63)",
        "Eden",
        "Yuzu",
        "Ryujinx",
        "Citra",
        "Nintendo",
        "Nintendo Switch",
        "Nintendo Switch 2",
        "Switch",
        "Switch 1",
        "Switch 2",
        "Switch (%1$d)",
        "Switch 2 (%1$d)",
        "Switch 2 Online / NPLN",
        "Nintendo Switch (%1$d)",
        "Nintendo Switch 2 (%1$d)",
        "%1$s (Nintendo Switch: %2$d | Nintendo Switch 2: %3$d)",
        "Joy-Con",
        "Amiibo",
        "amiibo",
        "Amiibo: %1$s",
        "Qlaunch",
        "QLaunch",
        "Mii",
        "Material You",
        "Oboe",
        "Cubeb",
        "OpenAL",
        "AAudio",
        "SDL",
        "SDL2",
        "SDL3",
        "Vulkan",
        "OpenGL",
        "SPIR-V",
        "GLSL",
        "GLASM",
        "NVDEC",
        "NCE",
        "JIT",
        "Dynarmic",
        "Fastmem",
        "Turnip",
        "Turnip (Adreno)",
        "Mali (malisx2 / PanVK)",
        "Banana Native (nxnative)",
        "FSR",
        "FXAA",
        "SMAA",
        "MSAA",
        "TAA",
        "DLSS",
        "ASTC",
        "BC1",
        "BC3",
        "BC7",
        "RGBA8",
        "RGBA",
        "VSync",
        "FIFO",
        "Mailbox",
        "CPU",
        "CPU:",
        "GPU",
        "GPU:",
        "SoC",
        "SOC:",
        "RAM",
        "RAM:",
        "DRAM",
        "VRAM",
        "FPS",
        "API",
        "IPC",
        "HLE",
        "LLE",
        "LDN",
        "LAN",
        "WLAN",
        "DNS",
        "HTTP",
        "HTTPS",
        "TLS",
        "SSL",
        "SHA-256",
        "TCP",
        "UDP",
        "MTU",
        "IPv4",
        "IPv6",
        "NPLN",
        "NFC",
        "USB",
        "HID",
        "MAC",
        "URL",
        "ID",
        "PIN",
        "PC",
        "TOP",
        "A-Z",
        "Z-A",
        "GitHub",
        "GitHub Releases",
        "Discord",
        "Patreon",
        "Reddit",
        "YouTube",
        "Telegram",
        "GameBanana",
        "Cloudflare (1.1.1.1)",
        "Google Public DNS (8.8.8.8)",
        "AdGuard DNS (94.140.14.14)",
        "Quad9 (9.9.9.9)",
        "2K / FSR",
        "OK",
        "B",
        "KB",
        "MB",
        "GB",
        "TB",
        "PB",
        "EB",
        "FPS: %s",
        "%s °C",
        "%1$s / %2$s GB",
        "%1$d KB",
        "%.1f MB",
        "%1$.1f / %2$.1f MB",
        "%.1f MB/s",
        "+%1$d MOD",
        "ZL",
        "ZR",
        "SL",
        "SR",
        "GL",
        "GR",
        "L",
        "R",
        "L3",
        "R3",
        "A",
        "B",
        "X",
        "Y",
        "D-Pad",
        "STORM Aurora Glass 3D",
        "Switch 2 Pro Magnetic",
        "Cyberpunk Edge Neon",
        "OLED Ghost Wireframe",
        "Titanium Mecha Tactical",
        "Hyrule Relic Gold",
        "Sanctuary Blood Rune",
        "Arcade Candy Tactile 3D",
        "Liquid Quartz Frost",
        "Retro Pixel Matrix",
    }
)

# Strictly single-word dictionary cognates / standard loanwords per Latin-script locale.
# Multi-word English UI strings are NEVER allowed here.
LOCALE_COGNATE_ALLOWLIST: dict[str, frozenset[str]] = {
    "values-de": frozenset(
        {
            "AUTO-FIX",
            "Album",
            "Applets",
            "Audio",
            "Build",
            "C-Stick",
            "Celsius",
            "Chat",
            "China",
            "Fahrenheit",
            "Firmware",
            "Global",
            "Hacks",
            "Hardware",
            "Hybrid",
            "Info",
            "Japan",
            "Korea",
            "Minus",
            "Moderation",
            "Offline",
            "Paranoid",
            "Pause",
            "Plus",
            "Port",
            "Smartphone",
            "Standard",
            "Start",
            "System",
            "System:",
            "Tablet",
            "Taiwan",
            "Ticks",
            "USA",
            "Version",
            "Vibration",
        }
    ),
    "values-fr": frozenset(
        {
            "Album",
            "Applets",
            "Capture",
            "Celsius",
            "Description",
            "Europe",
            "Extensions",
            "Fahrenheit",
            "Firmware",
            "Global",
            "Minutes",
            "Notifications",
            "Orientation",
            "Pause",
            "Plus",
            "Port",
            "Portrait",
            "Shader(s)",
            "Smartphone",
            "Standard",
            "Strict",
            "Version",
            "Vibration",
            "Volume",
            "h",
            "m",
            "s",
        }
    ),
    "values-es": frozenset(
        {
            "Audio",
            "Australia",
            "Celsius",
            "Chat",
            "China",
            "Error",
            "Fahrenheit",
            "Firmware",
            "General",
            "Global",
            "Hardware",
            "h",
            "m",
            "s",
        }
    ),
    "values-it": frozenset(
        {
            "Album",
            "Audio",
            "Australia",
            "Celsius",
            "Chat",
            "Debug",
            "Fahrenheit",
            "Firmware",
            "Hardware",
            "Home",
            "Password",
            "Smartphone",
            "Standard",
            "Tablet",
            "Taiwan",
            "USA",
            "Volume",
            "h",
            "m",
            "s",
        }
    ),
    "values-pt": frozenset(
        {
            "Celsius",
            "Chat",
            "China",
            "Fahrenheit",
            "Firmware",
            "Global",
            "Hacks",
            "Hardware",
            "Offline",
            "Shader(s)",
            "Smartphone",
            "Tablet",
            "Taiwan",
            "Volume",
            "h",
        }
    ),
    "values-pt-rBR": frozenset(
        {
            "Celsius",
            "Chat",
            "China",
            "Fahrenheit",
            "Firmware",
            "Global",
            "Hacks",
            "Hardware",
            "Offline",
            "Shader(s)",
            "Smartphone",
            "Tablet",
            "Taiwan",
            "Volume",
            "h",
        }
    ),
}


def load_translatable_strings(locale_dir: pathlib.Path) -> dict[str, str]:
    strings: dict[str, str] = {}
    for xml_path in sorted(locale_dir.glob("strings*.xml")):
        root = ET.parse(str(xml_path)).getroot()
        for elem in root.findall("string"):
            if elem.attrib.get("translatable") == "false":
                continue
            name = elem.attrib.get("name")
            if name:
                raw = "".join([elem.text or ""] + [ET.tostring(c, encoding="unicode") for c in elem])
                strings[name] = raw
    return strings


def load_translatable_keys(locale_dir: pathlib.Path) -> set[str]:
    return set(load_translatable_strings(locale_dir).keys())


def is_allowlisted_identical(locale: str, value: str) -> bool:
    v = value.strip()
    if not v:
        return True
    if URL_RE.match(v) or not re.search(r"[A-Za-z]", v) or UNIT_OR_FMT_RE.match(v):
        return True
    if v in BRAND_ALLOWLIST_VALUES:
        return True
    if v in LOCALE_COGNATE_ALLOWLIST.get(locale, frozenset()):
        return True
    return False


def verify_android_localization(res_dir: pathlib.Path) -> tuple[int, dict[str, list[str]]]:
    base_dir = res_dir / "values"
    if not base_dir.is_dir():
        raise FileNotFoundError(f"Base Android res directory not found: {base_dir}")

    base_keys = load_translatable_keys(base_dir)
    failures: dict[str, list[str]] = {}
    for locale in MANDATORY_LOCALES:
        loc_dir = res_dir / locale
        if not loc_dir.is_dir():
            failures[locale] = sorted(base_keys)
            continue
        loc_keys = load_translatable_keys(loc_dir)
        missing = sorted(base_keys - loc_keys)
        if missing:
            failures[locale] = missing
    return len(base_keys), failures


def verify_no_untranslated_english(res_dir: pathlib.Path) -> tuple[int, dict[str, list[str]]]:
    base_dir = res_dir / "values"
    base_strings = load_translatable_strings(base_dir)
    failures: dict[str, list[str]] = {}
    for locale in MANDATORY_LOCALES:
        loc_dir = res_dir / locale
        if not loc_dir.is_dir():
            continue
        loc_strings = load_translatable_strings(loc_dir)
        untranslated = [
            key
            for key, en_val in base_strings.items()
            if key in loc_strings
            and loc_strings[key].strip() == en_val.strip()
            and not is_allowlisted_identical(locale, en_val)
        ]
        if untranslated:
            failures[locale] = sorted(untranslated)
    return len(base_strings), failures


STRICT_JAVA_FMT_RE = re.compile(
    r"%(?:(?P<idx>\d+)\$)?(?P<flags>[-#+0,(]*)?(?P<width>\d+)?(?:\.(?P<prec>\d+))?(?P<conv>[bBhHsScCdoxXeEfgGaAtTn%])"
)


def parse_java_format_signature(text: str) -> tuple[dict[int, set[str]], int]:
    """Returns ({arg_index: {conversion_group}}, unindexed_spec_count)."""
    if not text:
        return {}, 0
    arg_types: dict[int, set[str]] = {}
    pos = 0
    unindexed = 0
    for m in STRICT_JAVA_FMT_RE.finditer(text):
        conv = m.group("conv")
        if conv in ("%", "n"):
            continue
        raw = m.group(0)
        if raw.startswith("%,") and not m.group("idx") and not m.group("width"):
            continue
        idx_s = m.group("idx")
        if idx_s is not None:
            idx = int(idx_s)
        else:
            unindexed += 1
            pos += 1
            idx = pos
        cl = conv.lower()
        if cl in ("d", "o", "x"):
            grp = "int"
        elif cl in ("f", "e", "g", "a"):
            grp = "float"
        elif cl == "s":
            grp = "str"
        else:
            grp = cl
        arg_types.setdefault(idx, set()).add(grp)
    return arg_types, unindexed


def load_all_strings_with_attrs(locale_dir: pathlib.Path) -> dict[str, tuple[str, str]]:
    out: dict[str, tuple[str, str]] = {}
    for xml_path in sorted(locale_dir.glob("strings*.xml")):
        root = ET.parse(str(xml_path)).getroot()
        for elem in root.findall("string"):
            name = elem.attrib.get("name")
            if name:
                raw = "".join([elem.text or ""] + [ET.tostring(c, encoding="unicode") for c in elem])
                out[name] = (elem.attrib.get("formatted", ""), raw)
    return out


def load_plurals(locale_dir: pathlib.Path) -> dict[str, list[tuple[str, str]]]:
    out: dict[str, list[tuple[str, str]]] = {}
    xml_path = locale_dir / "strings.xml"
    if not xml_path.is_file():
        return out
    root = ET.parse(str(xml_path)).getroot()
    for pl in root.findall("plurals"):
        name = pl.attrib.get("name")
        if name:
            items = [(it.attrib.get("quantity", ""), it.text or "") for it in pl.findall("item")]
            out[name] = items
    return out


def verify_format_placeholders(res_dir: pathlib.Path) -> tuple[int, list[str]]:
    """J-03: Validates Java/Android format placeholders across ALL values* dirs (<string> and <plurals>)."""
    base_dir = res_dir / "values"
    base_strings = load_all_strings_with_attrs(base_dir)
    base_plurals = load_plurals(base_dir)
    dirs = [d for d in sorted(res_dir.glob("values*")) if d.is_dir()]
    errors: list[str] = []

    for d in dirs:
        loc_strings = load_all_strings_with_attrs(d)
        for key, (bfa, braw) in base_strings.items():
            if key not in loc_strings:
                continue
            lfa, lraw = loc_strings[key]
            b_sig, _ = parse_java_format_signature(braw)
            l_sig, l_unidx = parse_java_format_signature(lraw)
            if b_sig and lfa == "false":
                errors.append(f"{d.name}/{key}: bogus formatted='false' on format string")
            if b_sig != l_sig:
                errors.append(f"{d.name}/{key}: format mismatch base={b_sig} loc={l_sig}")
            elif l_unidx >= 2 and lfa != "false":
                errors.append(f"{d.name}/{key}: multiple non-positional format placeholders")
            if l_sig:
                stripped = re.sub(r"%%", "", lraw)
                stripped = STRICT_JAVA_FMT_RE.sub("", stripped)
                if "%" in stripped:
                    errors.append(f"{d.name}/{key}: unescaped bare '%' inside formatted string")

        loc_plurals = load_plurals(d)
        for pname, base_items in base_plurals.items():
            if pname not in loc_plurals or not base_items:
                continue
            base_sig, _ = parse_java_format_signature(base_items[-1][1])
            for qty, text in loc_plurals[pname]:
                l_sig, l_unidx = parse_java_format_signature(text)
                if l_sig != base_sig:
                    errors.append(f"{d.name}/{pname}[{qty}]: plural format mismatch base={base_sig} loc={l_sig}")
                elif l_unidx >= 2:
                    errors.append(f"{d.name}/{pname}[{qty}]: multiple non-positional plural placeholders")
    return len(dirs), errors


def verify_exposed_locales_above_threshold(
    repo_root: pathlib.Path, min_ratio: float = 0.95
) -> tuple[list[str], list[str]]:
    """J-05: Ensures every locale exposed in Android UI / localeFilters meets >=95% translated coverage."""
    res_dir = repo_root / "src" / "android" / "app" / "src" / "main" / "res"
    base_strings = load_translatable_strings(res_dir / "values")
    errors: list[str] = []

    gradle_txt = (repo_root / "src" / "android" / "app" / "build.gradle.kts").read_text(encoding="utf-8")
    m_lf = re.search(r"localeFilters\.addAll\(\s*listOf\(([\s\S]*?)\)\s*\)", gradle_txt)
    if not m_lf:
        return [], ["build.gradle.kts missing androidResources.localeFilters allowlist"]
    exposed_filters = re.findall(r'"([^"]+)"', m_lf.group(1))
    if not exposed_filters:
        return [], ["build.gradle.kts androidResources.localeFilters is empty"]

    for tag in exposed_filters:
        if tag == "en":
            continue
        loc_dir_name = f"values-{tag}"
        loc_dir = res_dir / loc_dir_name
        if not loc_dir.is_dir():
            errors.append(f"localeFilters contains missing dir '{loc_dir_name}'")
            continue
        cur = load_translatable_strings(loc_dir)
        translated = sum(
            1
            for k, en_val in base_strings.items()
            if k in cur and (cur[k].strip() != en_val.strip() or is_allowlisted_identical(loc_dir_name, en_val))
        )
        ratio = translated / max(1, len(base_strings))
        if ratio < min_ratio:
            errors.append(
                f"Exposed locale '{tag}' has only {ratio:.1%} translated ({translated}/{len(base_strings)}), below {min_ratio:.0%}"
            )

    # Verify arrays.xml appLanguageNames/appLanguageValues match count and hide incomplete locales
    arr_root = ET.parse(str(res_dir / "values" / "arrays.xml")).getroot()
    names = []
    values = []
    for elem in arr_root:
        if elem.tag == "string-array" and elem.attrib.get("name") == "appLanguageNames":
            names = [it.text or "" for it in elem.findall("item")]
        elif elem.tag == "integer-array" and elem.attrib.get("name") == "appLanguageValues":
            values = [int(it.text or "-1") for it in elem.findall("item")]
    if len(names) != len(values) or not names:
        errors.append(f"arrays.xml appLanguageNames ({len(names)}) != appLanguageValues ({len(values)})")
    for hidden_name in (
        "app_language_thai",
        "app_language_central_kurdish",
        "app_language_hebrew",
        "app_language_norwegian",
        "app_language_czech",
        "app_language_persian",
        "app_language_hungarian",
        "app_language_indonesian",
        "app_language_polish",
        "app_language_serbian",
    ):
        if any(hidden_name in n for n in names):
            errors.append(f"arrays.xml still exposes incomplete (<95%) locale '{hidden_name}'")

    # Verify YuzuApplication.kt SUPPORTED_LANGUAGE_CODES matches arrays.xml IDs
    yuzu_app = (
        repo_root / "src" / "android" / "app" / "src" / "main" / "java" / "org" / "yuzu" / "yuzu_emu" / "YuzuApplication.kt"
    ).read_text(encoding="utf-8")
    m_map = re.search(r"SUPPORTED_LANGUAGE_CODES\s*:\s*Map<Int,\s*String>\s*=\s*mapOf\(([\s\S]*?)\)", yuzu_app)
    if not m_map:
        errors.append("YuzuApplication.kt missing SUPPORTED_LANGUAGE_CODES map")
    else:
        mapped_ids = sorted(int(x) for x in re.findall(r"(\d+)\s+to\s+\"", m_map.group(1)))
        if mapped_ids != sorted(values):
            errors.append(f"YuzuApplication SUPPORTED_LANGUAGE_CODES IDs {mapped_ids} != arrays.xml {sorted(values)}")

    return exposed_filters, errors


UPSTREAM_EDEN_CREDIT_KEYS: frozenset[str] = frozenset(
    {
        "about_app_description",
        "about_fork_description",
        "about_fork_title",
        "contributors_description",
        "contributors_link",
        "special_thanks_description",
        "stoat_link",
        "x_link",
    }
)

LEGACY_EDEN_BRAND_RE = re.compile(r"(?<![A-Za-z])Eden(?![a-z])|eden-emu|STORM_EDEN", re.UNICODE)


def verify_no_legacy_eden_branding(res_dir: pathlib.Path) -> list[str]:
    """J-06: Ensures zero user-facing 'Eden' brand leaks outside explicit upstream credit/link keys."""
    leaks: list[str] = []
    for d in sorted(res_dir.glob("values*")):
        if not d.is_dir():
            continue
        for xml_path in sorted(d.glob("strings*.xml")):
            root = ET.parse(str(xml_path)).getroot()
            for elem in root.findall("string"):
                key = elem.attrib.get("name", "")
                if key in UPSTREAM_EDEN_CREDIT_KEYS:
                    continue
                raw = "".join([elem.text or ""] + [ET.tostring(c, encoding="unicode") for c in elem])
                if LEGACY_EDEN_BRAND_RE.search(raw):
                    leaks.append(f"{d.name}/{xml_path.name}:{key}")
    return leaks


def verify_own_help_links(repo_root: pathlib.Path) -> list[str]:
    """J-07: Ensures zero yuzu-mirror.github.io links remain and every QUICKSTART.md anchor exists."""
    res_dir = repo_root / "src" / "android" / "app" / "src" / "main" / "res"
    doc_path = repo_root / "docs" / "QUICKSTART.md"
    errors: list[str] = []
    if not doc_path.is_file():
        return ["docs/QUICKSTART.md missing"]
    doc_anchors = set(re.findall(r'<a id="([^"]+)"></a>', doc_path.read_text(encoding="utf-8")))

    for d in sorted(res_dir.glob("values*")):
        if not d.is_dir():
            continue
        for xml_path in sorted(d.glob("strings*.xml")):
            txt = xml_path.read_text(encoding="utf-8")
            if "yuzu-mirror.github.io" in txt:
                errors.append(f"{d.name}/{xml_path.name}: contains external yuzu-mirror.github.io link")
            for frag in re.findall(r"docs/QUICKSTART\.md#([a-zA-Z0-9_-]+)", txt):
                if frag not in doc_anchors:
                    errors.append(f"{d.name}/{xml_path.name}: broken QUICKSTART.md anchor #{frag}")
    return errors


HARDCODED_LAYOUT_TEXT_RE = re.compile(r'\bandroid:text="([^"@?][^"]*)"')
HARDCODED_KT_SET_RE = re.compile(
    r'\b(setText|setTitle|setMessage|setPositiveButton|setNegativeButton|setNeutralButton)\s*\(\s*\n?\s*"([^"]+)"',
    re.MULTILINE,
)
HARDCODED_KT_TOAST_RE = re.compile(r'Toast\.makeText\s*\(\s*[^,]+,\s*"([^"]+)"', re.DOTALL)


def verify_no_hardcoded_ui_text(repo_root: pathlib.Path) -> list[str]:
    """J-11: Ensures zero hardcoded UI literals in layout XMLs and Kotlin setText/setTitle/setMessage/Toast calls."""
    android_main = repo_root / "src" / "android" / "app" / "src" / "main"
    errors: list[str] = []

    for layout_xml in sorted((android_main / "res").glob("layout*/*.xml")):
        for lineno, line in enumerate(layout_xml.read_text(encoding="utf-8", errors="ignore").splitlines(), 1):
            m = HARDCODED_LAYOUT_TEXT_RE.search(line)
            if m:
                errors.append(f"{layout_xml.parent.name}/{layout_xml.name}:{lineno}: hardcoded android:text={m.group(1)!r}")

    for kt in sorted((android_main / "java").rglob("*.kt")):
        txt = kt.read_text(encoding="utf-8", errors="ignore")
        for m in HARDCODED_KT_SET_RE.finditer(txt):
            ln = txt[: m.start()].count("\n") + 1
            errors.append(f"{kt.name}:{ln}: hardcoded {m.group(1)}({m.group(2)!r})")
        for m in HARDCODED_KT_TOAST_RE.finditer(txt):
            ln = txt[: m.start()].count("\n") + 1
            errors.append(f"{kt.name}:{ln}: hardcoded Toast.makeText({m.group(1)!r})")

    gradle_txt = (repo_root / "src" / "android" / "app" / "build.gradle.kts").read_text(encoding="utf-8")
    for lint_rule in ("HardcodedText", "SetTextI18n"):
        if f'error.add("{lint_rule}")' not in gradle_txt:
            errors.append(f"build.gradle.kts missing lint error.add(\"{lint_rule}\")")

    return errors


AMP_CONJUNCTION_RE = re.compile(r"\s&\s")


def verify_no_ampersand_conjunctions(res_dir: pathlib.Path) -> list[str]:
    """J-12: Forbids '&' used as a conjunction instead of 'and'/'и'/localized word across mandatory locales."""
    errors: list[str] = []
    for loc in ("values",) + MANDATORY_LOCALES:
        loc_dir = res_dir / loc
        if not loc_dir.is_dir():
            continue
        for xml_path in sorted(loc_dir.glob("strings*.xml")):
            root = ET.parse(str(xml_path)).getroot()
            for elem in root.findall("string"):
                raw = "".join([elem.text or ""] + [ET.tostring(c, encoding="unicode") for c in elem])
                cleaned = re.sub(r"https?://\S+", "", raw)
                if AMP_CONJUNCTION_RE.search(cleaned):
                    errors.append(f"{loc}/{xml_path.name}:{elem.attrib.get('name')}")
    return errors


XML_STRING_ELEM_RE = re.compile(
    r"(?P<comment><!--[\s\S]*?-->)"
    r'|[ \t]*<string\b[^>]*\bname="(?P<name>[^"]+)"[^>]*>(?:[\s\S]*?)</string>[ \t]*\r?\n?'
    r'|[ \t]*<string\b[^>]*\bname="(?P<self_name>[^"]+)"[^>]*/>[ \t]*\r?\n?'
)
XML_PLURALS_ELEM_RE = re.compile(
    r"(?P<comment><!--[\s\S]*?-->)"
    r'|[ \t]*<plurals\b[^>]*\bname="(?P<name>[^"]+)"[^>]*>(?:[\s\S]*?)</plurals>[ \t]*\r?\n?'
)


def load_base_key_inventory(base_dir: pathlib.Path) -> tuple[set[str], set[str], set[str]]:
    """Returns (translatable_strings, nontranslatable_strings, plurals) defined in res/values/strings*.xml."""
    translatable: set[str] = set()
    nontranslatable: set[str] = set()
    plurals: set[str] = set()
    for xml_path in sorted(base_dir.glob("strings*.xml")):
        root = ET.parse(str(xml_path)).getroot()
        for elem in root.findall("string"):
            name = elem.attrib.get("name")
            if not name:
                continue
            if elem.attrib.get("translatable", "true").lower() == "false":
                nontranslatable.add(name)
            else:
                translatable.add(name)
        for elem in root.findall("plurals"):
            name = elem.attrib.get("name")
            if name:
                plurals.add(name)
    return translatable, nontranslatable, plurals


def verify_no_extra_translations(res_dir: pathlib.Path) -> tuple[int, dict[str, list[str]]]:
    """J-15: Ensures zero obsolete keys, translatable='false' overrides, extra plurals, or duplicates in values-*."""
    base_dir = res_dir / "values"
    base_trans, base_nontrans, base_plurals = load_base_key_inventory(base_dir)
    failures: dict[str, list[str]] = {}
    checked_dirs = 0

    for d in sorted(res_dir.glob("values-*")):
        if not d.is_dir():
            continue
        xml_files = sorted(d.glob("strings*.xml"))
        if not xml_files:
            continue
        checked_dirs += 1
        seen_strings: set[str] = set()
        seen_plurals: set[str] = set()
        loc_issues: list[str] = []

        for xml_path in xml_files:
            root = ET.parse(str(xml_path)).getroot()
            for elem in root.findall("string"):
                name = elem.attrib.get("name", "")
                if not name:
                    continue
                if name in seen_strings:
                    loc_issues.append(f"duplicate:{xml_path.name}:{name}")
                seen_strings.add(name)
                if name in base_nontrans:
                    loc_issues.append(f"nontranslatable_override:{xml_path.name}:{name}")
                elif name not in base_trans:
                    loc_issues.append(f"obsolete:{xml_path.name}:{name}")
                elif elem.attrib.get("translatable", "true").lower() == "false":
                    loc_issues.append(f"nontranslatable_attr_in_locale:{xml_path.name}:{name}")
            for elem in root.findall("plurals"):
                name = elem.attrib.get("name", "")
                if not name:
                    continue
                if name in seen_plurals:
                    loc_issues.append(f"duplicate_plural:{xml_path.name}:{name}")
                seen_plurals.add(name)
                if name not in base_plurals:
                    loc_issues.append(f"obsolete_plural:{xml_path.name}:{name}")

        if loc_issues:
            failures[d.name] = sorted(loc_issues)

    return checked_dirs, failures


def clean_extra_translations(res_dir: pathlib.Path, dry_run: bool = False) -> dict[str, int]:
    """J-15: Surgically removes obsolete keys, translatable='false' overrides, extra plurals, and duplicate keys."""
    base_dir = res_dir / "values"
    base_trans, base_nontrans, base_plurals = load_base_key_inventory(base_dir)
    removed_counts: dict[str, int] = {}

    for d in sorted(res_dir.glob("values-*")):
        if not d.is_dir():
            continue
        xml_files = sorted(d.glob("strings*.xml"))
        if not xml_files:
            continue
        seen_strings: set[str] = set()
        seen_plurals: set[str] = set()
        locale_removed = 0

        for xml_path in xml_files:
            raw_bytes = xml_path.read_bytes()
            if raw_bytes.startswith(b"\xef\xbb\xbf"):
                raw_bytes = raw_bytes[3:]
            text = raw_bytes.decode("utf-8")
            eol = "\r\n" if "\r\n" in text else "\n"
            file_removed = 0

            def _filter_string(match: re.Match[str]) -> str:
                nonlocal file_removed
                if match.group("comment") is not None:
                    return match.group(0)
                name = match.group("name") or match.group("self_name") or ""
                should_drop = (
                    not name
                    or name in base_nontrans
                    or name not in base_trans
                    or name in seen_strings
                )
                if should_drop:
                    file_removed += 1
                    return ""
                seen_strings.add(name)
                return match.group(0)

            def _filter_plural(match: re.Match[str]) -> str:
                nonlocal file_removed
                if match.group("comment") is not None:
                    return match.group(0)
                name = match.group("name") or ""
                should_drop = not name or name not in base_plurals or name in seen_plurals
                if should_drop:
                    file_removed += 1
                    return ""
                seen_plurals.add(name)
                return match.group(0)

            updated = XML_STRING_ELEM_RE.sub(_filter_string, text)
            updated = XML_PLURALS_ELEM_RE.sub(_filter_plural, updated)

            if file_removed > 0:
                # Collapse excessive blank-line runs left behind by contiguous removals.
                updated = re.sub(r"(?:\r?\n[ \t]*){3,}", eol + eol, updated)
                # Validate XML well-formedness before touching disk.
                ET.fromstring(updated.encode("utf-8"))
                if not dry_run:
                    xml_path.write_bytes(updated.encode("utf-8"))
                locale_removed += file_removed

        if locale_removed > 0:
            removed_counts[d.name] = locale_removed

    return removed_counts


def verify_extra_translation_lint_config(repo_root: pathlib.Path) -> list[str]:
    """J-15: Ensures Android Gradle lint enforces ExtraTranslation as an error and preBuild checks [J-15]."""
    gradle_txt = (repo_root / "src" / "android" / "app" / "build.gradle.kts").read_text(encoding="utf-8")
    errors: list[str] = []
    if 'disable.add("ExtraTranslation")' in gradle_txt:
        errors.append('build.gradle.kts still disables ExtraTranslation lint check')
    if 'error.add("ExtraTranslation")' not in gradle_txt:
        errors.append('build.gradle.kts missing lint error.add("ExtraTranslation")')
    if "[J-15]" not in gradle_txt:
        errors.append("build.gradle.kts verifyAndroidLocalizationCompleteness missing [J-15] extra-key check")
    return errors


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="STORM SWITCH Android localization CI gate & obsolete-key cleaner")
    parser.add_argument(
        "--clean-extra",
        action="store_true",
        help="Remove obsolete keys, translatable='false' overrides, extra plurals, and duplicates across values-*.",
    )
    parser.add_argument(
        "--dry-run",
        action="store_true",
        help="With --clean-extra, report what would be removed without writing files.",
    )
    args = parser.parse_args(argv)

    repo_root = pathlib.Path(__file__).resolve().parent.parent
    res_dir = repo_root / "src" / "android" / "app" / "src" / "main" / "res"

    if args.clean_extra:
        removed = clean_extra_translations(res_dir, dry_run=args.dry_run)
        total = sum(removed.values())
        mode = "DRY-RUN" if args.dry_run else "CLEANED"
        print(f"{mode} [J-15]: {total} extra/obsolete/non-translatable entries across {len(removed)} locale dirs:")
        for loc, cnt in sorted(removed.items()):
            print(f"  {loc}: {cnt}")
        if args.dry_run:
            return 0

    base_count, missing_failures = verify_android_localization(res_dir)
    _, untranslated_failures = verify_no_untranslated_english(res_dir)
    fmt_dirs, fmt_errors = verify_format_placeholders(res_dir)
    exposed_filters, exposed_errors = verify_exposed_locales_above_threshold(repo_root)
    eden_leaks = verify_no_legacy_eden_branding(res_dir)
    help_errors = verify_own_help_links(repo_root)
    hardcoded_errors = verify_no_hardcoded_ui_text(repo_root)
    amp_errors = verify_no_ampersand_conjunctions(res_dir)
    extra_dirs, extra_failures = verify_no_extra_translations(res_dir)
    extra_lint_errors = verify_extra_translation_lint_config(repo_root)

    ok = True
    if missing_failures:
        ok = False
        print(f"FAIL [J-01]: Missing Android localization keys (base={base_count}):")
        for locale, missing in sorted(missing_failures.items()):
            sample = ", ".join(missing[:8])
            suffix = f" (+{len(missing) - 8} more)" if len(missing) > 8 else ""
            print(f"  {locale}: {len(missing)} missing key(s): {sample}{suffix}")

    if untranslated_failures:
        ok = False
        print(f"FAIL [J-02]: Untranslated English-identical keys outside brand allowlist:")
        for locale, keys in sorted(untranslated_failures.items()):
            sample = ", ".join(keys[:8])
            suffix = f" (+{len(keys) - 8} more)" if len(keys) > 8 else ""
            print(f"  {locale}: {len(keys)} untranslated key(s): {sample}{suffix}")

    if fmt_errors:
        ok = False
        print(f"FAIL [J-03]: Format placeholder errors across {fmt_dirs} locale dirs ({len(fmt_errors)} total):")
        for err in fmt_errors[:20]:
            print(f"  {err}")

    if exposed_errors:
        ok = False
        print(f"FAIL [J-05]: Exposed Android locale threshold errors ({len(exposed_errors)} total):")
        for err in exposed_errors:
            print(f"  {err}")

    if eden_leaks:
        ok = False
        print(f"FAIL [J-06]: Legacy 'Eden' brand leaks in user-facing strings ({len(eden_leaks)} total):")
        for leak in eden_leaks[:20]:
            print(f"  {leak}")

    if help_errors:
        ok = False
        print(f"FAIL [J-07]: External/broken help link errors ({len(help_errors)} total):")
        for err in help_errors[:20]:
            print(f"  {err}")

    if hardcoded_errors:
        ok = False
        print(f"FAIL [J-11]: Hardcoded Android UI text errors ({len(hardcoded_errors)} total):")
        for err in hardcoded_errors[:20]:
            print(f"  {err}")

    if amp_errors:
        ok = False
        print(f"FAIL [J-12]: Ampersand conjunction violations ({len(amp_errors)} total):")
        for err in amp_errors[:20]:
            print(f"  {err}")

    if extra_failures:
        ok = False
        total_extra = sum(len(v) for v in extra_failures.values())
        print(
            f"FAIL [J-15]: Extra/obsolete/non-translatable keys across {len(extra_failures)}/{extra_dirs} "
            f"locale dirs ({total_extra} total; run with --clean-extra to prune):"
        )
        for locale, items in sorted(extra_failures.items()):
            sample = ", ".join(items[:6])
            suffix = f" (+{len(items) - 6} more)" if len(items) > 6 else ""
            print(f"  {locale}: {len(items)} extra key(s): {sample}{suffix}")

    if extra_lint_errors:
        ok = False
        print(f"FAIL [J-15]: Gradle lint/preBuild ExtraTranslation config errors ({len(extra_lint_errors)} total):")
        for err in extra_lint_errors:
            print(f"  {err}")

    if not ok:
        return 1

    print(
        f"PASS: Android localization gate OK (J-01..J-03, J-05..J-07, J-11, J-12, J-15: "
        f"{len(MANDATORY_LOCALES)}/{len(MANDATORY_LOCALES)} mandatory locales, {len(exposed_filters)} exposed localeFilters, "
        f"{fmt_dirs} format-checked dirs, {extra_dirs} extra-checked dirs, {base_count}/{base_count} keys, "
        f"0 extra/obsolete keys, 0 hardcoded UI literals, 0 '&' conjunctions)."
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
