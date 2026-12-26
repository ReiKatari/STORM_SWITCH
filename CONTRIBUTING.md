# Contributing to STORM SWITCH

Thank you for helping improve **STORM SWITCH** (`ReiKatari/STORM_SWITCH`).

## Workflow
1. Fork the repository and create a branch from `STORM_SWITCH_ACTUAL`.
2. Keep changes focused, minimal, and free of unrelated formatting noise.
3. Add or update automated verification checks in `tests/storm_regression_gate.py` when fixing bugs.
4. Run local static checks before opening a pull request.

## Code and Documentation Rules
- Use strictly ASCII hyphen `-` (avoid em-dashes and en-dashes).
- Keep version strings clean without a `v` prefix (for example `20.12.0`).
- Never commit API tokens, signing keys, certificates, `prod.keys`, firmware, ROM dumps, build outputs, or personal user paths.
- Keep `README.md` formatted according to STORM project standards (no URLs inside the acknowledgements section).

## Building Locally
- **Windows x64**: run `build_storm.bat` (uses `vswhere`, CMake, Ninja, bundled Qt 6, and `BelowNormal` CPU priority).
- **Android ARM64**: set `JAVA_HOME` (JDK 21) and `ANDROID_HOME`, then run `build_android.bat` (builds `mainline`, `legacy`, and `sdk27` flavors).
