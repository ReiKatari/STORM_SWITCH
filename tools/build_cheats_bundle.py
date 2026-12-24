#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build compact offline multi-database Switch cheats bundle (STCH v1).

Merges:
  1. HamletDuFromage/switch-cheats-db (master zip)
  2. ChanseyIsTheBest/NX-60FPS-RES-GFX-Cheats (main zip)
  3. ibnux/switch-cheat (master zip)
  4. tomvita/NXCheats (main zip, optional)

Format:
  Header (16 bytes, little-endian):
    magic:    4 bytes = b"STCH"
    version:  u32 = 1
    count:    u32 = number of unique Title IDs (sorted ascending)
    reserved: u32 = 0
  Index table (count * 20 bytes, little-endian):
    title_id:  u64
    offset:    u32 (byte offset from start of file to zlib payload)
    comp_size: u32 (zlib compressed bytes)
    raw_size:  u32 (uncompressed UTF-8 bytes)
  Payload (per-title zlib-compressed UTF-8):
    ===BID:<16-hex-UPPER>
    [Cheat Name]
    <cheat instructions>
    ...
"""
from __future__ import annotations

import io
import json
import re
import shutil
import struct
import subprocess
import sys
import time
import urllib.request
import zipfile
import zlib
from collections import defaultdict
from pathlib import Path

REPO = Path(r"F:\STORM SWITCH\Build")
CACHE_DIR = Path(
    r"C:\Users\ReiKa\.gemini\antigravity\brain\89d9edc1-b05d-4622-bc06-2c07834c539d\scratch\cheat_dbs"
)
OUT_DESKTOP = REPO / "dist" / "cheats" / "cheats_bundle.szb"
OUT_ANDROID = REPO / "src" / "android" / "app" / "src" / "main" / "assets" / "cheats_bundle.szb"

SOURCES = [
    ("hamlet", "https://codeload.github.com/HamletDuFromage/switch-cheats-db/zip/refs/heads/master", True),
    ("chansey", "https://codeload.github.com/ChanseyIsTheBest/NX-60FPS-RES-GFX-Cheats/zip/refs/heads/main", True),
    ("ibnux", "https://codeload.github.com/ibnux/switch-cheat/zip/refs/heads/master", False),
    ("tomvita_db", "https://codeload.github.com/tomvita/NXCheatCode/zip/refs/heads/main", False),
    ("bad1dea", "https://codeload.github.com/bad1dea/NXCheats/zip/refs/heads/main", False),
    ("mcmi460", "https://codeload.github.com/MCMi460/NX-Cheats/zip/refs/heads/main", False),
    ("edizon", "https://codeload.github.com/WerWolv/EdiZon_CheatsConfigsAndScripts/zip/refs/heads/master", False),
    ("tomvita_my", "https://codeload.github.com/tomvita/MyNXCheats/zip/refs/heads/main", False),
]

HEX16_RE = re.compile(r"^[0-9A-Fa-f]{16}$")
PATH_TID_BID_RE = re.compile(r"([0-9A-Fa-f]{16})/cheats/([0-9A-Fa-f]{16})\.txt$", re.IGNORECASE)
PATH_HAMLET_JSON_RE = re.compile(r"/cheats/([0-9A-Fa-f]{16})\.json$", re.IGNORECASE)
PATH_TOMVITA_RE = re.compile(r"([0-9A-Fa-f]{16}).*?([0-9A-Fa-f]{16})\.txt$", re.IGNORECASE)


def is_bogus(text: str) -> bool:
    return (
        "52800001" in text
        and "5280270F" in text
        and ("Infinite Health" in text or "Бесконечное здоровье" in text)
    )


def download_zip(name: str, url: str, required: bool) -> Path | None:
    CACHE_DIR.mkdir(parents=True, exist_ok=True)
    dst = CACHE_DIR / f"{name}.zip"
    if dst.is_file() and dst.stat().st_size > 10240:
        try:
            with zipfile.ZipFile(dst, "r") as zf:
                if len(zf.namelist()) > 10:
                    print(f"[CACHE] {name}: {dst.stat().st_size} bytes")
                    return dst
        except zipfile.BadZipFile:
            dst.unlink(missing_ok=True)

    # Use curl.exe first (handles TLS / HTTP/2 / redirects cleanly on Windows) with retries
    tmp = dst.with_suffix(".zip.tmp")
    for attempt in range(1, 4):
        print(f"[DL] {name} attempt {attempt}: {url}")
        tmp.unlink(missing_ok=True)
        res = subprocess.run(
            [
                "curl.exe", "-L", "--fail", "--silent", "--show-error",
                "--http1.1", "--connect-timeout", "20", "--max-time", "180",
                "--retry", "2", "--retry-delay", "2",
                "-A", "STORM-SWITCH-Cheats-Builder",
                "-o", str(tmp), url,
            ],
            text=True,
            capture_output=True,
        )
        if res.returncode == 0 and tmp.is_file() and tmp.stat().st_size > 1024:
            valid = False
            try:
                with zipfile.ZipFile(tmp, "r") as zf:
                    valid = len(zf.namelist()) > 0
                if valid:
                    for mv_try in range(5):
                        try:
                            tmp.replace(dst)
                            break
                        except PermissionError:
                            time.sleep(0.5 * (mv_try + 1))
                    else:
                        shutil.copy2(tmp, dst)
                        tmp.unlink(missing_ok=True)
                    with zipfile.ZipFile(dst, "r") as zf2:
                        print(f"[OK] {name}: {dst.stat().st_size} bytes ({len(zf2.namelist())} entries)")
                    return dst
            except zipfile.BadZipFile:
                print(f"[WARN] {name}: corrupt zip on attempt {attempt}")
        else:
            print(f"[WARN] {name} curl rc={res.returncode}: {res.stderr.strip()[:200]}")
        time.sleep(3 * attempt)

    tmp.unlink(missing_ok=True)
    if required:
        raise RuntimeError(f"Failed to download required cheat database: {name}")
    print(f"[SKIP] optional database {name} unavailable")
    return None


def parse_cheat_text(raw: str) -> list[tuple[str, str]]:
    """Parse Atmosphere cheat text into list of (name, body)."""
    entries: list[tuple[str, str]] = []
    cur_name = ""
    cur_lines: list[str] = []

    def flush() -> None:
        nonlocal cur_name, cur_lines
        if cur_name and cur_lines:
            body = "\n".join(cur_lines).strip()
            if body and not is_bogus(f"[{cur_name}]\n{body}"):
                entries.append((cur_name, body))
        cur_name = ""
        cur_lines = []

    for line in raw.replace("\r\n", "\n").replace("\r", "\n").split("\n"):
        s = line.strip()
        if not s or s.startswith("#") or s.startswith("//") or s.startswith(";"):
            continue
        if s.startswith("[") and "]" in s:
            flush()
            close_i = s.index("]")
            cand = s[1:close_i].strip()
            # Skip metadata section labels like {Master Code} or empty []
            if cand:
                cur_name = cand
        elif cur_name:
            # Keep valid hex opcode lines (or lines starting with hex)
            cur_lines.append(s)
    flush()
    return entries


def main() -> None:
    # data[title_id_int][bid_upper][norm_name_lower] = (display_name, code_body)
    data: dict[int, dict[str, dict[str, tuple[str, str]]]] = defaultdict(
        lambda: defaultdict(dict)
    )
    source_stats: dict[str, int] = defaultdict(int)

    def add_cheat(src: str, tid_hex: str, bid_hex: str, name: str, body: str) -> None:
        if not HEX16_RE.match(tid_hex) or not HEX16_RE.match(bid_hex):
            return
        name = name.strip()
        body = body.strip()
        if not name or not body or is_bogus(f"[{name}]\n{body}"):
            return
        tid = int(tid_hex, 16)
        bid = bid_hex.upper()
        norm_name = re.sub(r"\s+", " ", name).lower()
        bucket = data[tid][bid]
        if norm_name not in bucket:
            bucket[norm_name] = (name, body)
            source_stats[src] += 1

    for name, url, required in SOURCES:
        zp = download_zip(name, url, required)
        if not zp:
            continue
        with zipfile.ZipFile(zp, "r") as zf:
            for info in zf.infolist():
                if info.is_dir() or info.file_size == 0 or info.file_size > 2_000_000:
                    continue
                fname = info.filename
                if name == "hamlet":
                    m = PATH_HAMLET_JSON_RE.search(fname)
                    if m:
                        tid_hex = m.group(1).upper()
                        try:
                            obj = json.loads(zf.read(info).decode("utf-8", errors="replace"))
                        except Exception:
                            continue
                        if not isinstance(obj, dict):
                            continue
                        for bid_key, cheats_map in obj.items():
                            if not isinstance(cheats_map, dict) or not HEX16_RE.match(bid_key.strip()):
                                continue
                            bid_hex = bid_key.strip().upper()
                            for _, raw_body in cheats_map.items():
                                if isinstance(raw_body, str):
                                    for cname, cbody in parse_cheat_text(raw_body):
                                        add_cheat(name, tid_hex, bid_hex, cname, cbody)
                        continue
                if fname.lower().endswith(".txt"):
                    m = PATH_TID_BID_RE.search(fname)
                    if not m and name in ("tomvita_db", "tomvita_my", "bad1dea", "mcmi460", "edizon"):
                        m = PATH_TOMVITA_RE.search(fname)
                    if m:
                        tid_hex = m.group(1).upper()
                        bid_hex = m.group(2).upper()
                        text = zf.read(info).decode("utf-8", errors="replace")
                        for cname, cbody in parse_cheat_text(text):
                            add_cheat(name, tid_hex, bid_hex, cname, cbody)

    if not data:
        raise RuntimeError("No cheats collected from any database!")

    sorted_tids = sorted(data.keys())
    header_size = 16
    index_entry_size = 20
    index_table_size = len(sorted_tids) * index_entry_size
    cur_offset = header_size + index_table_size

    index_buf = bytearray()
    payload_buf = bytearray()
    total_bids = 0
    total_cheats = 0
    total_raw = 0

    for tid in sorted_tids:
        bids = data[tid]
        parts: list[str] = []
        for bid in sorted(bids.keys()):
            cmap = bids[bid]
            if not cmap:
                continue
            total_bids += 1
            parts.append(f"===BID:{bid}")
            for cname, cbody in cmap.values():
                total_cheats += 1
                parts.append(f"[{cname}]\n{cbody}\n")
        raw_bytes = "\n".join(parts).encode("utf-8")
        if not raw_bytes:
            continue
        comp_bytes = zlib.compress(raw_bytes, level=9)
        index_buf.extend(struct.pack("<QIII", tid, cur_offset, len(comp_bytes), len(raw_bytes)))
        payload_buf.extend(comp_bytes)
        cur_offset += len(comp_bytes)
        total_raw += len(raw_bytes)

    real_count = len(index_buf) // index_entry_size
    header = struct.pack("<4sIII", b"STCH", 1, real_count, 0)
    bundle = header + bytes(index_buf) + bytes(payload_buf)

    OUT_DESKTOP.parent.mkdir(parents=True, exist_ok=True)
    OUT_ANDROID.parent.mkdir(parents=True, exist_ok=True)
    OUT_DESKTOP.write_bytes(bundle)
    OUT_ANDROID.write_bytes(bundle)

    print(f"\n=== CHEATS BUNDLE BUILT ===")
    print(f"  Titles:       {real_count}")
    print(f"  Build IDs:    {total_bids}")
    print(f"  Cheats:       {total_cheats}")
    print(f"  Raw size:     {total_raw:,} bytes ({total_raw / 1048576:.2f} MiB)")
    print(f"  Bundle size:  {len(bundle):,} bytes ({len(bundle) / 1048576:.2f} MiB)")
    print(f"  Per-source:   {dict(source_stats)}")
    print(f"  Wrote:        {OUT_DESKTOP}")
    print(f"  Wrote:        {OUT_ANDROID}")

    check_tids = {
        "Animal Well": 0x010020D01AD24000,
        "Zelda TotK": 0x0100F2C0115B6000,
        "Zelda BotW": 0x01007EF00011E000,
        "Super Mario Odyssey": 0x0100000000010000,
        "Mario Kart 8 DX": 0x0100152000022000,
        "Smash Ultimate": 0x01006A800016E000,
        "Mortal Kombat 1": 0x01006560184E6000,
        "Fire Emblem Engage": 0x0100A6301214E000,
    }
    print("\n=== SPOT CHECK ===")
    for label, tid in check_tids.items():
        if tid in data:
            bids = data[tid]
            cnt = sum(len(v) for v in bids.values())
            print(f"  FOUND {label} ({tid:016X}): {len(bids)} BIDs, {cnt} cheats")
        else:
            print(f"  MISS  {label} ({tid:016X})")


if __name__ == "__main__":
    main()
