# STORM SWITCH Internal Brand Unification Plan (L-07)

This document defines the phased, zero-breakage unification of legacy `yuzu` / `eden` internal identifiers into canonical `STORM` names across Desktop C++ and Android Kotlin.

## Hard Compatibility Invariants (Never Change)

1. **Android `applicationId`**: remains `dev.storm_switch` in `src/android/app/build.gradle.kts` (prevents breaking Play/sideload updates, Android keystore identity, and scoped app storage).
2. **Android Manifest Application & JNI Class Signatures**: `org.yuzu.yuzu_emu.YuzuApplication` and JNI `Java_org_yuzu_yuzu_emu_*` entry points remain binary-compatible until a dedicated major ABI migration.
3. **User Data Directories**: existing user saves, keys, NAND, and config folders keep automatic migration support via `Common::FS::EmuPath` / `GetLegacyPath`.

## Phase 1 - Canonical APIs & Safe Renames (Completed in L-07)

| Legacy Surface | Canonical STORM Surface | Compatibility Bridge | Status |
|---|---|---|---|
| `src/storm_switch/yuzu.rc` | `src/storm_switch/storm_switch.rc` | Updated in `src/storm_switch/CMakeLists.txt` and `tools/storm_version_sync.py` | Completed |
| `src/yuzu_cmd/yuzu.rc` | `src/yuzu_cmd/storm_switch_cmd.rc` | Updated in `src/yuzu_cmd/CMakeLists.txt` (uses `AppIcon.ico`) | Completed |
| `Common::FS::EdenPath` | `Common::FS::StormPath` (`StormDir`) | `using EdenPath = StormPath;`, `EdenDir = StormDir` | Completed |
| `Common::FS::GetEdenPath` / `GetEdenPathString` | `Common::FS::GetStormPath` / `GetStormPathString` | Inline zero-cost forwarding aliases | Completed |
| `Common::FS::SetEdenPath` | `Common::FS::SetStormPath` | Inline zero-cost forwarding aliases (incl. Win32 template) | Completed |
| `Common::FS::CreateEdenPaths()` | `Common::FS::CreateStormPaths()` | All callers migrated (`main_window.cpp`, `qt_common.cpp`); inline alias kept | Completed |
| `org.yuzu.yuzu_emu.YuzuApplication` | `StormApplication` / `StormApp.context` | Kotlin `typealias StormApplication = YuzuApplication` in `StormApplication.kt` | Completed |

## Phase 2 - Incremental Caller Migration (Ongoing)

- Every newly added or touched C++ file must use `Common::FS::StormPath`, `GetStormPath`, `GetStormPathString`, `SetStormPath`, and `CreateStormPaths`.
- Every newly added or touched Android Kotlin file must use `StormApplication` or `StormApp.context` (e.g., `CompatRegistry.kt`).
- Keep `src/common/fs/path_util.h` inline aliases intact while legacy upstream callers remain.

## Phase 3 - Deprecation & Cleanup (Future Major Release)

- Once legacy `EdenPath` / `GetEdenPath` / `SetEdenPath` caller count reaches 0, mark aliases `[[deprecated]]` for one release cycle before removal.
- Android `applicationId` (`dev.storm_switch`) remains permanently preserved.
