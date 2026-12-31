# STORM SWITCH 21.0.0

> 💡 **Релиз 21.0.0** - *Крупный переход на интерфейс STORM PRISM 5.0.0, новая иконка PBR 3D (16/16), 8 наборов иконок, масштабная стабилизация STORM CORE, STORM COMPILER (NCE и JIT), Vulkan и безопасности, а также все улучшения 20.18.0.*

---

### 🚀 Ключевые изменения и улучшения
- 🌟 **Новый интерфейс STORM PRISM 5.0.0 на ПК, Android и в установщике**: внедрена единая система оформления с точечной оптической сеткой 22px/22dp, темой `STORM MIDNIGHT` по умолчанию, живым предпросмотром тем и шрифтов при наведении, строгим LIFO-стеком закрытия модальных окон по `Esc`, переносом бейджа `STORM PRISM` исключительно в настройки, чистым отображением версии справа от названия и унифицированными радиусами (`<= 6px/6dp` у элементов управления, `<= 8px/8dp` у карточек и окон).
- 🌟 **Новая фирменная иконка приложения (PBR Miniature 3D, 16/16)**: полностью переработана иконка STORM SWITCH в едином стиле экосистемы STORM SOFT (`pbr_miniature_3d`, чистый RGBA-вырез без ореолов, 7-слойный `.ico`, PNG 512px/1024px, адаптивные и круглые иконки Android для всех плотностей dpi и инсталлятор).
- 🌟 **8 наборов иконок STORM PRISM**: расширена поддержка с 5 до 8 динамических наборов (`StormPrismIcons`) на ПК и Android с проверкой контраста WCAG AA для светлых и тёмных тем и мгновенным переключением без перезапуска.
- 🌟 **Стабилизация ядра, аудио, памяти и Vulkan**: устранены зависание при преждевременном EOF в `NCZVirtualFile`, гонки потоков и потенциальный UAF в `SDLSink`, рассинхронизация кольцевого буфера в `audio_buffers.h`, перезапись флага `any_new` в `KMemoryManager`, ослабленный порядок памяти `host_perm` на ARM64 NCE, гонка асинхронной записи/чтения `PipelineCache`, UAF при вытеснении `GplStageLibraryCache` (плюс ограничение `vi_cache`/`fo_cache` до 2048) и цикл пересоздания свёрнутого swapchain `0x0`.
- 🌟 **Оптимизация под Android с 4 ГБ ОЗУ и LMKD**: введены жёсткие лимиты кэша `NCZVirtualFile` (24 блока / 48 МиБ) и отключение буфера RAM-снимков сохранений на устройствах `<= 4.5 GiB`, а также защита кэша кода Tier-2.
- 🌟 **Исправление вылетов и ускорение STORM COMPILER (NCE и JIT)**: включены все доработки `20.18.0` - исправление гонки/UAF в `NCZVirtualFile`, адаптивная арена `HostMemory` на 39-битных ядрах ARM64, пакетная перекомпиляция batch-8 в `TieredRecompiler` с защитой от ABA/потерянного пробуждения, автоматическое применение `StormTier2Compiler::OptimizePage64` (с поддержкой Switch 2 `preserve_pauth`), 16-слотовый кэш страниц в `ArmDynarmic32` и zero-trap обработчики `CTR_EL0`/`DCZID_EL0`/`MIDR_EL1`.
- 🌟 **Автоопределение Switch 1 и Switch 2 и обновлённый футер ПК**: приоритет родительских папок над общими `0400...` TitleID со стилизованным диалогом выбора для неоднозначных путей; увеличена высота нижней панели ПК (`QStatusBar` 50px, `StatusBarGroup` 38px, отступы 6px без обрезки кнопок).

<details>

<summary><b>📋 Полный список изменений (нажмите, чтобы развернуть)</b></summary>

- 🔹 **Безопасность и надёжность (AppSec)**: строгий фильтр версии `^[0-9A-Za-z._-]+$` и защита от `..` в `update_dialog.cpp`; санитизация имён, проверка `canonicalFile` и запрет переименования корня в `DocumentProvider.kt`; безопасное копирование файлов в `FileUtil.kt`; удаление `Uri.fromFile` в `APKInstaller.kt`; фоновая установка ключей с проверками путей в `InstallableActions.kt`; расширенная очистка секретов (Bearer, PIN, UNC, `D:/`) и выравнивание имени лога `storm_switch.txt` в `BugBundleExporter`; корректный выход `return;` вместо `std::exit(-1)` в `migration_worker.cpp`.
- 🔹 **Ядро, тайминг и память**: блокировка `basic_lock` вокруг `wait_set` в `core_timing.cpp`; освобождение `ClearBackingRegion` за пределами `m_pool_locks` в `KMemoryManager`; условные пробуждения `CoreTiming` и `memory_order_acquire` в `KScheduler`; исправление маски `STP/STNP` (`0x3A400000U`) в `arm_nce.cpp`.
- 🔹 **Интерфейс Android и локализация**: исправлен список языков (удалены устаревшие переопределения `appLanguageNames`/`staticThemeNames` в 11 локалях), обновлены все 20 `strings.xml` для 8 наборов иконок `StormPrismIcons`, исправлен радиус карточки `fragment_about.xml` (`8dp`), переведена заставка `postSplashScreenTheme` на `STORM MIDNIGHT`, переработаны боковая панель постобработки, альбомные настройки и `dialog_log_viewer.xml`.
- 🔹 **Интерфейс ПК и установщик StormInstaller**: вынесен `StormPrismBadge` в заголовок настроек, добавлено живое превью `QComboBox::highlighted` и `StormModalStack` (LIFO `Esc`), перерисовка оптической сетки 22px в `StormInstaller` (`STORM PRISM 5.0.0`, тема по умолчанию `STORM MIDNIGHT`), заголовки таблиц в Sentence case (закон 81) и обновлённый `LogViewerDialog`.
- 🔹 **Экономия энергии и плавность**: событийный мониторинг питания Android (0 Гц опроса UI-потока), отключение холостой подпитки GPU при простое `>= 2 с` на хэндхелдах, EcoQoS для низкоприоритетных потоков Windows и безопасный откат при ошибке обновления.
- 🔹 **Проверка STORM TEAM 13**: независимые верификаторы Core/Vulkan (`PASS`), AppSec/Reliability (`PASS`), STORM PRISM 5.0.0 UI/UX (`PASS`) и 16/16 арт-критик иконки (`16/16 PASS`), 111/111 закрытых пунктов в реестре аудита `storm_audit_ledger.json`.

</details>

<details>

<summary><b>🌐 English Changelog (click to expand)</b></summary>

- 🔸 **STORM PRISM 5.0.0 Migration**: unified Desktop, Android, and StormInstaller with the `22px`/`22dp` optical dot-grid backdrop, `STORM MIDNIGHT` default theme, live hover preview (`QComboBox::highlighted`), strict LIFO `Esc` modal stack (`StormModalStack`), Settings-only `STORM PRISM` badge, clean semver right of title, and normalized radii (`<= 6px/6dp` controls, `<= 8px/8dp` cards/dialogs).
- 🔸 **New PBR Miniature 3D App Icon (16/16)**: replaced repository, Desktop 7-layer `.ico`/`.png`, Android adaptive/round/legacy mipmaps, and StormInstaller icons with a Nano Banana PBR 3D emblem verified `16/16 PASS` with a clean RGBA cutout.
- 🔸 **8 Dynamic StormPrismIcons Packs**: expanded from 5 to 8 packs across Desktop and Android with WCAG AA light-theme contrast (`kDayIconMap`) and instant live switching.
- 🔸 **Core, Audio, Memory, Timing and Vulkan Fixes**: fixed premature-EOF hang in `NCZVirtualFile::AdvanceSolidStream`, `SDLSink` `sink_streams` mutex/UAF safety, `audio_buffers.h` ring-wrap consistency, `KMemoryManager` `any_new |= ...`, ARM64 NCE `host_perm` release/acquire ordering, `CoreTiming` `wait_set` lock, `PipelineCache` async write/load coalescing and `DrainPath`, `GplStageLibraryCache` eviction `retire_tick` stamping and 2048 LRU caps for `vi_cache`/`fo_cache`, and `0x0` swapchain recreate bailout.
- 🔸 **Low-RAM 4 GB Android Hardening**: capped `NCZVirtualFile` per-file cache (`24` blocks / `48 MiB`) and disabled uncompressed `save_state` RAM snapshots on `<= 4.5 GiB` devices.
- 🔸 **AppSec and Reliability**: strict version allowlist and `..` rejection in `update_dialog.cpp`, `DocumentProvider.kt` canonical boundary and root-rename guard, `FileUtil.kt` safe names, `APKInstaller.kt` `Uri.fromFile` removal, background canonical-checked key installs in `InstallableActions.kt`, extended secret redaction and `storm_switch.txt` alignment in `BugBundleExporter`, and clean return in `migration_worker.cpp`.
- 🔸 **Includes All 20.18.0 Upgrades**: NSZ/NCZ race/UAF fixes, ARM64 `HostMemory` fallback, `TieredRecompiler` batch-8 and ABA/shutdown fixes, `StormTier2Compiler::OptimizePage64` with Switch 2 `preserve_pauth`, `ArmDynarmic32` 16-slot epoch cache, zero-trap `CTR_EL0`/`DCZID_EL0`/`MIDR_EL1`, `arm_nce.cpp` `STP/STNP` mask fix (`0x3A400000U`), Switch 1 vs Switch 2 folder detection with picker, Android language-picker fix, `50px` non-clipped Desktop footer, landscape PostFX/Log Viewer, EcoQoS, and event-driven battery monitoring.

</details>

<details>

<summary><b>📦 Файлы и вложения к релизу (нажмите, чтобы развернуть)</b></summary>

- 📁 **Прикреплённые файлы**: Исполняемые файлы, инсталлятор, архивы Windows и три APK (Mainline, Legacy, SDK27) доступны в секции **Assets** ниже.
- 🛡️ **Контроль целостности**: Все бинарные файлы собраны из официального исходного кода, подписаны и проверены перед публикацией (`SHA256SUMS.txt`).
- 💻 **Установка**: Скачайте соответствующий архив, инсталлятор или APK из списка Assets и следуйте стандартным инструкциям.

</details>
