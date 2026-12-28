# Privacy Policy - STORM SWITCH

## Local-First and Zero Telemetry

**STORM SWITCH** is designed as a local-first application within the STORM ecosystem:

- **No telemetry or analytics**: the application does not collect, track, profile, or transmit usage analytics, device fingerprints, crash dumps, or personal data to third-party telemetry servers.
- **No hidden background network traffic**: network connections occur strictly on explicit user action (such as checking for official releases on GitHub / `https://stormgamesworld.ru`, downloading user-requested metadata, or user-initiated remote connections).
- **Local data storage**: configuration files, user settings, caches, and databases remain strictly on the user's device (Windows `%AppData%` / portable `data/` directory, or Android `/storage/emulated/0/STORM SWITCH` and app-private encrypted storage).
- **Credential protection**: where authentication or secrets are supported, credentials are encrypted locally using platform-native keystores (Windows DPAPI / Android encrypted storage) and are never stored in plain text or committed to source control.

## Contact

Privacy questions or requests regarding **STORM SWITCH** can be submitted via `https://github.com/ReiKatari/STORM_SWITCH/issues` or `https://stormgamesworld.ru`.
