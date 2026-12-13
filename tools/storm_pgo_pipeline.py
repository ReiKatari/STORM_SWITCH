#!/usr/bin/env python3
"""K-02: End-to-end Profile-Guided Optimization (PGO) pipeline for STORM SWITCH.

Orchestrates the 4-stage PGO release lifecycle under Low-CPU Build constraints
(BelowNormal priority, <= 25% CPU threads / max 4 workers):
  1. instrument - Build instrumented Release binary (MSVC /LTCG:PGINSTRUMENT or Android -fprofile-generate)
  2. train      - Run 5-10 scenario games sequentially with clean profile flush (.pgc / .profraw)
  3. merge      - Merge raw profile data via pgomgr.exe (/merge) or NDK llvm-profdata (merge)
  4. optimize   - Build final PGO-optimized Release binary (MSVC /LTCG:PGOPTIMIZE or Android -fprofile-use)
"""

from __future__ import annotations

import argparse
import ctypes
import datetime
import json
import os
import pathlib
import shutil
import subprocess
import sys
import time
from typing import Any

REPO_ROOT = pathlib.Path(__file__).resolve().parent.parent
DEFAULT_SCENARIO_PATH = REPO_ROOT / "pgo" / "pgo_scenarios.json"
DEFAULT_WIN_PGD = REPO_ROOT / "pgo" / "windows" / "STORM_SWITCH.pgd"
DEFAULT_ANDROID_PROFDATA = REPO_ROOT / "pgo" / "android" / "storm_switch.profdata"
ANDROID_PGO_DEVICE_DIR = "/data/data/dev.storm_switch/files/pgo"
LOW_CPU_MAX_JOBS = min(4, max(1, (os.cpu_count() or 8) // 4))


def _below_normal_flags() -> int:
    if os.name == "nt":
        return 0x00004000  # BELOW_NORMAL_PRIORITY_CLASS
    return 0


def load_scenarios(path: pathlib.Path) -> dict[str, Any]:
    data = json.loads(path.read_text(encoding="utf-8"))
    scenarios = data.get("scenarios")
    if not isinstance(scenarios, list):
        raise ValueError(f"Invalid scenario manifest {path}: 'scenarios' must be a list")
    min_games = int(data.get("min_games", 5))
    max_games = int(data.get("max_games", 10))
    if not (5 <= len(scenarios) <= 10):
        raise ValueError(f"Scenario manifest must define 5-10 games (found {len(scenarios)})")
    if min_games < 5 or max_games > 10 or min_games > max_games:
        raise ValueError(f"Invalid min_games/max_games bounds: {min_games}..{max_games}")
    seen_ids: set[str] = set()
    for item in scenarios:
        for req in ("id", "name", "title_id", "rom_file", "warmup_sec", "run_sec"):
            if req not in item:
                raise ValueError(f"Scenario entry missing required field '{req}': {item}")
        if item["id"] in seen_ids:
            raise ValueError(f"Duplicate scenario id: {item['id']}")
        seen_ids.add(item["id"])
        if int(item["warmup_sec"]) < 0 or int(item["run_sec"]) <= 0:
            raise ValueError(f"Invalid timing in scenario '{item['id']}'")
    return data


def find_vs_installation() -> pathlib.Path | None:
    vswhere = pathlib.Path(r"C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe")
    if vswhere.is_file():
        for extra in (["-prerelease"], []):
            r = subprocess.run(
                [
                    str(vswhere),
                    *extra,
                    "-latest",
                    "-requires",
                    "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                    "-property",
                    "installationPath",
                ],
                capture_output=True,
                text=True,
            )
            out = r.stdout.strip()
            if r.returncode == 0 and out and pathlib.Path(out).is_dir():
                return pathlib.Path(out)
    for fallback in (
        pathlib.Path(r"C:\Program Files\Microsoft Visual Studio\18\Insiders"),
        pathlib.Path(r"C:\Program Files\Microsoft Visual Studio\2022\Community"),
        pathlib.Path(r"C:\Program Files\Microsoft Visual Studio\2022\Professional"),
        pathlib.Path(r"C:\Program Files\Microsoft Visual Studio\2022\Enterprise"),
    ):
        if fallback.is_dir():
            return fallback
    return None


def find_msvc_pgo_tools() -> dict[str, pathlib.Path | None]:
    result: dict[str, pathlib.Path | None] = {
        "vs_root": None,
        "vcvarsall": None,
        "pgomgr": None,
        "pgort140": None,
        "cmake": None,
        "ninja": None,
    }
    vs_root = find_vs_installation()
    result["vs_root"] = vs_root
    if vs_root:
        vcvars = vs_root / "VC" / "Auxiliary" / "Build" / "vcvarsall.bat"
        if vcvars.is_file():
            result["vcvarsall"] = vcvars
        msvc_base = vs_root / "VC" / "Tools" / "MSVC"
        if msvc_base.is_dir():
            versions = sorted([d for d in msvc_base.iterdir() if d.is_dir()], reverse=True)
            for ver in versions:
                host_x64 = ver / "bin" / "Hostx64" / "x64"
                pgomgr = host_x64 / "pgomgr.exe"
                pgort = host_x64 / "pgort140.dll"
                if pgomgr.is_file():
                    result["pgomgr"] = pgomgr
                if pgort.is_file():
                    result["pgort140"] = pgort
                if result["pgomgr"] and result["pgort140"]:
                    break
        cm = vs_root / "Common7" / "IDE" / "CommonExtensions" / "Microsoft" / "CMake"
        if (cm / "CMake" / "bin" / "cmake.exe").is_file():
            result["cmake"] = cm / "CMake" / "bin" / "cmake.exe"
        if (cm / "Ninja" / "ninja.exe").is_file():
            result["ninja"] = cm / "Ninja" / "ninja.exe"
    if not result["cmake"]:
        w = shutil.which("cmake")
        result["cmake"] = pathlib.Path(w) if w else None
    if not result["ninja"]:
        w = shutil.which("ninja")
        result["ninja"] = pathlib.Path(w) if w else None
    if not result["pgomgr"]:
        w = shutil.which("pgomgr")
        result["pgomgr"] = pathlib.Path(w) if w else None
    return result


def find_android_pgo_tools() -> dict[str, pathlib.Path | None]:
    result: dict[str, pathlib.Path | None] = {
        "sdk_root": None,
        "ndk_root": None,
        "llvm_profdata": None,
        "adb": None,
    }
    local_props = REPO_ROOT / "src" / "android" / "local.properties"
    sdk_dir: pathlib.Path | None = None
    if local_props.is_file():
        for line in local_props.read_text(encoding="utf-8", errors="ignore").splitlines():
            if line.startswith("sdk.dir="):
                raw = line.split("=", 1)[1].strip().replace("\\:", ":").replace("\\\\", "\\")
                cand = pathlib.Path(raw)
                if cand.is_dir():
                    sdk_dir = cand
                    break
    if not sdk_dir:
        env_sdk = os.environ.get("ANDROID_SDK_ROOT") or os.environ.get("ANDROID_HOME")
        if env_sdk and pathlib.Path(env_sdk).is_dir():
            sdk_dir = pathlib.Path(env_sdk)
    result["sdk_root"] = sdk_dir

    if sdk_dir:
        adb = sdk_dir / "platform-tools" / ("adb.exe" if os.name == "nt" else "adb")
        if adb.is_file():
            result["adb"] = adb
        ndk_parent = sdk_dir / "ndk"
        if ndk_parent.is_dir():
            ndks = sorted([d for d in ndk_parent.iterdir() if d.is_dir()], reverse=True)
            for ndk in ndks:
                tag = "windows-x86_64" if os.name == "nt" else "linux-x86_64"
                exe = "llvm-profdata.exe" if os.name == "nt" else "llvm-profdata"
                prof = ndk / "toolchains" / "llvm" / "prebuilt" / tag / "bin" / exe
                if prof.is_file():
                    result["ndk_root"] = ndk
                    result["llvm_profdata"] = prof
                    break
    if not result["adb"]:
        w = shutil.which("adb")
        result["adb"] = pathlib.Path(w) if w else None
    return result


def capture_msvc_env(vcvarsall: pathlib.Path) -> dict[str, str]:
    cmd = f'call "{vcvarsall}" amd64 >nul && set'
    r = subprocess.run(["cmd.exe", "/c", cmd], capture_output=True, text=True)
    if r.returncode != 0:
        raise RuntimeError(f"vcvarsall failed (rc={r.returncode}): {r.stderr}")
    env: dict[str, str] = {}
    for line in r.stdout.splitlines():
        if "=" in line:
            k, v = line.split("=", 1)
            env[k] = v
    return env


def run_low_cpu(
    cmd: list[str],
    cwd: pathlib.Path | None = None,
    env: dict[str, str] | None = None,
    dry_run: bool = False,
) -> subprocess.CompletedProcess[str] | None:
    print(f"[PGO CMD] {' '.join(cmd)}")
    if dry_run:
        return None
    return subprocess.run(
        cmd,
        cwd=str(cwd) if cwd else None,
        env=env,
        creationflags=_below_normal_flags(),
        check=True,
        text=True,
    )


def _graceful_close_windows_pid(pid: int, timeout_sec: float = 15.0) -> None:
    """Sends WM_CLOSE to all top-level windows of pid so MSVC pgort140 flushes .pgc cleanly."""
    if os.name != "nt":
        return
    user32 = ctypes.windll.user32
    WM_CLOSE = 0x0010
    EnumWindowsProc = ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)
    target_hwnds: list[int] = []

    def _cb(hwnd: int, _lparam: int) -> bool:
        proc_id = ctypes.c_ulong(0)
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(proc_id))
        if proc_id.value == pid and user32.IsWindowVisible(hwnd):
            target_hwnds.append(hwnd)
        return True

    user32.EnumWindows(EnumWindowsProc(_cb), 0)
    for hwnd in target_hwnds:
        user32.PostMessageW(hwnd, WM_CLOSE, 0, 0)
    # Wait up to timeout_sec for graceful shutdown
    deadline = time.monotonic() + timeout_sec
    while time.monotonic() < deadline:
        r = subprocess.run(["tasklist", "/FI", f"PID eq {pid}"], capture_output=True, text=True)
        if str(pid) not in r.stdout:
            return
        time.sleep(0.5)


def merge_msvc_pgc_files(
    pgomgr: pathlib.Path,
    pgc_dir: pathlib.Path,
    base_pgd: pathlib.Path,
    output_pgd: pathlib.Path,
    env: dict[str, str] | None = None,
    dry_run: bool = False,
) -> dict[str, Any]:
    """Merges all .pgc files from pgc_dir into a copy of base_pgd at output_pgd and captures pgomgr /summary."""
    pgcs = sorted(pgc_dir.glob("*.pgc"))
    if not dry_run:
        if not base_pgd.is_file():
            raise FileNotFoundError(f"Base .pgd database not found: {base_pgd}")
        if not pgcs:
            raise FileNotFoundError(f"No .pgc profile count files found in {pgc_dir}")
        output_pgd.parent.mkdir(parents=True, exist_ok=True)
        if base_pgd.resolve() != output_pgd.resolve():
            shutil.copy2(base_pgd, output_pgd)

    cmd_merge = [str(pgomgr), "/merge", str(pgc_dir), str(output_pgd)]
    cmd_summary = [str(pgomgr), "/summary", str(output_pgd)]
    print(f"[PGO CMD] {' '.join(cmd_merge)}")
    summary_text = ""
    if not dry_run:
        subprocess.run(cmd_merge, env=env, creationflags=_below_normal_flags(), check=True)
        r_sum = subprocess.run(
            cmd_summary,
            env=env,
            creationflags=_below_normal_flags(),
            capture_output=True,
            text=True,
            check=True,
        )
        summary_text = r_sum.stdout.strip()

    report = {
        "platform": "windows-msvc",
        "timestamp_utc": datetime.datetime.now(datetime.timezone.utc).isoformat(),
        "pgc_count": len(pgcs),
        "pgc_files": [p.name for p in pgcs],
        "output_pgd": str(output_pgd),
        "summary": summary_text,
    }
    if not dry_run:
        report_path = output_pgd.with_name("pgo_report.json")
        report_path.write_text(json.dumps(report, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    return report


def merge_android_profraw_files(
    llvm_profdata: pathlib.Path,
    profraw_dir: pathlib.Path,
    output_profdata: pathlib.Path,
    dry_run: bool = False,
) -> dict[str, Any]:
    """Merges all .profraw files from profraw_dir into output_profdata via NDK llvm-profdata."""
    raws = sorted(profraw_dir.glob("*.profraw"))
    if not dry_run:
        if not raws:
            raise FileNotFoundError(f"No .profraw files found in {profraw_dir}")
        output_profdata.parent.mkdir(parents=True, exist_ok=True)

    cmd_merge = [str(llvm_profdata), "merge", "-output", str(output_profdata), *[str(p) for p in raws]]
    cmd_show = [str(llvm_profdata), "show", "--topn=10", str(output_profdata)]
    print(f"[PGO CMD] {' '.join(cmd_merge)}")
    summary_text = ""
    if not dry_run:
        subprocess.run(cmd_merge, creationflags=_below_normal_flags(), check=True)
        r_show = subprocess.run(
            cmd_show,
            creationflags=_below_normal_flags(),
            capture_output=True,
            text=True,
            check=True,
        )
        summary_text = r_show.stdout.strip()

    report = {
        "platform": "android-clang-thinlto",
        "timestamp_utc": datetime.datetime.now(datetime.timezone.utc).isoformat(),
        "profraw_count": len(raws),
        "profraw_files": [p.name for p in raws],
        "output_profdata": str(output_profdata),
        "summary": summary_text,
    }
    if not dry_run:
        report_path = output_profdata.with_name("pgo_report.json")
        report_path.write_text(json.dumps(report, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    return report


def run_windows_pipeline(args: argparse.Namespace) -> int:
    manifest = load_scenarios(pathlib.Path(args.scenario))
    tools = find_msvc_pgo_tools()
    for req in ("vcvarsall", "pgomgr", "pgort140", "cmake", "ninja"):
        if not tools[req]:
            raise RuntimeError(f"Required MSVC PGO tool '{req}' not found")

    msvc_env = None if args.dry_run else capture_msvc_env(tools["vcvarsall"])  # type: ignore[arg-type]
    inst_dir = REPO_ROOT / "build_pgo_win_instrument"
    opt_dir = REPO_ROOT / "build_ninja"
    pgd_inst = inst_dir / "bin" / "STORM_SWITCH.pgd"
    output_pgd = pathlib.Path(args.output_pgd)
    qt6_dir = REPO_ROOT / ".cache" / "cpm" / "qt6" / "6.11.1-windows-amd64" / "lib" / "cmake" / "Qt6"
    cpm_cache = REPO_ROOT / ".cache" / "cpm"

    stages = ["instrument", "train", "merge", "optimize"] if args.stage == "all" else [args.stage]

    if "instrument" in stages:
        print(f"=== [Windows PGO 1/4] Instrumented Release build (jobs={LOW_CPU_MAX_JOBS}) ===")
        cfg = [
            str(tools["cmake"]),
            "-S",
            str(REPO_ROOT),
            "-B",
            str(inst_dir),
            "-G",
            "Ninja",
            f"-DCMAKE_MAKE_PROGRAM={tools['ninja']}",
            "-DCMAKE_BUILD_TYPE=Release",
            "-DYUZU_ENABLE_PGO_GENERATE=ON",
            f"-DYUZU_PGO_PGD_OUTPUT={pgd_inst}",
            f"-DSTORM_LTO_THREADS={LOW_CPU_MAX_JOBS}",
            "-DENABLE_QT=ON",
            "-DYUZU_USE_BUNDLED_QT=ON",
            f"-DQt6_DIR={qt6_dir}",
            f"-DCPM_SOURCE_CACHE={cpm_cache}",
            "-DYUZU_CMD=OFF",
            "-DYUZU_ROOM=OFF",
            "-DBUILD_TESTING=OFF",
        ]
        run_low_cpu(cfg, env=msvc_env, dry_run=args.dry_run)
        run_low_cpu(
            [str(tools["ninja"]), "-C", str(inst_dir), "-j", str(LOW_CPU_MAX_JOBS), "yuzu"],
            env=msvc_env,
            dry_run=args.dry_run,
        )
        if not args.dry_run:
            shutil.copy2(tools["pgort140"], inst_dir / "bin" / "pgort140.dll")  # type: ignore[arg-type]
            if not pgd_inst.is_file():
                raise RuntimeError(f"Expected instrumented PGD database missing: {pgd_inst}")
            print(f"[PGO] Deployed pgort140.dll and verified {pgd_inst}")

    if "train" in stages:
        print("=== [Windows PGO 2/4] Scenario training run (5-10 games) ===")
        rom_root_str = args.rom_dir or os.environ.get(manifest.get("default_rom_root_env", "STORM_PGO_ROM_DIR"), "")
        rom_root = pathlib.Path(rom_root_str) if rom_root_str else None
        exe = inst_dir / "bin" / "STORM_SWITCH.exe"
        pgc_dir = inst_dir / "bin"
        if not args.dry_run and not exe.is_file():
            raise FileNotFoundError(f"Instrumented STORM_SWITCH.exe not found: {exe}")

        ran_games = 0
        for sc in manifest["scenarios"]:
            rom_path = (rom_root / sc["rom_file"]) if rom_root else pathlib.Path(sc["rom_file"])
            if not args.dry_run and not rom_path.is_file():
                print(f"[PGO WARN] Skipping missing ROM for '{sc['id']}': {rom_path}")
                continue
            total_sec = int(sc["warmup_sec"]) + int(sc["run_sec"])
            print(f"[PGO TRAIN] {sc['name']} ({sc['title_id']}) for {total_sec}s -> {rom_path}")
            if not args.dry_run:
                proc = subprocess.Popen(
                    [str(exe), "-g", str(rom_path)],
                    cwd=str(pgc_dir),
                    creationflags=_below_normal_flags(),
                )
                time.sleep(total_sec)
                _graceful_close_windows_pid(proc.pid)
                if proc.poll() is None:
                    proc.terminate()
                    proc.wait(timeout=10)
            ran_games += 1

        min_games = int(manifest.get("min_games", 5))
        if not args.dry_run and ran_games < min_games:
            raise RuntimeError(f"Only {ran_games} scenario games ran; minimum required is {min_games}")

    if "merge" in stages:
        print("=== [Windows PGO 3/4] Merging .pgc runs into .pgd via pgomgr ===")
        pgc_dir = pathlib.Path(args.pgc_dir) if args.pgc_dir else (inst_dir / "bin")
        base_pgd = pathlib.Path(args.base_pgd) if args.base_pgd else pgd_inst
        report = merge_msvc_pgc_files(
            pgomgr=tools["pgomgr"],  # type: ignore[arg-type]
            pgc_dir=pgc_dir,
            base_pgd=base_pgd,
            output_pgd=output_pgd,
            env=msvc_env,
            dry_run=args.dry_run,
        )
        print(f"[PGO] Merged {report['pgc_count']} .pgc file(s) -> {output_pgd}")

    if "optimize" in stages:
        print(f"=== [Windows PGO 4/4] Final PGOPTIMIZE Release build (jobs={LOW_CPU_MAX_JOBS}) ===")
        if not args.dry_run and not output_pgd.is_file():
            raise FileNotFoundError(f"Merged .pgd database not found: {output_pgd}")
        cfg = [
            str(tools["cmake"]),
            "-S",
            str(REPO_ROOT),
            "-B",
            str(opt_dir),
            "-G",
            "Ninja",
            f"-DCMAKE_MAKE_PROGRAM={tools['ninja']}",
            "-DCMAKE_BUILD_TYPE=Release",
            "-DYUZU_ENABLE_PGO_USE=ON",
            f"-DYUZU_PGO_PROFILE_PATH={output_pgd}",
            f"-DSTORM_LTO_THREADS={LOW_CPU_MAX_JOBS}",
            "-DENABLE_QT=ON",
            "-DENABLE_QT_TRANSLATION=ON",
            "-DYUZU_USE_BUNDLED_QT=ON",
            f"-DQt6_DIR={qt6_dir}",
            f"-DCPM_SOURCE_CACHE={cpm_cache}",
            "-DYUZU_CMD=ON",
            "-DYUZU_ROOM=ON",
            "-DYUZU_ROOM_STANDALONE=ON",
            "-DENABLE_WEB_SERVICE=ON",
            "-DBUILD_TESTING=OFF",
        ]
        run_low_cpu(cfg, env=msvc_env, dry_run=args.dry_run)
        run_low_cpu(
            [str(tools["ninja"]), "-C", str(opt_dir), "-j", str(LOW_CPU_MAX_JOBS)],
            env=msvc_env,
            dry_run=args.dry_run,
        )
    return 0


def run_android_pipeline(args: argparse.Namespace) -> int:
    manifest = load_scenarios(pathlib.Path(args.scenario))
    tools = find_android_pgo_tools()
    if not tools["llvm_profdata"]:
        raise RuntimeError("NDK llvm-profdata executable not found")

    android_dir = REPO_ROOT / "src" / "android"
    gradlew = android_dir / ("gradlew.bat" if os.name == "nt" else "gradlew")
    raw_dir = REPO_ROOT / "pgo" / "android" / "raw"
    output_profdata = pathlib.Path(args.output_profdata)

    stages = ["instrument", "train", "merge", "optimize"] if args.stage == "all" else [args.stage]

    if "instrument" in stages:
        print("=== [Android PGO 1/4] Instrumented Release APK build (-PYUZU_PGO=generate) ===")
        run_low_cpu(
            [
                str(gradlew),
                "assembleMainlineRelease",
                "-PYUZU_PGO=generate",
                "--max-workers=3",
            ],
            cwd=android_dir,
            dry_run=args.dry_run,
        )

    if "train" in stages:
        print("=== [Android PGO 2/4] Device scenario training & adb pull ===")
        if not tools["adb"]:
            raise RuntimeError("adb executable not found")
        adb = str(tools["adb"])
        apk = android_dir / "app" / "build" / "outputs" / "apk" / "mainline" / "release" / "app-mainline-release.apk"
        run_low_cpu([adb, "install", "-r", str(apk)], dry_run=args.dry_run)
        run_low_cpu(
            [adb, "shell", f"run-as dev.storm_switch sh -c 'mkdir -p {ANDROID_PGO_DEVICE_DIR} && rm -f {ANDROID_PGO_DEVICE_DIR}/*.profraw'"],
            dry_run=args.dry_run,
        )
        device_rom_root = args.device_rom_dir or manifest.get("android_device_rom_root", "/sdcard/SwitchGames")
        for sc in manifest["scenarios"]:
            total_sec = int(sc["warmup_sec"]) + int(sc["run_sec"])
            print(f"[PGO TRAIN] {sc['name']} ({sc['title_id']}) for {total_sec}s from {device_rom_root}/{sc['rom_file']}")
            run_low_cpu(
                [
                    adb,
                    "shell",
                    "am",
                    "start",
                    "-n",
                    "dev.storm_switch/org.yuzu.yuzu_emu.activities.EmulationActivity",
                    "--es",
                    "SelectedGamePath",
                    f"{device_rom_root}/{sc['rom_file']}",
                ],
                dry_run=args.dry_run,
            )
            if not args.dry_run:
                time.sleep(total_sec)
            # Send BACK + HOME to trigger EmulationSession::ShutdownEmulation() -> __llvm_profile_write_file()
            run_low_cpu([adb, "shell", "input", "keyevent", "KEYCODE_BACK"], dry_run=args.dry_run)
            if not args.dry_run:
                time.sleep(3)
        if not args.dry_run:
            raw_dir.mkdir(parents=True, exist_ok=True)
            r_list = subprocess.run(
                [adb, "shell", f"run-as dev.storm_switch ls {ANDROID_PGO_DEVICE_DIR}"],
                capture_output=True,
                text=True,
                check=True,
            )
            for fname in [x.strip() for x in r_list.stdout.splitlines() if x.strip().endswith(".profraw")]:
                out_file = raw_dir / fname
                with out_file.open("wb") as fh:
                    subprocess.run(
                        [adb, "exec-out", "run-as", "dev.storm_switch", "cat", f"{ANDROID_PGO_DEVICE_DIR}/{fname}"],
                        stdout=fh,
                        check=True,
                    )

    if "merge" in stages:
        print("=== [Android PGO 3/4] Merging .profraw runs via NDK llvm-profdata ===")
        profraw_dir = pathlib.Path(args.profraw_dir) if args.profraw_dir else raw_dir
        report = merge_android_profraw_files(
            llvm_profdata=tools["llvm_profdata"],  # type: ignore[arg-type]
            profraw_dir=profraw_dir,
            output_profdata=output_profdata,
            dry_run=args.dry_run,
        )
        print(f"[PGO] Merged {report['profraw_count']} .profraw file(s) -> {output_profdata}")

    if "optimize" in stages:
        print("=== [Android PGO 4/4] Final PGO-Optimized Release APK build (-PYUZU_PGO=use) ===")
        if not args.dry_run and not output_profdata.is_file():
            raise FileNotFoundError(f"Merged .profdata not found: {output_profdata}")
        run_low_cpu(
            [
                str(gradlew),
                "assembleMainlineRelease",
                "-PYUZU_PGO=use",
                f"-PYUZU_PGO_PATH={output_profdata.as_posix()}",
                "--max-workers=3",
            ],
            cwd=android_dir,
            dry_run=args.dry_run,
        )
    return 0


def run_status(args: argparse.Namespace) -> int:
    manifest = load_scenarios(pathlib.Path(args.scenario))
    win_tools = find_msvc_pgo_tools()
    and_tools = find_android_pgo_tools()
    payload = {
        "low_cpu_max_jobs": LOW_CPU_MAX_JOBS,
        "scenario_count": len(manifest["scenarios"]),
        "scenario_bounds": [manifest["min_games"], manifest["max_games"]],
        "windows": {
            "tools": {k: (str(v) if v else None) for k, v in win_tools.items()},
            "merged_pgd_exists": DEFAULT_WIN_PGD.is_file(),
            "merged_pgd_path": str(DEFAULT_WIN_PGD),
        },
        "android": {
            "tools": {k: (str(v) if v else None) for k, v in and_tools.items()},
            "merged_profdata_exists": DEFAULT_ANDROID_PROFDATA.is_file(),
            "merged_profdata_path": str(DEFAULT_ANDROID_PROFDATA),
        },
    }
    print(json.dumps(payload, indent=2, ensure_ascii=False))
    return 0


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="STORM SWITCH PGO release pipeline (Windows MSVC + Android NDK)")
    sub = parser.add_subparsers(dest="command", required=True)

    p_stat = sub.add_parser("status", help="Inspect PGO scenario manifest, toolchains, and merged profiles")
    p_stat.add_argument("--scenario", default=str(DEFAULT_SCENARIO_PATH))

    p_win = sub.add_parser("windows", help="Run Windows MSVC PGO pipeline (PGINSTRUMENT -> train -> pgomgr -> PGOPTIMIZE)")
    p_win.add_argument("--stage", choices=("instrument", "train", "merge", "optimize", "all"), default="all")
    p_win.add_argument("--scenario", default=str(DEFAULT_SCENARIO_PATH))
    p_win.add_argument("--rom-dir", default="")
    p_win.add_argument("--pgc-dir", default="")
    p_win.add_argument("--base-pgd", default="")
    p_win.add_argument("--output-pgd", default=str(DEFAULT_WIN_PGD))
    p_win.add_argument("--dry-run", action="store_true")

    p_and = sub.add_parser("android", help="Run Android Clang+ThinLTO PGO pipeline (generate -> adb train -> llvm-profdata -> use)")
    p_and.add_argument("--stage", choices=("instrument", "train", "merge", "optimize", "all"), default="all")
    p_and.add_argument("--scenario", default=str(DEFAULT_SCENARIO_PATH))
    p_and.add_argument("--device-rom-dir", default="")
    p_and.add_argument("--profraw-dir", default="")
    p_and.add_argument("--output-profdata", default=str(DEFAULT_ANDROID_PROFDATA))
    p_and.add_argument("--dry-run", action="store_true")
    return parser


def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    if args.command == "status":
        return run_status(args)
    if args.command == "windows":
        return run_windows_pipeline(args)
    if args.command == "android":
        return run_android_pipeline(args)
    return 1


if __name__ == "__main__":
    sys.exit(main())
