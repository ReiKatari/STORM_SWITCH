#!/usr/bin/env python3
"""K-09: Workspace root hygiene & release artifact retention (keep latest 2 versions in Assembling/ and Files/)."""

from __future__ import annotations

import argparse
import pathlib
import re
import shutil
import sys

ROOT_ALLOWED_FILES: frozenset[str] = frozenset({"AGENTS.md", ".om-project"})
ROOT_ALLOWED_DIRS: frozenset[str] = frozenset(
    {
        ".agent",
        ".agents",
        ".backups",
        ".bonsai",
        "Assembling",
        "Assembling_AVX2",
        "Build",
        "Files",
        "Releases",
        "WORK",
        "drivers",
        "installer",
    }
)
VERSIONED_ARTIFACT_RE = re.compile(
    r"^STORM_SWITCH_(\d+)\.(\d+)\.(\d+)(?:_[A-Za-z0-9._-]+)?\.(?:apk|zip|exe)$",
    re.IGNORECASE,
)


def parse_artifact_version(filename: str) -> tuple[int, int, int] | None:
    m = VERSIONED_ARTIFACT_RE.match(filename)
    if not m:
        return None
    return int(m.group(1)), int(m.group(2)), int(m.group(3))


def scan_workspace_root(workspace_root: pathlib.Path) -> tuple[list[pathlib.Path], list[pathlib.Path]]:
    """Returns (stray_files, stray_cache_dirs) in workspace_root."""
    stray_files: list[pathlib.Path] = []
    stray_dirs: list[pathlib.Path] = []
    for entry in sorted(workspace_root.iterdir()):
        if entry.is_file():
            if entry.name not in ROOT_ALLOWED_FILES:
                stray_files.append(entry)
        elif entry.is_dir():
            if entry.name == "__pycache__":
                stray_dirs.append(entry)
    return stray_files, stray_dirs


def plan_artifact_retention(
    directory: pathlib.Path, keep_versions: int = 2
) -> tuple[list[tuple[int, int, int]], list[pathlib.Path]]:
    """Returns (kept_versions_desc, files_to_prune) for versioned STORM_SWITCH_* artifacts."""
    if not directory.is_dir():
        return [], []
    by_version: dict[tuple[int, int, int], list[pathlib.Path]] = {}
    for entry in sorted(directory.iterdir()):
        if not entry.is_file():
            continue
        ver = parse_artifact_version(entry.name)
        if ver is not None:
            by_version.setdefault(ver, []).append(entry)

    sorted_versions = sorted(by_version.keys(), reverse=True)
    kept = sorted_versions[:keep_versions]
    prune: list[pathlib.Path] = []
    for old_ver in sorted_versions[keep_versions:]:
        prune.extend(sorted(by_version[old_ver]))
    return kept, prune


def apply_cleanup(
    workspace_root: pathlib.Path, keep_versions: int = 2, dry_run: bool = False
) -> dict[str, object]:
    stray_files, stray_dirs = scan_workspace_root(workspace_root)
    archive_dir = workspace_root / "WORK" / "root_archive"
    moved_files: list[str] = []
    removed_dirs: list[str] = []

    if stray_files and not dry_run:
        archive_dir.mkdir(parents=True, exist_ok=True)
    for src in stray_files:
        dst = archive_dir / src.name
        if not dry_run:
            if dst.exists():
                dst = archive_dir / f"{src.stem}_root{src.suffix}"
            shutil.move(str(src), str(dst))
        moved_files.append(src.name)

    for d in stray_dirs:
        if not dry_run:
            shutil.rmtree(d)
        removed_dirs.append(d.name)

    pruned_summary: dict[str, dict[str, object]] = {}
    for sub in ("Assembling", "Files"):
        target_dir = workspace_root / sub
        kept, to_prune = plan_artifact_retention(target_dir, keep_versions=keep_versions)
        freed_bytes = sum(p.stat().st_size for p in to_prune if p.is_file())
        if not dry_run:
            for p in to_prune:
                p.unlink(missing_ok=True)
        pruned_summary[sub] = {
            "kept_versions": [".".join(map(str, v)) for v in kept],
            "pruned_count": len(to_prune),
            "freed_mb": round(freed_bytes / (1024 * 1024), 1),
        }

    return {
        "dry_run": dry_run,
        "moved_root_files": moved_files,
        "removed_cache_dirs": removed_dirs,
        "artifact_retention": pruned_summary,
    }


def verify_workspace_hygiene(workspace_root: pathlib.Path, keep_versions: int = 2) -> list[str]:
    errors: list[str] = []
    stray_files, stray_dirs = scan_workspace_root(workspace_root)
    if stray_files:
        sample = ", ".join(p.name for p in stray_files[:8])
        errors.append(f"Workspace root has {len(stray_files)} stray debug file(s) (move to WORK/): {sample}")
    if stray_dirs:
        errors.append(f"Workspace root has stray cache dir(s): {', '.join(d.name for d in stray_dirs)}")

    for sub in ("Assembling", "Files"):
        kept, to_prune = plan_artifact_retention(workspace_root / sub, keep_versions=keep_versions)
        if to_prune:
            errors.append(
                f"{sub}/ retains more than {keep_versions} STORM_SWITCH versions "
                f"(keep={['.'.join(map(str, v)) for v in kept]}, excess_files={len(to_prune)})"
            )
    return errors


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="STORM SWITCH workspace root cleanup & 2-version artifact retention")
    parser.add_argument("--workspace-root", default=str(pathlib.Path(__file__).resolve().parent.parent.parent))
    parser.add_argument("--keep-versions", type=int, default=2)
    parser.add_argument("--apply", action="store_true", help="Move root debug files to WORK/root_archive and prune old artifacts")
    parser.add_argument("--dry-run", action="store_true", help="With --apply, preview actions without modifying files")
    args = parser.parse_args(argv)

    ws = pathlib.Path(args.workspace_root).resolve()
    if args.apply:
        summary = apply_cleanup(ws, keep_versions=args.keep_versions, dry_run=args.dry_run)
        mode = "DRY-RUN" if args.dry_run else "CLEANED"
        print(f"{mode} [K-09]: moved_root_files={len(summary['moved_root_files'])}, removed_cache_dirs={summary['removed_cache_dirs']}")
        for sub, info in summary["artifact_retention"].items():  # type: ignore[union-attr]
            print(
                f"  {sub}/: kept={info['kept_versions']}, pruned={info['pruned_count']} files ({info['freed_mb']} MB)"
            )
        if args.dry_run:
            return 0

    errors = verify_workspace_hygiene(ws, keep_versions=args.keep_versions)
    if errors:
        print(f"FAIL [K-09]: Workspace hygiene errors ({len(errors)}):")
        for e in errors:
            print(f"  - {e}")
        return 1

    print(f"PASS [K-09]: Workspace root is clean and Assembling/ + Files/ retain <= {args.keep_versions} latest versions.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
