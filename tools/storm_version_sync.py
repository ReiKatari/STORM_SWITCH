#!/usr/bin/env python3
"""K-07: Single-source-of-truth (GIT-TAG) version sync tool and --require-version-bump CI gate."""

from __future__ import annotations

import argparse
import pathlib
import re
import subprocess
import sys

SEMVER_RE = re.compile(r"^(\d+)\.(\d+)\.(\d+)$")
RELEASE_NOTES_HEADER_RE = re.compile(r"^#\s+STORM SWITCH\s+([^\s]+)\s*$", re.MULTILINE)
CORE_INFO_FALLBACK_RE = re.compile(r'(#define\s+STORM_SWITCH_VERSION_LITERAL\s+")([^"]+)(")')
RC_MAJOR_RE = re.compile(r"(#define\s+STORM_RC_VERSION_MAJOR\s+)(\d+)")
RC_MINOR_RE = re.compile(r"(#define\s+STORM_RC_VERSION_MINOR\s+)(\d+)")
RC_PATCH_RE = re.compile(r"(#define\s+STORM_RC_VERSION_PATCH\s+)(\d+)")
RC_STR_RE = re.compile(r'(#define\s+STORM_SWITCH_VERSION_LITERAL\s+")([^"]+)(")')
CSPROJ_FALLBACK_RE = re.compile(r"(<StormVersion Condition=\"'\$\(StormVersion\)' == ''\">)([^<]+)(</StormVersion>)")
MANIFEST_VERSION_RE = re.compile(r'(<assemblyIdentity\s+version=")([^"]+)("\s+name="STORM\.SWITCH\.Setup"\s*/>)')
ISS_VERSION_RE = re.compile(r'(#define\s+MyAppVersion\s+")([^"]+)(")')
STALE_VERSION_RE = re.compile(r'"(?:15\.2\.0|16\.3\.1|18\.4\.1)"')


def parse_semver(raw: str) -> tuple[int, int, int]:
    s = raw.lstrip("\ufeff").strip()
    m = SEMVER_RE.match(s)
    if not m:
        raise ValueError(f"Invalid semantic version '{raw}' (expected clean MAJOR.MINOR.PATCH without 'v' prefix)")
    return int(m.group(1)), int(m.group(2)), int(m.group(3))


def read_git_tag(repo_root: pathlib.Path) -> str:
    tag_file = repo_root / "GIT-TAG"
    if not tag_file.is_file():
        raise FileNotFoundError(f"Single version source missing: {tag_file}")
    ver = tag_file.read_text(encoding="utf-8").lstrip("\ufeff").strip()
    parse_semver(ver)
    return ver


def resolve_previous_version(repo_root: pathlib.Path, base_version: str | None, base_ref: str | None) -> str | None:
    if base_version:
        clean = base_version.strip().lstrip("vV")
        parse_semver(clean)
        return clean

    if base_ref:
        r = subprocess.run(
            ["git", "-C", str(repo_root), "show", f"{base_ref}:GIT-TAG"],
            capture_output=True,
            text=True,
        )
        if r.returncode == 0 and r.stdout.strip():
            clean = r.stdout.strip().lstrip("\ufeffvV")
            parse_semver(clean)
            return clean
        raise RuntimeError(f"Failed to read GIT-TAG from git ref '{base_ref}': {r.stderr.strip()}")

    r = subprocess.run(
        ["git", "-C", str(repo_root), "describe", "--tags", "--abbrev=0"],
        capture_output=True,
        text=True,
    )
    if r.returncode == 0 and r.stdout.strip():
        clean = r.stdout.strip().lstrip("vV")
        if SEMVER_RE.match(clean):
            return clean
    return None


def sync_derived_files(repo_root: pathlib.Path, version: str) -> list[str]:
    major, minor, patch = parse_semver(version)
    updated: list[str] = []

    def _write_if_changed(path: pathlib.Path, new_text: str) -> None:
        old_text = path.read_text(encoding="utf-8") if path.is_file() else None
        if old_text != new_text:
            path.write_bytes(new_text.encode("utf-8"))
            updated.append(str(path))

    # 1. GIT-TAG & GIT-RELEASE
    _write_if_changed(repo_root / "GIT-TAG", f"{version}\n")
    _write_if_changed(repo_root / "GIT-RELEASE", f"{version}\n")

    # 2. src/core/storm_core_info.h fallback literal
    sci = repo_root / "src" / "core" / "storm_core_info.h"
    if sci.is_file():
        txt = sci.read_text(encoding="utf-8")
        new_txt = CORE_INFO_FALLBACK_RE.sub(rf"\g<1>{version}\g<3>", txt, count=1)
        _write_if_changed(sci, new_txt)

    # 3. Windows .rc fallback version macros (GUI, CLI, dedicated room)
    for rc_rel in (
        ("src", "storm_switch", "storm_switch.rc"),
        ("src", "yuzu_cmd", "storm_switch_cmd.rc"),
        ("src", "dedicated_room", "storm_switch_room.rc"),
    ):
        rc = repo_root.joinpath(*rc_rel)
        if rc.is_file():
            txt = rc.read_text(encoding="utf-8")
            txt = RC_MAJOR_RE.sub(rf"\g<1>{major}", txt, count=1)
            txt = RC_MINOR_RE.sub(rf"\g<1>{minor}", txt, count=1)
            txt = RC_PATCH_RE.sub(rf"\g<1>{patch}", txt, count=1)
            txt = RC_STR_RE.sub(rf"\g<1>{version}\g<3>", txt, count=1)
            _write_if_changed(rc, txt)

    # 4. RELEASE_NOTES.md H1 version heading
    rn = repo_root / "RELEASE_NOTES.md"
    if rn.is_file():
        txt = rn.read_text(encoding="utf-8")
        if RELEASE_NOTES_HEADER_RE.search(txt):
            new_txt = RELEASE_NOTES_HEADER_RE.sub(f"# STORM SWITCH {version}", txt, count=1)
            _write_if_changed(rn, new_txt)

    # 5. installer/StormInstaller.csproj detached fallback
    csproj = repo_root.parent / "installer" / "StormInstaller.csproj"
    if csproj.is_file():
        txt = csproj.read_text(encoding="utf-8")
        new_txt = CSPROJ_FALLBACK_RE.sub(rf"\g<1>{version}\g<3>", txt, count=1)
        _write_if_changed(csproj, new_txt)

    # 6. installer/app.manifest assemblyIdentity version
    manifest = repo_root.parent / "installer" / "app.manifest"
    if manifest.is_file():
        txt = manifest.read_text(encoding="utf-8")
        new_txt = MANIFEST_VERSION_RE.sub(rf"\g<1>{version}.0\g<3>", txt, count=1)
        _write_if_changed(manifest, new_txt)

    # 7. Legacy Inno Setup scripts (.iss)
    for iss_rel in (
        ("installer", "STORM_SWITCH.iss"),
        ("dist", "installer", "storm_switch_setup.iss"),
    ):
        iss_path = repo_root.joinpath(*iss_rel)
        if iss_path.is_file():
            txt = iss_path.read_text(encoding="utf-8")
            new_txt = ISS_VERSION_RE.sub(rf"\g<1>{version}\g<3>", txt, count=1)
            _write_if_changed(iss_path, new_txt)

    return updated


def verify_version_parity(
    repo_root: pathlib.Path,
    require_bump: bool = False,
    base_version: str | None = None,
    base_ref: str | None = None,
) -> tuple[str, list[str]]:
    errors: list[str] = []
    try:
        version = read_git_tag(repo_root)
    except Exception as exc:
        return "", [str(exc)]

    major, minor, patch = parse_semver(version)

    # 1. GIT-RELEASE must match GIT-TAG
    gr = repo_root / "GIT-RELEASE"
    if not gr.is_file():
        errors.append("GIT-RELEASE missing")
    else:
        gr_v = gr.read_text(encoding="utf-8").lstrip("\ufeff").strip()
        if gr_v != version:
            errors.append(f"GIT-RELEASE ({gr_v}) != GIT-TAG ({version})")

    # 2. RELEASE_NOTES.md heading must match GIT-TAG
    rn = repo_root / "RELEASE_NOTES.md"
    if not rn.is_file():
        errors.append("RELEASE_NOTES.md missing")
    else:
        m = RELEASE_NOTES_HEADER_RE.search(rn.read_text(encoding="utf-8"))
        if not m:
            errors.append("RELEASE_NOTES.md missing '# STORM SWITCH <version>' heading")
        elif m.group(1) != version:
            errors.append(f"RELEASE_NOTES.md ({m.group(1)}) != GIT-TAG ({version})")

    # 3. CMakeLists.txt, GenerateSCMRev.cmake, build.gradle.kts, build_storm.bat, package_release.ps1 read GIT-TAG
    cmake_txt = (repo_root / "CMakeLists.txt").read_text(encoding="utf-8")
    if 'GIT-TAG' not in cmake_txt or 'project(yuzu VERSION ${STORM_SWITCH_VERSION})' not in cmake_txt:
        errors.append("CMakeLists.txt does not derive project version from GIT-TAG")

    gscm_txt = (repo_root / "CMakeModules" / "GenerateSCMRev.cmake").read_text(encoding="utf-8")
    if 'GIT-TAG' not in gscm_txt or '"18.4.1"' in gscm_txt:
        errors.append("GenerateSCMRev.cmake must prioritize GIT-TAG without stale 18.4.1 fallback")

    gradle_txt = (repo_root / "src" / "android" / "app" / "build.gradle.kts").read_text(encoding="utf-8")
    if "readCanonicalGitTag(" not in gradle_txt:
        errors.append("build.gradle.kts does not read appVersionName from GIT-TAG")

    bat_txt = (repo_root / "build_storm.bat").read_text(encoding="utf-8")
    if "GIT-TAG" not in bat_txt or "-DGIT_TAG=\"%STORM_VER%\"" not in bat_txt:
        errors.append("build_storm.bat does not read STORM_VER from GIT-TAG")

    pkg_txt = (repo_root / "package_release.ps1").read_text(encoding="utf-8")
    if "GIT-TAG" not in pkg_txt:
        errors.append("package_release.ps1 does not read version from GIT-TAG")

    # 4. Fallback version macros in storm_core_info.h & storm_switch.rc must match GIT-TAG
    sci_txt = (repo_root / "src" / "core" / "storm_core_info.h").read_text(encoding="utf-8")
    m_sci = CORE_INFO_FALLBACK_RE.search(sci_txt)
    if not m_sci or m_sci.group(2) != version:
        errors.append(f"storm_core_info.h fallback ({m_sci.group(2) if m_sci else 'missing'}) != GIT-TAG ({version})")

    for rc_rel in (
        ("src", "storm_switch", "storm_switch.rc"),
        ("src", "yuzu_cmd", "storm_switch_cmd.rc"),
        ("src", "dedicated_room", "storm_switch_room.rc"),
    ):
        rc_path = repo_root.joinpath(*rc_rel)
        if not rc_path.is_file():
            errors.append(f"{'/'.join(rc_rel)} missing")
            continue
        rc_txt = rc_path.read_text(encoding="utf-8")
        m_rc_maj = RC_MAJOR_RE.search(rc_txt)
        m_rc_min = RC_MINOR_RE.search(rc_txt)
        m_rc_pat = RC_PATCH_RE.search(rc_txt)
        m_rc_str = RC_STR_RE.search(rc_txt)
        if (
            not (m_rc_maj and m_rc_min and m_rc_pat and m_rc_str)
            or (int(m_rc_maj.group(2)), int(m_rc_min.group(2)), int(m_rc_pat.group(2))) != (major, minor, patch)
            or m_rc_str.group(2) != version
        ):
            errors.append(f"{rc_path.name} fallback version macros out of sync with GIT-TAG ({version})")

    # 5. about_dialog.cpp and main_window.cpp must not hardcode stale version literals in code
    about_txt = (repo_root / "src" / "storm_switch" / "about_dialog.cpp").read_text(encoding="utf-8")
    if "STORM_ENGINE_VERSION" not in about_txt or "STORM CORE 20.0.0" in about_txt:
        errors.append("about_dialog.cpp must derive engine version from Core::StormEngine::STORM_ENGINE_VERSION")

    mw_lines = (repo_root / "src" / "storm_switch" / "main_window.cpp").read_text(encoding="utf-8").splitlines()
    for lineno, line in enumerate(mw_lines, 1):
        code_part = line.split("//", 1)[0]
        if STALE_VERSION_RE.search(code_part):
            errors.append(f"main_window.cpp:{lineno} contains stale hardcoded version literal")

    # 6. Installer reads GIT-TAG dynamically + manifest & legacy .iss scripts match GIT-TAG
    csproj = repo_root.parent / "installer" / "StormInstaller.csproj"
    if csproj.is_file():
        cs_txt = csproj.read_text(encoding="utf-8")
        if "Build\\GIT-TAG" not in cs_txt or "$(StormVersion)" not in cs_txt:
            errors.append("StormInstaller.csproj does not read StormVersion from Build\\GIT-TAG")

    manifest = repo_root.parent / "installer" / "app.manifest"
    if manifest.is_file():
        m_man = MANIFEST_VERSION_RE.search(manifest.read_text(encoding="utf-8"))
        if not m_man or m_man.group(2) != f"{version}.0":
            errors.append(f"installer/app.manifest ({m_man.group(2) if m_man else 'missing'}) != {version}.0")

    for iss_rel in (
        ("installer", "STORM_SWITCH.iss"),
        ("dist", "installer", "storm_switch_setup.iss"),
    ):
        iss_path = repo_root.joinpath(*iss_rel)
        if iss_path.is_file():
            m_iss = ISS_VERSION_RE.search(iss_path.read_text(encoding="utf-8"))
            if not m_iss or m_iss.group(2) != version:
                errors.append(f"{'/'.join(iss_rel)} ({m_iss.group(2) if m_iss else 'missing'}) != GIT-TAG ({version})")

    # 7. --require-version-bump gate (Global Rule 15 / E241)
    if require_bump:
        prev = resolve_previous_version(repo_root, base_version=base_version, base_ref=base_ref)
        if prev is None:
            errors.append("--require-version-bump: unable to determine baseline version (provide --base-version or --base-ref)")
        else:
            if parse_semver(version) <= parse_semver(prev):
                errors.append(
                    f"--require-version-bump FAILED: current GIT-TAG ({version}) must be strictly greater than baseline ({prev})"
                )

    return version, errors


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="STORM SWITCH single-source (GIT-TAG) version sync & bump gate")
    parser.add_argument("--repo-root", default=str(pathlib.Path(__file__).resolve().parent.parent))
    parser.add_argument("--sync", action="store_true", help="Synchronize derived version files from GIT-TAG")
    parser.add_argument("--set", dest="set_version", default="", help="Set new MAJOR.MINOR.PATCH in GIT-TAG and sync all files")
    parser.add_argument(
        "--require-version-bump",
        action="store_true",
        help="Fail unless GIT-TAG is strictly greater than --base-version / --base-ref / latest git tag",
    )
    parser.add_argument("--base-version", default=None, help="Explicit baseline version for --require-version-bump")
    parser.add_argument("--base-ref", default=None, help="Git ref whose GIT-TAG is the baseline for --require-version-bump")
    args = parser.parse_args(argv)

    repo_root = pathlib.Path(args.repo_root).resolve()

    if args.set_version:
        parse_semver(args.set_version)
        updated = sync_derived_files(repo_root, args.set_version.strip())
        print(f"SYNCED [K-07]: Set version {args.set_version.strip()} across {len(updated)} file(s).")
    elif args.sync:
        ver = read_git_tag(repo_root)
        updated = sync_derived_files(repo_root, ver)
        print(f"SYNCED [K-07]: Synchronized {len(updated)} derived file(s) from GIT-TAG ({ver}).")

    version, errors = verify_version_parity(
        repo_root,
        require_bump=args.require_version_bump,
        base_version=args.base_version,
        base_ref=args.base_ref,
    )
    if errors:
        print(f"FAIL [K-07]: Version consistency / bump gate failed ({len(errors)} error(s)):")
        for err in errors:
            print(f"  - {err}")
        return 1

    bump_note = " + version-bump verified" if args.require_version_bump else ""
    print(f"PASS [K-07]: Single-source version parity OK (GIT-TAG={version}{bump_note}).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
