<p align="center"><img src="logo.png" width="220" alt="STORM SWITCH Logo" /></p>
<h1 align="center">STORM SWITCH</h1>
<img src="https://img.shields.io/badge/Platform-Windows%20x64%20%7C%20Android%20ARM64-0EA5E9" alt="Platform" />
<img src="https://img.shields.io/badge/Core-Eden%20%2F%20Dynarmic%20%2B%20NCE-10B981" alt="Core" />
<img src="https://img.shields.io/badge/Android-Kotlin%20%2B%20Java%20%2B%20NDK-7F52FF" alt="Android" />
<img src="https://img.shields.io/badge/Desktop-C%2B%2B20%20%2B%20Qt-512BD4" alt="Desktop" />
<img src="https://img.shields.io/badge/Graphics-Vulkan%20GPL%20%7C%20Turnip%20%7C%20FSR-F59E0B" alt="Graphics" />

> Бесплатный открытый мультиплатформенный эмулятор **Nintendo Switch** и **Nintendo Switch 2** для Windows PC и Android с 4-компонентным Vulkan GPL, NCE и Dynarmic JIT, архитектурой Tegra T239 (Ampere), потоковыми архивами `NSZ / NCZ / XCZ`, объемным 3D-превью геймпадов, режимом камеры **WASD и мышь** и базой автопрофилей GameFix Database.

**GitHub:** [ReiKatari/STORM_SWITCH](https://github.com/ReiKatari/STORM_SWITCH) | **Релизы:** [GitHub Releases](https://github.com/ReiKatari/STORM_SWITCH/releases/latest) | **STORM GAMES WORLD:** [Страница проекта](https://stormgamesworld.ru/programs?repo=STORM_SWITCH) | **Конфиденциальность:** [PRIVACY_POLICY.md](PRIVACY_POLICY.md) | **Лицензии:** [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md)

## **О проекте**

**STORM SWITCH** - высокопроизводительный мультиплатформенный эмулятор гибридных игровых консолей **Nintendo Switch** и **Nintendo Switch 2** для **Windows PC** и **Android**. Проект ориентирован на максимальную скорость компиляции JIT и NCE, стабильность конвейера Vulkan на настольных и мобильных видеочипах, потоковую поддержку сжатых игровых контейнеров (`NSZ / NCZ / XCZ` на лету), контейнеры нового поколения (`.nup`), архитектуру Tegra T239 (Ampere), сетевые сервисы NPLN, облачную синхронизацию сохранений **STORM SAVE SYNC**, расширенную базу автопрофилей **GameFix Database** (более 355 профилей), реалистичный 3D-рендерер контроллеров с 26 официальными изданиями Nintendo и дизайн-систему **STORM AURORA FLUID**.

**Базовый эмулятор и форки:** **STORM SWITCH** является форком эмулятора **Eden**, основанного на проектах **Citron** и **Yuzu**, и объединяет открытые наработки **Sudachi**, **Ryujinx**, **Ryubing**, **Lemon-Project**, **Skyline / Strato**, а также исследовательских проектов архитектуры следующего поколения **Eglantine**, **Orchid**, **BananaNative**, **Lichii**, **playDB-CNT**, **Pound** и **Oboromi**.

## **Технологический стек**

- **Языки программирования**: C++20, C, Kotlin, Java, CMake
- **Графический стек**: Vulkan (Desktop и Mobile), 4-компонентный `VK_EXT_graphics_pipeline_library` (GPL) с быстрой линковкой и фоновой LTO, Qualcomm Adreno Turnip и Freedreno Extensions, ARM Mali / PanVK / `malisx2`, Samsung Xclipse, SPIRV-Cross, Sirit, Shader Recompiler, AMD FidelityFX (`FSR` / `CAS`), Qualcomm `SGSR`, 19 фильтров масштабирования (включая `MMPX`, `OmniScale HQ`, `ScaleForce`, `Lanczos 3`, `Area`, `Bicubic`, `Gaussian`, `B-Spline`, `Mitchell`, `Spline-1`, `Zero-Tangent`), 74 шейдера RetroArch, транслятор микрокода Ampere SM 8.7 и эмуляция Tensor Core (`HMMA`)
- **Архитектура Switch 2**: Tegra T239 HLE/LLE, изоляция очередей `nvhost_tsg_gpu` VEID, синхронизация снапшотов GPFIFO, асинхронная разреженная загрузка текстур, ленивое выделение GPU-областей, системный сервис шрифтов Switch 2 (`pl:u`) и декодер `hwacod` Opus
- **Компиляция кода и ЦП**: Dynarmic (ARM64/ARM32 JIT), Native Code Execution (NCE) для Android ARM64 с детерминированным резервированием 39-битного VA (`/proc/self/maps`) и эмуляцией `FEAT_PAuth`, поддержка BTI, диспетчеризация P-ядер гибридных процессоров Windows
- **Память и виртуализация**: Разреженное адресное пространство VMM (4 / 6 / 8 / 10 / 12 GiB), активная сборка мусора VRAM на Android и защита от переполнения системной памяти при загрузке сцен Unity
- **Аудио**: Cubeb, **SDL3 Audio**, OpenSL ES / Oboe / AAudio, `libopus`
- **Ввод и контроллеры**: **SDL3**, Win32 Raw Input, изолированный режим камеры **WASD и мышь** с полным отключением захвата курсора при выключенной мыши, троттлинг вибрации Bluetooth-контроллеров на Android, объемный 3D-движок предпросмотра контроллеров (Z-buffer + PBR + анимации кнопок, крестовины, стиков, курков, HD Rumble и 26 официальных изданий)
- **Декомпрессия и форматы**: `.nup`, Zstandard (`NSZ / NCZ / XCZ` на лету с кольцевым LRU-кэшем), `hactool`, LZ4, 7-Zip (`sevenzipjbinding-4android`), `QuaZip`
- **Мультимедиа и видео**: `FFmpeg`, `libdav1d`, 10-bit HDR и аппаратный Android `AMediaCodec` AV1
- **Сеть и экосистема**: Локальный мультиплеер, протокол NPLN (`playDB-CNT`), **STORM GAMES WORLD**, **STORM SAVE SYNC**, **GameBanana Mods**, **TitleDB**, **AmiiboAPI**
- **Пользовательский интерфейс**: Qt 6 (Windows), Material / Native Android UI (Android), **StormInstaller** (.NET 10, эталон `STORM CONNECT`), дизайн-система **STORM AURORA FLUID**

## **Поддерживаемые платформы и форматы**

| Параметр | Значение |
| --- | --- |
| **Операционные системы** | Windows 10 x64, Windows 11 x64, Android ARM64-v8a (Snapdragon, MediaTek Dimensity, Exynos, Tensor) |
| **Поддерживаемые консоли** | Nintendo Switch, Nintendo Switch 2 (Horizon OS / NX2) |
| **Игровые форматы** | `NUP`, `NSP`, `NSZ`, `XCI`, `XCZ`, `NRO`, `NSO` |
| **Совместимая экосистема** | Eden, Citron, Sudachi, Yuzu, Suyu, Torzu, Lemon-Project, Ryujinx |
| **Системные файлы** | Пользовательские `prod.keys` и прошивка (Firmware), устанавливаются отдельно |

### Релизные пакеты

| Платформа | Файл | Описание |
| --- | --- | --- |
| **Windows x64 (установщик)** | `STORM_SWITCH_<версия>_Setup.exe` | Подписанный автономный установщик (стандартный или портативный режим, эталон `STORM CONNECT`) |
| **Windows 11 x64 (портативная)** | `STORM_SWITCH_<версия>_Windows11.zip` | Портативный архив (`STORM_SWITCH.exe`, встроенные MSVC CRT) |
| **Windows 10 x64 (портативная)** | `STORM_SWITCH_<версия>_Windows10.zip` | Портативный архив для Windows 10 x64 |
| **Windows x64 AVX2 (опционально)** | `STORM_SWITCH_<версия>_Windows_AVX2.zip` | Портативная оптимизированная сборка `x86-64-v3` (AVX2) |
| **Android (основной APK)** | `STORM_SWITCH_<версия>.apk` | Современные устройства ARM64 (Qualcomm Adreno / Turnip) |
| **Android (Legacy APK)** | `STORM_SWITCH_<версия>_LEGACY.apk` | Расширенная совместимость для ARM Mali, PowerVR, Xclipse и ранних Adreno |
| **Android (SDK 27 APK)** | `STORM_SWITCH_<версия>_SDK27.apk` | Максимальная совместимость для предыдущих поколений Android |

## **Ключевые возможности**

- **Реалистичное 3D-превью геймпадов**: Полноценный объемный Z-buffer + PBR-рендерер с реалистичной толщиной корпуса, эргономичными рукоятками, полупрозрачными корпусами (внутренняя плата, аккумулятор и вибромоторы), анимациями нажатия всех кнопок, наклона крестовины, 3D-отклонения стиков и кликов `L3/R3`, хода аналоговых триггеров, кнопок `C / GL / GR` (Switch 2), живой вибрации HD Rumble и 26 официальных изданий Nintendo.
- **Профессиональное управление WASD и мышь**: Единый селектор режима мыши в `Настройки - Управление - Продвинутые` (`Выключено`, `Игровая камера (WASD + Мышь)`, `USB HID мышь`, `Мышь Joy-Con 2`, `Виртуальный сенсорный курсор`). При отключенной мыши курсор никогда не захватывается и не скрывается; в режиме игровой камеры движение выполняется через `WASD`, обзор камерой - через плавный Raw Input мыши с освобождением по `Esc` или `Ctrl+F9`.
- **Потоковый запуск сжатых архивов (`NSZ / NCZ / XCZ`)**: Запуск базовых игр, обновлений и DLC на лету без предварительной распаковки на диск с кольцевым LRU-кэшем Zstandard.
- **База автопрофилей `GameFix Database` (355+ профилей)**: Автоматическая настройка точности GPU/CPU, синхронных и асинхронных шейдеров, `Reactive Flushing`, `GPU Fence`, драйверных флагов Turnip `drirc`, сборки мусора VRAM и декодера NVDEC (включая профили для *Souldiers*, *Prince of Persia: The Lost Crown*, *Fire Emblem: Fortune's Weave*, *Xenoblade Chronicles*, *Tears of the Kingdom*, *Breath of the Wild* и других).
- **Мобильная стабильность Vulkan и Bluetooth-геймпадов**: Защита запросов окклюзии и барьеров `WaitForIdle` на драйверах Qualcomm, ARM Mali и Mesa Turnip, активная сборка мусора VRAM на Android и троттлинг вибрации для предотвращения сбоев Bluetooth HID и перезагрузок устройства.
- **Быстрые сохранения `Zstd`, единственный экземпляр и единый центр модификаций**: Мгновенные сохранения, гарантированный возврат окна из трея или панели задач при повторном запуске, закрытие по кнопке `[X]` без ухода в трей, встроенные модули **STORM GAMES WORLD**, **STORM SAVE SYNC**, менеджер читов, менеджер Amiibo и 74 шейдера RetroArch.

## **Установка и горячие клавиши**

### Быстрый старт
1. Перейдите в раздел **Releases** репозитория GitHub или на страницу проекта в каталоге **STORM GAMES WORLD**.
2. **Для Windows**: скачайте установщик `STORM_SWITCH_<версия>_Setup.exe` либо портативный архив `STORM_SWITCH_<версия>_Windows11.zip` или `STORM_SWITCH_<версия>_Windows10.zip`, распакуйте в удобную папку и запустите `STORM_SWITCH.exe`.
3. **Для Android**: установите подходящий подписанный APK: `STORM_SWITCH_<версия>.apk`, `STORM_SWITCH_<версия>_LEGACY.apk` или `STORM_SWITCH_<версия>_SDK27.apk` (поддерживается бесшовное обновление по схеме APK Signature Scheme V1+V2+V3).
4. Укажите папку с играми, установите пользовательские ключи (`prod.keys`) и прошивку (Firmware) в меню настроек эмулятора.

### Горячие клавиши (Windows)
- **`F5`** - быстрое сохранение (Quick Save)
- **`F8`** - быстрая загрузка (Quick Load)
- **`F10`** - внутриигровая боковая панель настроек и телеметрии
- **`F11`** - переключение полноэкранного режима
- **`Ctrl+F9`** - переключение захвата камеры мышью (`WASD + Мышь`)
- **`Esc`** - освобождение захвата мыши или выход из полноэкранного режима

## **Сборка из исходного кода**

### Требования
- **Windows x64**: Visual Studio 2022 / Insiders (MSVC), CMake `3.22+`, Ninja, Qt 6, Vulkan SDK, .NET 10 SDK (для **StormInstaller**)
- **Android**: JDK 21 (`JAVA_HOME`), Android SDK (`ANDROID_HOME`), NDK, CMake, Ninja, Gradle

### Команды сборки
```bash
git clone https://github.com/ReiKatari/STORM_SWITCH.git
cd STORM_SWITCH

# 1. Сборка клиента Windows x64 (низконагруженная сборка, build_ninja)
build_storm.bat

# 2. Сборка Android APK (mainline, legacy, sdk27, низконагруженная сборка)
build_android.bat
```

## **Благодарности**

Проект **STORM SWITCH** создан благодаря многолетнему труду, открытым исследованиям и инженерному мастерству разработчиков мирового сообщества эмуляции и свободного программного обеспечения. Выражаем глубокую признательность всем авторам, командам и участникам:

### 1. Базовые эмуляторы и фундамент архитектуры
- **Команда Eden Emulator (Camille LaVey, Crueter и все контрибьюторы Eden)** - за открытую кодовую базу, независимое развитие ядра, продвинутые оптимизации компилятора, графического стека и системных сервисов.
- **Команда Yuzu и Citra (Bunnei, Lioncache, Subv, BreadFish64, Blinkhawk, Morph, Rodrigo, MerryMage, byte[], FearlessTobi, ogniK, german77, toastUnlimited и контрибьюторы)** - за создание фундаментальной открытой архитектуры эмуляции Nintendo Switch и Nintendo 3DS.
- **Команда Ryujinx и Ryubing (gdkchan, Ac_K, Mary, riperiperi, Thog, LotP1, GreemDev и контрибьюторы)** - за эталонную точность эмуляции, исследования Horizon OS, системных сервисов HLE, аудиоподсистемы и GPU Maxwell.
- **jarrodnorwell и проект Sudachi** - за ключевые исправления совместимости современных игр, системных апплетов, сервисов HLE и актуальных ревизий прошивок.
- **Команда Citron Emulator (zephyron, BignBooty, EmuGamer)** - за развитие мобильной и настольной платформ, улучшение диспетчеризации шейдеров и стабильности на Android.
- **Ghael-V и команда Lemon-Project** - за исследования потоковой декомпрессии `NSZ` и `XCZ`, барьеров синхронизации Vulkan и разреженных быстрых сохранений.
- **Команды Suyu, Torzu, Uzuy и Sumi** - за сохранение, аудит и развитие независимых открытых ветвей эмуляции в сообществе.

### 2. Исследования архитектуры Nintendo Switch 2 и Next-Gen проектов
- **Команда Eglantine** - за пионерские исследования низкоуровневых механизмов, системных вызовов и архитектурных принципов консоли нового поколения.
- **MythosOfs и проект Orchid** - за глубокие изыскания в области архитектуры Tegra T239 (Ampere), трансляции шейдерного микрокода, HLE-сервисов и графических интерфейсов следующего поколения.
- **zortos293 и проект Lichii** - за исследования структур ядра, сервиса системных шрифтов `pl:u`, метаданных NACP и формата контейнеров `.nup`.
- **moceure (BananaNative и eden-nx2-android)** - за адаптацию Native Code Execution (NCE), виртуальной памяти и мобильной эмуляции архитектуры NX2 на Android.
- **sikoGD и проект playDB-CNT** - за разработку инфраструктуры сетевого протокола NPLN и stand-in серверов локального мультиплеера.
- **Команда Pound (pound-emu)** - за открытые исследования алгоритмов графического конвейера, активных областей DLSS и тайловой памяти нового поколения.
- **0xNikilite и проект Oboromi** - за вклад в реверс-инжиниринг и анализ подсистем операционной системы NX2.

### 3. Графические драйверы, компиляторы ЦП, шейдеры и низкоуровневое ядро
- **Rob Clark, Danylo Piliaiev, Connor Abbott, Samuel Iglesias Gonsálvez и разработчики Mesa 3D, Turnip и Freedreno** - за открытый мобильный драйвер Vulkan под графические процессоры Qualcomm Adreno.
- **Alyssa Rosenzweig, Boris Brezillon, Erik Faye-Lund, команда Collabora и разработчики PanVK и Panfrost** - за открытые драйверы и компиляторы шейдеров для графических архитектур ARM Mali (Bifrost, Valhall, Immortals).
- **bylaws (Billy Laws)** - за библиотеки `libadrenotools` и `liblinkernsbypass`, открывшие динамическую загрузку пользовательских GPU-драйверов на Android без прав суперпользователя.
- **K11MCH1, MrPurple666, Weab-chan, whitebelyash и мейнтейнеры сборок Turnip и Qualcomm** - за регулярную сборку, патчинг, профилирование и тестирование мобильных видеодрайверов.
- **MerryMage (merryhime) и контрибьюторы Dynarmic** - за высокоскоростной динамический JIT-компилятор архитектур ARM64 и ARM32.
- **Команда Skyline и Strato (Mark, Billy Laws, Lynx и контрибьюторы)** - за наработки по прямому исполнению гостевого кода ARM64 NCE (Native Code Execution) на Android.
- **Mitsunari Shigeo (herumi / xbyak), авторы Oak (oaknut), Biscuit (lioncash) и Lagoon (loongson-community)** - за генераторы машинного кода и ассемблеры архитектур `x86_64`, `AArch64`, `RISC-V` и `LoongArch`.
- **Команды `Atmosphère` и `Switchbrew` (SciresM, TuxSH, fincs, hexkyz, mtheall)** - за фундаментальную документацию аппаратной платформы, спецификации ядра Mesosphere, криптографии NCA и инструментарий `hactool` и `libnx`.
- **Авторы алгоритмов постобработки и масштабирования**: **Qualcomm (`SGSR`)**, **Morgan McGuire и Mara (`MMPX`)**, **Lior Halphon (`OmniScale HQ`)**, **TellowKrinkle (`ScaleForce`)**, **Jorge Jimenez (`SMAA`)**, **Timothy Lottes (`FXAA`)**, **команда `CRT-Royale`** и **Libretro / RetroArch** за открытую коллекцию из 74 шейдеров.

### 4. Форматы данных, мультимедиа, архивы и системные библиотеки
- **nicoboss и контрибьюторы проекта NSZ** - за спецификацию и алгоритмы потоково-совместимого сжатия игровых контейнеров `NSZ / NCZ / XCZ`.
- **Yann Collet и команды Zstandard (Meta) и LZ4** - за сверхбыстрые алгоритмы сжатия и декомпрессии данных в реальном времени.
- **Igor Pavlov (`7-Zip`), разработчики `sevenzipjbinding-4android`, `Apache Commons Compress`, Lasse Collin (`XZ for Java` / Tukaani), `QuaZip` (stachenov) и архитектура `STORM ARCHIVATOR`** - за универсальную поддержку архивов (`ZIP / 7Z / RAR4 / RAR5 / TAR`) и безопасную распаковку на ПК и Android.
- **Команда Khronos Group** - за спецификации Vulkan, байткод SPIR-V, `Vulkan-Headers`, `glslang` и `SPIRV-Cross`.
- **Команда AMD GPUOpen (FidelityFX и Vulkan Memory Allocator)** - за технологии `FidelityFX Super Resolution (FSR)` / `CAS` и библиотеку управления видеопамятью `VMA`.
- **Команда Sirit (Rodrigo и контрибьюторы), MoltenVK, RenderDoc, Feral Interactive GameMode, `glad`, `stb` и `LLVM Demangle`** - за генерацию SPIR-V, совместимость с macOS, профилирование, интеграцию игрового режима и графическую инфраструктуру.
- **The Qt Company, Microsoft (.NET Runtime и Windows Forms), Google (`AndroidX`, `Material Components`, `ML Kit` OCR и `Google Fonts`), JetBrains (`Kotlin`)** - за кроссплатформенные UI-фреймворки, установщик, распознавание текста и шрифтовую подсистему.
- **Sam Lantinga и команда Simple DirectMedia Layer (`SDL3`), Mozilla (`Cubeb`), Google `Oboe` и `OpenAL`** - за кроссплатформенный стек ввода геймпадов, датчиков движения, вибрации HD Rumble и вывода аудио с минимальной задержкой.
- **Команды `FFmpeg`, VideoLAN (`dav1d`) и Xiph (`Opus`)** - за высокопроизводительное декодирование видеопотоков (`H.264 / VP9 / AV1`) и многоканального звука.
- **Авторы и мейнтейнеры библиотек**: `Boost`, `fmt` (Victor Zverovich), `nlohmann/json`, `OpenSSL`, `MbedTLS`, `libusb`, `enet`, `unordered_dense` (martinus), `frozen` (serge-sans-paille), `cpp-httplib` (yhirose), `cpp-jwt` (arun11299), `SimpleIni` (brofield), `Catch2`, `OkHttp` (Square), `Coil`, `Jackson`, `kotlinx.serialization`, `CommonMark` и `java-string-similarity` (debatty).

### 5. Модификации, базы метаданных, читы и сообщество
- **Платформа GameBanana и авторы модификаций сообщества** - за открытый API и крупнейший каталог пользовательских модов, графических улучшений и локализаций.
- **blawar и контрибьюторы TitleDB, а также N3evin и проект AmiiboAPI** - за открытые базы идентификаторов игр, обложек, обновлений и метаданных фигурок Amiibo.
- **Мейнтейнеры баз читов и технических патчей**: **HamletDuFromage**, **ibnux**, **tomvita**, **bad1dea**, **MCMi460**, **WerWolv (`EdiZon`)**, **ChanseyIsTheBest**, **StevensND**, **Fl4sh**, **KeatonTheBot** и **boy181** - за развитие коллекций читов, патчей 60 FPS, Dynamic FPS и Ultrawide.
- **Участники сообщества, авторы баг-репортов и тестировщики с 4PDA, GitHub, Discord и профильных форумов** - за тестирование сотен игр на ПК и смартфонах, подробные отчеты, логи и обратную связь.
