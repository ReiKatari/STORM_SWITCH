# STORM SWITCH 20.0.0

## Русский (RU)
- **Сбалансированный вывод изображения и точная цветопередача:** по умолчанию используется билинейный фильтр масштабирования (`Bilinear`) для чёткого нецелочисленного масштабирования 3D-игр без ступенчатости, с опциональным выбором `Nearest Neighbor` (пиксельная резкость), `Bicubic`, `Lanczos`, `ScaleForce` и `AMD FSR / FSR 3.1`, а также `VSync FIFO` и несжатое декодирование ASTC (`Uncompressed`) по умолчанию.
- **AMD FSR 3.1 (6 профилей):** полный 6-уровневый масштабатор AMD FSR 3.1 с профилем «Ультра качество (80%)» по умолчанию при включении фильтра.
- **Vulkan, шейдеры и стабильность рендера:** исправлены кэш пайплайнов и дескрипторные буферы, fallback-конверсия `ABGR8 -> D24S8` без `shader_stencil_export`, буферные пути конверсии 1D/2D/3D-текстур, полная поддержка форматов Fermi2D/SoftwareBlit и явный режим разрежённых текстур Switch 2 (`Auto` / `Strict` / `Aggressive`).
- **STORM GAMES WORLD и библиотека:** ускоренный холодный запуск, бинарный кэш TitleDB, синхронизация статусов установки/обновления и единая 12-язычная локализация.
- **Мультиплеер (4 режима):** полная поддержка локальной игры, локальной сети (LAN), игры через интернет по коду комнаты и режима «Локальный через интернет».

## English (EN)
- **Balanced Video Scaling & Color Fidelity:** defaults to `Bilinear` window adapting filter for clean non-integer 3D scaling without jagged edges, with optional `Nearest Neighbor` (pixel-sharp), `Bicubic`, `Lanczos`, `ScaleForce`, and `AMD FSR / FSR 3.1`, alongside `FIFO` VSync and `Uncompressed` ASTC decoding by default.
- **AMD FSR 3.1 (6 Tiers):** full 6-tier AMD FidelityFX FSR 3.1 pipeline defaulting to Ultra Quality (80%) when selected.
- **Vulkan, Shaders & Rendering Stability:** hardened pipeline cache and descriptor buffers, core Vulkan 1.0 `ABGR8 -> D24S8` fallback without `shader_stencil_export`, buffer-mediated 1D/2D/3D texture conversions, complete Fermi2D/SoftwareBlit format coverage, and explicit Switch 2 sparse texture modes (`Auto` / `Strict` / `Aggressive`).
- **STORM GAMES WORLD & Library:** faster cold startup, binary TitleDB cache, live install/update status sync, and 12-language localization.
- **4-Mode Multiplayer:** Local, LAN Discovery/TCP, Internet Room Code Relay, and Local-over-Internet tunneling.

## Español (ES)
- **STORM SWITCH 20.0.0:** Escalado `Bilinear` por defecto (con `Nearest Neighbor`, `AMD FSR 3.1` Ultra Quality 80% y otros filtros opcionales), `VSync FIFO` y ASTC sin compresión por defecto, mejoras de estabilidad Vulkan/Switch 2 y multijugador Local, LAN, Internet y Local por Internet.

## Français (FR)
- **STORM SWITCH 20.0.0:** Filtrage `Bilinear` par défaut (avec `Nearest Neighbor`, `AMD FSR 3.1` Ultra Quality 80% et autres filtres en option), `VSync FIFO` et ASTC sans compression par défaut, améliorations de stabilité Vulkan/Switch 2 et multijoueur Local, LAN, Internet et Local sur Internet.

## Deutsch (DE)
- **STORM SWITCH 20.0.0:** Standardmäßiger `Bilinear`-Skalierungsfilter (mit optionalem `Nearest Neighbor`, `AMD FSR 3.1` Ultra Quality 80% und weiteren Filtern), `VSync FIFO` und unkomprimiertes ASTC als Standard, Vulkan/Switch-2-Stabilitätsverbesserungen sowie Mehrspieler (Lokal, LAN, Internet, Lokal über Internet).

## Italiano (IT)
- **STORM SWITCH 20.0.0:** Filtro di scalatura `Bilinear` predefinito (con `Nearest Neighbor`, `AMD FSR 3.1` Ultra Quality 80% e altri filtri opzionali), `VSync FIFO` e ASTC non compresso predefiniti, miglioramenti di stabilità Vulkan/Switch 2 e multigiocatore Locale, LAN, Internet e Locale via Internet.

## Português (PT-BR)
- **STORM SWITCH 20.0.0:** Filtro de escala `Bilinear` por padrão (com `Nearest Neighbor`, `AMD FSR 3.1` Ultra Quality 80% e outros filtros opcionais), `VSync FIFO` e ASTC sem compressão por padrão, melhorias de estabilidade Vulkan/Switch 2 e multiplayer Local, LAN, Internet e Local pela Internet.

## Bahasa Indonesia (ID)
- **STORM SWITCH 20.0.0:** Filter skala bawaan `Bilinear` (dengan opsi `Nearest Neighbor`, `AMD FSR 3.1` Ultra Quality 80%, dan filter lain), `VSync FIFO` dan ASTC tanpa kompresi sebagai bawaan, peningkatan stabilitas Vulkan/Switch 2, serta multipemain Lokal, LAN, Internet, dan Lokal via Internet.

## 日本語 (JA)
- **STORM SWITCH 20.0.0:** 既定のスケーリングフィルタに `Bilinear` を採用（`Nearest Neighbor` ピクセルシャープや `AMD FSR 3.1` Ultra Quality 80% などを任意選択可能）、既定で `VSync FIFO` と無圧縮 ASTC デコードを使用し、Vulkan / Switch 2 の安定性向上とローカル・LAN・インターネット・インターネット経由ローカルマルチプレイに対応しました。

## 한국어 (KO)
- **STORM SWITCH 20.0.0:** 기본 스케일링 필터로 `Bilinear` 적용(`Nearest Neighbor` 픽셀 선명화, `AMD FSR 3.1` Ultra Quality 80% 등 선택 가능), 기본 `VSync FIFO` 및 무압축 ASTC 디코딩, Vulkan / Switch 2 안정성 개선 및 로컬/LAN/인터넷/인터넷 경유 로컬 멀티플레이를 지원합니다.

## 简体中文 (ZH-Hans)
- **STORM SWITCH 20.0.0:** 默认采用 `Bilinear` 双线性缩放过滤（可选 `Nearest Neighbor` 像素锐化、`AMD FSR 3.1` 80% 超高质量等多种滤镜），默认启用 `VSync FIFO` 与无损 ASTC 解码，全面提升 Vulkan / Switch 2 渲染稳定性，并支持本地、局域网、互联网与互联网联机隧道多人模式。

## हिन्दी (HI)
- **STORM SWITCH 20.0.0:** डिफ़ॉल्ट `Bilinear` स्केलिंग फ़िल्टर (वैकल्पिक `Nearest Neighbor`, `AMD FSR 3.1` Ultra Quality 80% आदि के साथ), डिफ़ॉल्ट `VSync FIFO` और अनकम्प्रेस्ड ASTC डिकोडिंग, Vulkan / Switch 2 स्थिरता सुधार और लोकल, LAN, इंटरनेट व इंटरनेट-द्वारा-लोकल मल्टीप्लेयर।
