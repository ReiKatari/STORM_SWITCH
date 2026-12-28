#!/usr/bin/env python3
"""
STORM SWITCH Technical Debt Tracker Generator & CI Sync Gate (L-06).

Scans all C/C++/Kotlin/Java sources under src/ for TODO/FIXME/HACK markers,
assigns deterministic issue IDs (TD-<SUBSYSTEM>-<HASH8>) and P1/P2/P3
priorities, and generates/validates:
  - docs/TECH_DEBT_TRACKER.json  (machine-readable backlog)
  - docs/TECH_DEBT_TRACKER.md    (prioritized human-readable task tracker)

Usage:
  python tools/extract_tech_debt.py             # Generate/update tracker files
  python tools/extract_tech_debt.py --check     # Fail-closed CI drift check
  python tools/extract_tech_debt.py --summary   # Print priority/subsystem stats
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import sys
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC_DIR = ROOT / "src"
INSTALLER_DIR = ROOT.parent / "installer"
OUT_JSON = ROOT / "docs" / "TECH_DEBT_TRACKER.json"
OUT_MD = ROOT / "docs" / "TECH_DEBT_TRACKER.md"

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
    "bin",
    "obj",
}
SOURCE_EXTS = {".cpp", ".cc", ".cxx", ".c", ".h", ".hpp", ".kt", ".kts", ".java", ".cs"}
MARKER_RE = re.compile(
    r"(?://|/\*|\*)\s*\b(TODO|FIXME|HACK)\b(?:\(([^)]*)\))?\s*:?\s*(.*)"
)
FORBIDDEN_DASHES = ("\u2012", "\u2013", "\u2014", "\u2015")

P1_KEYWORDS = (
    "crash",
    "race",
    "deadlock",
    "leak",
    "oom",
    "overflow",
    "corrupt",
    "security",
    "unsafe",
    "ub",
    "undefined behavior",
    "use-after",
    "dangling",
    "sync",
    "hang",
    "freeze",
    "assert",
    "bug",
    "broken",
    "wrong",
    "regression",
)

P2_SUBSYSTEMS = {"core", "video_core", "shader_recompiler", "audio_core", "hid_core"}

SUBSYSTEM_CODES = {
    "core": "CORE",
    "video_core": "VID",
    "shader_recompiler": "SHDR",
    "audio_core": "AUD",
    "hid_core": "HID",
    "input_common": "INP",
    "common": "CMN",
    "storm_switch": "UI",
    "qt_common": "QT",
    "android": "AND",
    "frontend_common": "FE",
    "network": "NET",
    "web_service": "WEB",
    "installer": "INST",
}


def sanitize_text(text: str) -> str:
    cleaned = text.strip()
    if cleaned.endswith("*/"):
        cleaned = cleaned[:-2].strip()
    for ch in FORBIDDEN_DASHES:
        cleaned = cleaned.replace(ch, "-")
    cleaned = re.sub(r"\s+", " ", cleaned)
    return cleaned


def classify_priority(tag: str, subsystem: str, text: str) -> str:
    lower = text.lower()
    if tag in ("FIXME", "HACK"):
        return "P1"
    if any(kw in lower for kw in P1_KEYWORDS):
        return "P1"
    if subsystem in P2_SUBSYSTEMS:
        return "P2"
    return "P3"


def stable_issue_id(subsystem: str, rel_path: str, tag: str, text: str, occurrence: int) -> str:
    code = SUBSYSTEM_CODES.get(subsystem, subsystem[:4].upper())
    payload = f"{rel_path}|{tag}|{text}|{occurrence}".encode("utf-8")
    digest = hashlib.sha256(payload).hexdigest()[:8].upper()
    return f"TD-{code}-{digest}"


def scan_tech_debt() -> list[dict]:
    items: list[dict] = []
    occ_counter: Counter[tuple[str, str, str]] = Counter()

    all_files: list[tuple[Path, str, str]] = []
    for dp, dns, fns in os.walk(SRC_DIR):
        dns[:] = sorted(d for d in dns if d not in SKIP_DIRS)
        for fn in sorted(fns):
            p = Path(dp) / fn
            if p.suffix.lower() in SOURCE_EXTS:
                rel = str(p.relative_to(ROOT)).replace("\\", "/")
                parts = rel.split("/")
                subsystem = parts[1] if len(parts) > 1 else "root"
                all_files.append((p, rel, subsystem))

    if INSTALLER_DIR.is_dir():
        for dp, dns, fns in os.walk(INSTALLER_DIR):
            dns[:] = sorted(d for d in dns if d not in SKIP_DIRS)
            for fn in sorted(fns):
                p = Path(dp) / fn
                if p.suffix.lower() in SOURCE_EXTS:
                    rel = str(p.relative_to(ROOT.parent)).replace("\\", "/")
                    all_files.append((p, rel, "installer"))

    for p, rel, subsystem in all_files:
        lines = p.read_text(encoding="utf-8", errors="replace").splitlines()
        for line_no, raw_line in enumerate(lines, 1):
            m = MARKER_RE.search(raw_line)
            if not m:
                continue
            tag = m.group(1)
            owner = sanitize_text(m.group(2) or "")
            summary = sanitize_text(m.group(3) or "")
            if not summary:
                summary = "(no description)"
            key = (rel, tag, summary)
            occ = occ_counter[key]
            occ_counter[key] += 1
            priority = classify_priority(tag, subsystem, summary)
            issue_id = stable_issue_id(subsystem, rel, tag, summary, occ)
            items.append(
                {
                    "id": issue_id,
                    "priority": priority,
                    "tag": tag,
                    "subsystem": subsystem,
                    "file": rel,
                    "line": line_no,
                    "owner": owner,
                    "summary": summary,
                    "status": "open",
                }
            )

    # Sort deterministically: P1 -> P2 -> P3, then subsystem, file, line
    prio_rank = {"P1": 0, "P2": 1, "P3": 2}
    items.sort(key=lambda x: (prio_rank[x["priority"]], x["subsystem"], x["file"], x["line"]))
    return items


def build_json_payload(items: list[dict]) -> dict:
    by_priority = dict(sorted(Counter(x["priority"] for x in items).items()))
    by_tag = dict(sorted(Counter(x["tag"] for x in items).items()))
    by_subsystem = dict(
        sorted(Counter(x["subsystem"] for x in items).items(), key=lambda kv: (-kv[1], kv[0]))
    )
    return {
        "schema_version": 1,
        "description": (
            "STORM SWITCH prioritized technical debt tracker extracted from TODO/FIXME/HACK "
            "markers across src/ (L-06)."
        ),
        "total_items": len(items),
        "by_priority": by_priority,
        "by_tag": by_tag,
        "by_subsystem": by_subsystem,
        "items": items,
    }


def md_escape(text: str) -> str:
    return text.replace("|", "\\|").replace("`", "'")


def render_markdown(payload: dict) -> str:
    lines: list[str] = [
        "# STORM SWITCH Technical Debt Tracker (L-06)",
        "",
        "> Auto-generated by `python tools/extract_tech_debt.py`. Do not edit manually.",
        "> Validate sync in CI with `python tools/extract_tech_debt.py --check`.",
        "",
        "## Summary",
        "",
        f"- **Total tracked items**: {payload['total_items']}",
        f"- **By priority**: P1 (High) = {payload['by_priority'].get('P1', 0)}, "
        f"P2 (Medium) = {payload['by_priority'].get('P2', 0)}, "
        f"P3 (Low) = {payload['by_priority'].get('P3', 0)}",
        f"- **By marker**: TODO = {payload['by_tag'].get('TODO', 0)}, "
        f"FIXME = {payload['by_tag'].get('FIXME', 0)}, "
        f"HACK = {payload['by_tag'].get('HACK', 0)}",
        "",
        "| Subsystem | Total | P1 (High) | P2 (Medium) | P3 (Low) |",
        "|---|---:|---:|---:|---:|",
    ]

    items = payload["items"]
    for sub, cnt in payload["by_subsystem"].items():
        p1 = sum(1 for x in items if x["subsystem"] == sub and x["priority"] == "P1")
        p2 = sum(1 for x in items if x["subsystem"] == sub and x["priority"] == "P2")
        p3 = sum(1 for x in items if x["subsystem"] == sub and x["priority"] == "P3")
        lines.append(f"| `{sub}` | {cnt} | {p1} | {p2} | {p3} |")

    priority_titles = {
        "P1": "Priority P1 - High (FIXME, HACK, crash/race/memory/sync risks)",
        "P2": "Priority P2 - Medium (Core, Video Core, Shader Recompiler, Audio, HID)",
        "P3": "Priority P3 - Low (Frontend, UI, Common, Cleanups)",
    }

    for prio in ("P1", "P2", "P3"):
        subset = [x for x in items if x["priority"] == prio]
        lines.extend(
            [
                "",
                f"## {priority_titles[prio]} ({len(subset)})",
                "",
                "| ID | Tag | Subsystem | Location | Summary |",
                "|---|---|---|---|---|",
            ]
        )
        for item in subset:
            loc = f"`{item['file']}:{item['line']}`"
            owner_prefix = f"({md_escape(item['owner'])}) " if item["owner"] else ""
            summary = md_escape(item["summary"])
            if len(summary) > 140:
                summary = summary[:137] + "..."
            lines.append(
                f"| `{item['id']}` | `{item['tag']}` | `{item['subsystem']}` | {loc} | {owner_prefix}{summary} |"
            )

    lines.append("")
    return "\n".join(lines)


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Extract and validate STORM SWITCH TODO/FIXME/HACK technical debt tracker (L-06)."
    )
    parser.add_argument(
        "--check",
        action="store_true",
        help="Verify docs/TECH_DEBT_TRACKER.{json,md} match current src/ markers without writing.",
    )
    parser.add_argument(
        "--summary",
        action="store_true",
        help="Print current priority and subsystem counts.",
    )
    args = parser.parse_args()

    items = scan_tech_debt()
    payload = build_json_payload(items)
    json_bytes = (json.dumps(payload, indent=2, ensure_ascii=False) + "\n").encode("utf-8")
    md_bytes = render_markdown(payload).encode("utf-8")

    # Sanity check: zero forbidden dashes in generated output
    for label, blob in (("json", json_bytes), ("md", md_bytes)):
        txt = blob.decode("utf-8")
        for ch in FORBIDDEN_DASHES:
            if ch in txt:
                print(f"[ERROR] Forbidden dash U+{ord(ch):04X} in generated {label}", file=sys.stderr)
                return 1

    if args.summary:
        print(json.dumps(
            {
                "total_items": payload["total_items"],
                "by_priority": payload["by_priority"],
                "by_tag": payload["by_tag"],
                "by_subsystem": payload["by_subsystem"],
            },
            indent=2,
        ))
        return 0

    if args.check:
        errors: list[str] = []
        if not OUT_JSON.is_file() or OUT_JSON.read_bytes() != json_bytes:
            errors.append(
                f"{OUT_JSON.relative_to(ROOT)} is out of sync; run: python tools/extract_tech_debt.py"
            )
        if not OUT_MD.is_file() or OUT_MD.read_bytes() != md_bytes:
            errors.append(
                f"{OUT_MD.relative_to(ROOT)} is out of sync; run: python tools/extract_tech_debt.py"
            )
        if errors:
            for e in errors:
                print(f"[ERROR] {e}", file=sys.stderr)
            return 1
        print(
            f"[OK] L-06 Tech Debt Tracker in sync: {payload['total_items']} items "
            f"(P1={payload['by_priority'].get('P1', 0)}, "
            f"P2={payload['by_priority'].get('P2', 0)}, "
            f"P3={payload['by_priority'].get('P3', 0)})."
        )
        return 0

    OUT_JSON.parent.mkdir(parents=True, exist_ok=True)
    OUT_JSON.write_bytes(json_bytes)
    OUT_MD.write_bytes(md_bytes)
    print(
        f"[OK] Generated {OUT_JSON.relative_to(ROOT)} and {OUT_MD.relative_to(ROOT)} "
        f"({payload['total_items']} items: P1={payload['by_priority'].get('P1', 0)}, "
        f"P2={payload['by_priority'].get('P2', 0)}, P3={payload['by_priority'].get('P3', 0)})."
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
