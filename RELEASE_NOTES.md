# STORM SWITCH 20.6.0
## Русский (RU)
- **Исправлен каталог STORM GAMES WORLD (дубли и неверные сборки):** добавлен нормализатор имён файлов и дедупликатор вариантов по формату и составному ключу на ПК и Android (`49 Keys` 6 -> 2, `Mario Tennis Fever` 2 -> 1, `Ocarina of Time` 2 -> 1), исправлен расчёт номера сборки (используется `codeName`/`fileName` из облака, убрано умножение `minor * 655360`, дававшее `2621440` для DK Bananza и `0` для 49 Keys), добавлена версионная схема кэша v2 с автоочисткой устаревших/повреждённых файлов и unit-тесты `verify_sgw_catalog_dedup.py`.
- **Исправлено окно критического сбоя при каждом запуске и гонка `nvoglv64.dll+0xe3b390`:** добавлен `Scheduler::Shutdown()` с гарантированной остановкой и `join()` потока `VulkanWorker` до `vkDeviceWaitIdle()` и разрушения кэшей; в `GpuSplit::BackLoop` добавлена проверка `stop_token`; `StormCrashHandler` использует абсолютный Unicode-путь; `Breakpad::PruneDumpDirectory` больше не удаляет `.last_shown`/`.session_active`; после показа `CrashReportDialog` живой `crash_report.txt` архивируется в `acknowledged/` и помечаются все директории.
- **Оптимизации AAA-движков и игровых профилей:** батчинг глобальных барьеров readback в `CommitAsyncFlushes`, повышенный порог сброса ASTC на дискретных GPU (`64` текстуры / `32 МиБ`), 12 последовательных опозданий для обхода `VK_GOOGLE_display_timing`, отложенное удаление `scaled_image` при DRS без `scheduler->Finish()`, устранена 3-кратная задержка GC текстур (`lru_cache.Touch`), пропуск полного `ClearBuffer` при полном перекрытии и удвоенный stream-leap на ПК, обрезка активных viewport/scissor, пропуск лишних `Protect` в `memory.cpp` и обновление профилей XC1/XC2/XC3/XCX, It Takes Two, AC Rebel, Inazuma Eleven: Victory Road и Diablo III.
- **8X Ultra-HD, TBDR Android и Switch 2:** устранены `uint32_t`-переполнения в расчётах слоёв и копирований, добавлен учёт `maxViewportDimensions` в `CanScaleExtent`/`GetMaxScaledExtent` с безопасным откатом к 1X при превышении лимитов GPU/VRAM, исправлен сдвиг `down_shift=2`, добавлена компенсация `mipLodBias` при масштабировании, авто-даунскейл холодных RT при OOM, 5X-8X на Android, 32-bpp промежуточный буфер `SGSR` на TBDR и потолок адресов `TICEntry` `1ULL << 42`.
- **Deep Tech и новые функции HUD:** включено `VK_EXT_swapchain_colorspace` для реального HDR10, расширен stack fast-path Sync2 до 32 барьеров, добавлен IR-проход `RedundantBarrierPass`, потокобезопасная телеметрия `PerfBottleneck` (`CPU`/`GPU`/`SHD`/`RBK`/`VRAM`), определитель движка `game_engine_detector.h`, горячая перезагрузка индекса HD-текстур `CustomTexturePackIndex` и отображение узкого места на ПК и Android.

## English (EN)
- **STORM GAMES WORLD Catalog Duplicates and Wrong Builds Fixed:** added canonical filename stem normalization, per-format variant deduplication, and global deduplication across Desktop and Android (`49 Keys` 6 -> 2, `Mario Tennis Fever` 2 -> 1, `Ocarina of Time` 2 -> 1); fixed build number resolution (`codeName`/`fileName` priority and `minor * 65536` instead of `minor * 655360`); added cache schema v2 auto-invalidation and `verify_sgw_catalog_dedup.py` unit tests.
- **Startup Crash Modal Loop and `nvoglv64.dll+0xe3b390` Fixed:** added `Scheduler::Shutdown()` to stop and join `VulkanWorker` before `vkDeviceWaitIdle()` and resource destruction; added `stop_token` check inside `GpuSplit::BackLoop`; switched `StormCrashHandler` to canonical Unicode paths; kept `.last_shown`/`.session_active` untouched in `Breakpad::PruneDumpDirectory`; archived displayed `crash_report.txt` into `acknowledged/` and stamped all candidate dirs.
- **AAA Engine Optimizations and Profiles:** hoisted global post-copy readback barriers in `CommitAsyncFlushes`, raised discrete GPU ASTC flush threshold (`64` / `32 MiB`), relaxed `VK_GOOGLE_display_timing` bypass to 12 consecutive late frames, added deferred DRS `scaled_image` retirement without `scheduler->Finish()`, fixed 3x texture GC latency, skipped redundant full `ClearBuffer` on full overlap, doubled desktop stream leap, trimmed active viewport/scissor uploads, skipped no-op `Protect` calls, and refreshed profiles for XC1/XC2/XC3/XCX, It Takes Two, AC Rebel, Inazuma Eleven: Victory Road, and Diablo III.
- **8X Ultra-HD, TBDR Android, and Switch 2:** eliminated `uint32_t` overflows in texture size/copy math, added `maxViewportDimensions` checks to `CanScaleExtent`/`GetMaxScaledExtent` with safe 1X fallback on GPU/VRAM limits, fixed `down_shift=2` scissor rounding, added bounded negative `mipLodBias` compensation, proactive OOM RT scale-down, 5X-8X choices on Android, 32-bpp `SGSR` intermediate on TBDR GPUs, and raised `TICEntry` GPU VA limit to `1ULL << 42`.
- **Deep Tech and Next-Gen HUD:** enabled `VK_EXT_swapchain_colorspace` for real HDR10, expanded Sync2 stack fast-path to 32 barriers, added IR `RedundantBarrierPass`, zero-alloc lock-free `PerfBottleneck` telemetry (`CPU`/`GPU`/`SHD`/`RBK`/`VRAM`), `game_engine_detector.h`, `CustomTexturePackIndex` hot-reload, and live bottleneck readouts on Desktop and Android.

## Español (ES)
- **Catálogo STORM GAMES WORLD:** deduplicación por formato y clave canónica en PC y Android (`49 Keys`, `Mario Tennis Fever`, `Ocarina of Time`), cálculo exacto de build (`minor * 65536`), caché v2 y pruebas unitarias.
- **Arranque y `nvoglv64.dll`:** añadido `Scheduler::Shutdown()` antes de `WaitIdle()`, archivado de `crash_report.txt` en `acknowledged/` y protección de `.last_shown`.
- **AAA, 8X, TBDR y Deep Tech:** barreras agrupadas en readback, retiro diferido de imágenes DRS, GC corregido, 5X-8X en Android, `SGSR` 32-bpp, `VK_EXT_swapchain_colorspace`, `RedundantBarrierPass`, HUD `PerfBottleneck` y recarga en caliente de texturas HD.

## Français (FR)
- **Catalogue STORM GAMES WORLD :** déduplication par format et clé canonique PC/Android, correction du numéro de build (`minor * 65536`), cache v2 et tests unitaires.
- **Démarrage et `nvoglv64.dll` :** `Scheduler::Shutdown()` avant `WaitIdle()`, archivage de `crash_report.txt` dans `acknowledged/` et préservation de `.last_shown`.
- **AAA, 8X, TBDR et Deep Tech :** barrières readback groupées, libération DRS différée, GC corrigé, 5X-8X Android, `SGSR` 32-bpp, `VK_EXT_swapchain_colorspace`, `RedundantBarrierPass`, HUD `PerfBottleneck` et rechargement à chaud des textures HD.

## Deutsch (DE)
- **STORM GAMES WORLD:** Format- und Schlüssel-Deduplizierung auf PC/Android, korrigierte Build-Berechnung (`minor * 65536`), Cache-Schema v2 und Unit-Tests.
- **Startdialog und `nvoglv64.dll`:** `Scheduler::Shutdown()` vor `WaitIdle()`, Archivierung von `crash_report.txt` in `acknowledged/` und Schutz von `.last_shown`.
- **AAA, 8X, TBDR und Deep Tech:** gebündelte Readback-Barrieren, verzögerte DRS-Freigabe, korrigierter GC, 5X-8X Android, 32-bpp `SGSR`, `VK_EXT_swapchain_colorspace`, `RedundantBarrierPass`, `PerfBottleneck`-HUD und HD-Textur-Hot-Reload.

## Italiano (IT)
- **Catalogo STORM GAMES WORLD:** deduplica per formato e chiave canonica su PC/Android, numero di build corretto (`minor * 65536`), cache v2 e unit test.
- **Avvio e `nvoglv64.dll`:** `Scheduler::Shutdown()` prima di `WaitIdle()`, archiviazione di `crash_report.txt` in `acknowledged/` e tutela di `.last_shown`.
- **AAA, 8X, TBDR e Deep Tech:** barriere readback raggruppate, rilascio DRS differito, GC corretto, 5X-8X Android, `SGSR` 32-bpp, `VK_EXT_swapchain_colorspace`, `RedundantBarrierPass`, HUD `PerfBottleneck` e hot-reload texture HD.

## Português (PT-BR)
- **Catálogo STORM GAMES WORLD:** deduplicação por formato e chave canônica no PC/Android, build corrigido (`minor * 65536`), cache v2 e testes unitários.
- **Inicialização e `nvoglv64.dll`:** `Scheduler::Shutdown()` antes de `WaitIdle()`, arquivamento de `crash_report.txt` em `acknowledged/` e proteção de `.last_shown`.
- **AAA, 8X, TBDR e Deep Tech:** barreiras readback agrupadas, descarte DRS adiado, GC corrigido, 5X-8X Android, `SGSR` 32-bpp, `VK_EXT_swapchain_colorspace`, `RedundantBarrierPass`, HUD `PerfBottleneck` e recarga de texturas HD.

## Bahasa Indonesia (ID)
- **Katalog STORM GAMES WORLD:** deduplikasi format dan kunci kanonis di PC/Android, perbaikan build (`minor * 65536`), cache v2, dan uji unit.
- **Dialog crash awal dan `nvoglv64.dll`:** `Scheduler::Shutdown()` sebelum `WaitIdle()`, arsip `crash_report.txt` ke `acknowledged/`, dan perlindungan `.last_shown`.
- **AAA, 8X, TBDR, dan Deep Tech:** barrier readback gabungan, pelepasan DRS tertunda, GC diperbaiki, 5X-8X Android, `SGSR` 32-bpp, `VK_EXT_swapchain_colorspace`, `RedundantBarrierPass`, HUD `PerfBottleneck`, dan hot-reload tekstur HD.

## 日本語 (JA)
- **STORM GAMES WORLD 修正:** PC/Android でフォーマット別と正規キーによる重複排除を実装し、ビルド番号計算 (`minor * 65536`) を修正、キャッシュ v2 と単体テストを追加しました。
- **起動時エラーと `nvoglv64.dll` 修正:** `WaitIdle()` 前に `Scheduler::Shutdown()` で `VulkanWorker` を停止・結合し、`crash_report.txt` を `acknowledged/` へ退避、`.last_shown` を保護しました。
- **AAA・8X・TBDR・Deep Tech:** readback バリア集約、DRS 画像の遅延破棄、GC 遅延修正、Android 5X-8X、TBDR 向け 32-bpp `SGSR`、`VK_EXT_swapchain_colorspace`、`RedundantBarrierPass`、`PerfBottleneck` HUD、HD テクスチャホットリロードを追加しました。

## 한국어 (KO)
- **STORM GAMES WORLD 수정:** PC/Android 형식별 및 정규 키 중복 제거, 빌드 번호 계산 수정(`minor * 65536`), 캐시 v2 및 단위 테스트를 추가했습니다.
- **시작 오류 및 `nvoglv64.dll` 수정:** `WaitIdle()` 전에 `Scheduler::Shutdown()`으로 `VulkanWorker`를 종료하고 `crash_report.txt`를 `acknowledged/`로 보관하며 `.last_shown`을 보호합니다.
- **AAA, 8X, TBDR, Deep Tech:** readback 배리어 통합, DRS 지연 해제, GC 수정, Android 5X-8X, TBDR 32-bpp `SGSR`, `VK_EXT_swapchain_colorspace`, `RedundantBarrierPass`, `PerfBottleneck` HUD, HD 텍스처 핫리로드를 추가했습니다.

## 简体中文 (ZH-Hans)
- **修复 STORM GAMES WORLD：** 在 PC 和 Android 上实现按格式与规范键去重，修复构建号计算 (`minor * 65536`)，新增 v2 缓存校验与单元测试。
- **修复启动崩溃弹窗与 `nvoglv64.dll`：** 在 `WaitIdle()` 前调用 `Scheduler::Shutdown()` 停止并回收 `VulkanWorker`，将已显示的 `crash_report.txt` 归档至 `acknowledged/` 并保护 `.last_shown`。
- **AAA、8X、TBDR 与 Deep Tech：** 合并 readback 屏障、延迟销毁 DRS 图像、修复纹理 GC 延迟、Android 新增 5X-8X、TBDR 32-bpp `SGSR`、启用 `VK_EXT_swapchain_colorspace`、新增 `RedundantBarrierPass`、`PerfBottleneck` 实时瓶颈 HUD 和高清纹理热重载。

## हिन्दी (HI)
- **STORM GAMES WORLD सुधार:** PC/Android पर प्रारूप और कैनोनिकल कुंजी से डुप्लीकेट हटाए गए, बिल्ड गणना (`minor * 65536`) ठीक की गई, कैश v2 और यूनिट टेस्ट जोड़े गए।
- **स्टार्टअप क्रैश डायलॉग और `nvoglv64.dll`:** `WaitIdle()` से पहले `Scheduler::Shutdown()`, `crash_report.txt` को `acknowledged/` में आर्काइव और `.last_shown` की सुरक्षा।
- **AAA, 8X, TBDR और Deep Tech:** बैच्ड readback बैरियर, डिफर्ड DRS रिलीज़, GC सुधार, Android पर 5X-8X, TBDR 32-bpp `SGSR`, `VK_EXT_swapchain_colorspace`, `RedundantBarrierPass`, `PerfBottleneck` HUD और HD टेक्सचर हॉट-रीलोड।
