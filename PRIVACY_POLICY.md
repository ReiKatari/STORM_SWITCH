# Privacy Policy

STORM SWITCH processes game ROMs, firmware, decryption keys, saves, shader caches, and local settings strictly on your device.
No personal files, ROM libraries, or saves are uploaded to external servers unless you explicitly initiate an optional network feature.

## Optional Network Endpoints and Data Handling

All network requests below are initiated only when you check for updates or explicitly open the corresponding tool. All remote endpoints use HTTPS with TLS certificate verification:

1. **Application Updates**:
   - Hosts: `stormgamesworld.ru`, `api.github.com`, `github.com`, `objects.githubusercontent.com`.
   - Purpose: Check the latest STORM SWITCH version and download cryptographically verified installers or APKs (SHA-256 + `STORM SERTIFICATE` pinning).
   - Data sent: Standard HTTP headers (IP address, User-Agent with emulator version).
2. **Online Tools (Firmware and Keys Manager)**:
   - Hosts: `api.github.com`, `github.com` (`ReiKatari/STORM_SWITCH_TOOLS`).
   - Purpose: User-triggered download of firmware/key packages when requested from the Online Tools dialog.
3. **STORM GAMES WORLD Catalog and Optional Cloud Save Sync**:
   - Host: `stormgamesworld.ru` (`/api/games`, `/api/emulator/save-sync`).
   - Purpose: Browse catalog metadata or explicitly upload/download save archives for a selected Title ID over HTTPS.
4. **LAN Save Sync (Local Network Only)**:
   - Protocol: Direct device-to-device transfer restricted strictly to private LAN/VPN IPv4 ranges (`10.x`, `172.16-31.x`, `192.168.x`, `100.64-127.x`), protected by a per-session random pairing PIN (`Authorization: Bearer` / `X-Storm-Sync-Token`). No data leaves your local network.
5. **Android Custom GPU Driver Manager**:
   - Hosts: `stormgamesworld.ru`, `api.github.com`, `github.com`.
   - Purpose: User-triggered download of Turnip / PanVK / STORM DRIVER packages.
6. **Mods, Cheats, and Amiibo Databases**:
   - Hosts: `gamebanana.com`, `cdn.jsdelivr.net`, `raw.githubusercontent.com`, `tinfoil.media`, `api.github.com`, `www.amiiboapi.org`.
   - Purpose: User-triggered search and download of mods, cheat codes, or Amiibo definitions by Title ID.
7. **Optional Screen Auto-Translator and On-Device OCR**:
   - On-device OCR: Google ML Kit text recognition models are lazy-loaded only when the Auto-Translator is enabled; screen frames are processed locally on your device.
   - Translation APIs (only when enabled by the user): Selected provider (`api.deepl.com`, `api-free.deepl.com`, `api.openai.com`, `generativelanguage.googleapis.com`, `translate.googleapis.com`, `clients5.google.com`, `api.mymemory.translated.net`) receives only the recognized game text snippets.
8. **Multiplayer Rooms and Web Services**:
   - Host: User-configured HTTPS Web API (`https://api.ynet-fun.xyz` by default) and user-selected multiplayer rooms.
9. **DNS-over-HTTPS Fallback (Android)**:
   - Hosts: `1.1.1.1`, `cloudflare-dns.com`, `dns.google`.
   - Purpose: Encrypted hostname resolution when the device ISP blocks standard DNS lookups.

## Diagnostics and Telemetry

- Nintendo telemetry endpoints are blocked by default (`block_nintendo_telemetry = true`).
- Crash logs and diagnostic dumps remain strictly local on your device unless you manually export and share them.
