<p align="center"><img src="logo.png" width="220" alt="STORM SWITCH Logo" /></p>
<h1 align="center">STORM SWITCH</h1>
<img src="https://img.shields.io/badge/Platform-Windows%20x64%20%7C%20Android%20ARM64-0EA5E9" alt="Platform" />
<img src="https://img.shields.io/badge/Core-Eden%20%2F%20Dynarmic%20%2B%20NCE-10B981" alt="Core" />
<img src="https://img.shields.io/badge/Android-Kotlin%20%2B%20Java%20%2B%20NDK-7F52FF" alt="Android" />
<img src="https://img.shields.io/badge/Desktop-C%2B%2B20%20%2B%20Qt-512BD4" alt="Desktop" />
<img src="https://img.shields.io/badge/Graphics-Vulkan%20GPL%20%7C%20Turnip%20%7C%20FSR-F59E0B" alt="Graphics" />
<img src="https://img.shields.io/badge/License-GPL--3.0-22C55E" alt="License" />

> 100% бесплатный открытый мультиплатформенный эмулятор **Nintendo Switch** и **Nintendo Switch 2** для Windows PC и Android с 4-компонентным Vulkan GPL, NCE / Dynarmic JIT, архитектурой Tegra T239 (Ampere), потоковыми архивами `NSZ / NCZ / XCZ` и базой автопрофилей GameFix Database.

**GitHub:** [ReiKatari/STORM_SWITCH](https://github.com/ReiKatari/STORM_SWITCH) | **Релизы:** [GitHub Releases](https://github.com/ReiKatari/STORM_SWITCH/releases/latest) | **STORM GAMES WORLD:** [Страница проекта](https://stormgamesworld.ru/programs?repo=STORM_SWITCH) | **Конфиденциальность:** [PRIVACY_POLICY.md](PRIVACY_POLICY.md) | **Лицензии:** [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md)

## **О проекте**

**STORM SWITCH** - высокопроизводительный мультиплатформенный эмулятор гибридных игровых консолей **Nintendo Switch** и **Nintendo Switch 2** для платформ **Windows PC** и **Android**. Проект ориентирован на максимальную производительность, оптимизацию компиляторов JIT и NCE, универсальную стабильность конвейера Vulkan на настольных и мобильных видеочипах, потоковую поддержку сжатых игровых контейнеров (`NSZ / NCZ / XCZ` на лету), нативную поддержку пакетов нового поколения (`.nup`), архитектуру Tegra T239 (Ampere), сетевые сервисы NPLN, облачную синхронизацию сохранений **STORM SAVE SYNC**, расширенную базу автопрофилей **GameFix Database** и фирменную визуальную систему **STORM AURORA FLUID**.

**Происхождение и форки:** **STORM SWITCH** является высокопроизводительным форком эмулятора **Eden**, объединяющим и развивающим инженерные наработки проектов **Yuzu**, **Citron**, **Sudachi**, **Ryujinx**, **Lemon-Project**, **Skyline / Strato**, а также исследовательских проектов архитектуры следующего поколения **Eglantine**, **Orchid**, **BananaNative**, **Lichii**, **playDB-CNT**, **Pound** и **Oboromi**.

## **Технологический стек**

- **Языки программирования**: C++20, C, Kotlin, Java, CMake
- **Графический стек**: Vulkan (Desktop и Mobile), 4-компонентный `VK_EXT_graphics_pipeline_library` (GPL) с быстрой линковкой и фоновой LTO, Qualcomm Adreno Turnip / Freedreno Extensions, ARM Mali / PanVK / `malisx2` и Samsung Xclipse Optimizations, SPIRV-Cross, Sirit, Shader Recompiler, AMD FidelityFX (FSR / CAS), DLSS Active Rectangles, скалярная декомпозиция невыровненных SSBO в SPIR-V, транслятор микрокода Ampere SM 8.7 и нативная эмуляция Tensor Core (HMMA)
- **Архитектура Switch 2**: Tegra T239 HLE/LLE, многоочередная изоляция `nvhost_tsg_gpu` VEID, синхронизация снапшотов GPFIFO, асинхронная разреженная загрузка текстур (`QueueAsyncSparseUpload`), ленивое выделение GPU-only областей (`BackSparseWrite`), сервис системных шрифтов Switch 2 Font Service (`pl:u`) и аппаратный декодер `hwacod` Opus
- **Компиляция кода и ЦП**: Dynarmic (ARM64/ARM32 JIT Recompiler), Native Code Execution (NCE) для Android ARM64 с детерминированным резервированием 39-битного VA (`/proc/self/maps`) и эмуляцией не-HINT инструкций ARMv8.3 `FEAT_PAuth` (`PACIA`/`AUTIA`/`RETAA`/`BLRAA`/`XPACI`), поддержка BTI, аппаратная диспетчеризация P-ядер гибридных процессоров Windows
- **Память и виртуализация**: Разреженное адресное пространство VMM (4 / 6 / 8 / 10 / 12 GiB) с ленивым выделением страниц и неблокирующим отслеживанием страниц GPU (`Nx2MayBeGpuWritten`)
- **Аудио**: Cubeb, SDL Audio, OpenSL ES / Oboe, `libopus`
- **Декомпрессия и форматы**: Контейнеры `.nup` (Nintendo Switch 2 Package), Zstandard (блочное и solid потоковое декодирование `NSZ / NCZ / XCZ` с кольцевым LRU-кэшем и `FSSystem` Zstd), `hactool`, LZ4
- **Мультимедиа и видео**: Аппаратное и программное декодирование видеопотоков H.264 / VP8 / VP9 / AV1 (`FFmpeg`, `libdav1d`, 10-bit HDR и нативный Android `AMediaCodec` AV1 через `libmediandk.so`)
- **Сеть и экосистема**: Локальный мультиплеер, протокол NPLN (`playDB-CNT`), каталог **STORM GAMES WORLD**, облако **STORM SAVE SYNC**, интеграция **GameBanana Mods**, **TitleDB** и **AmiiboAPI**
- **Пользовательский интерфейс**: Qt (Windows), Material / Native Android UI (Android), дизайн-система **STORM AURORA FLUID**

## **Поддерживаемые платформы и форматы**

| Параметр | Значение |
| --- | --- |
| **Операционные системы** | Windows 10 x64, Windows 11 x64, Android (ARM64-v8a: Snapdragon / MediaTek Dimensity / Exynos / Tensor) |
| **Поддерживаемые консоли** | Nintendo Switch, Nintendo Switch 2 (Horizon OS / NX2) |
| **Игровые форматы** | `NUP`, `NSP`, `NSZ`, `XCI`, `XCZ`, `NRO`, `NSO` |
| **Совместимая экосистема** | Eden, Citron, Sudachi, Yuzu, Suyu, Torzu, Lemon-Project, Ryujinx |
| **Системные файлы** | Пользовательские `prod.keys` и прошивка (Firmware), устанавливаются отдельно |

### Релизные пакеты

| Платформа | Файл | Описание |
| --- | --- | --- |
| **Windows x64 (Установщик)** | `STORM_SWITCH_<версия>_Setup.exe` | Подписанный автономный установщик (стандартный или портативный режим) |
| **Windows 11 x64 (Портативная)** | `STORM_SWITCH_<версия>_Windows11.zip` | Портативный архив (`STORM_SWITCH.exe`, встроенные MSVC CRT) |
| **Windows 10 x64 (Портативная)** | `STORM_SWITCH_<версия>_Windows10.zip` | Портативный архив для Windows 10 x64 |
| **Android (Основной APK)** | `STORM_SWITCH_<версия>.apk` | Современные устройства ARM64 с поддержкой драйверов Qualcomm / Turnip |
| **Android (Legacy APK)** | `STORM_SWITCH_<версия>_LEGACY.apk` | Расширенная совместимость для ARM Mali, PowerVR, Xclipse и ранних Adreno |
| **Android (SDK 27 APK)** | `STORM_SWITCH_<версия>_SDK27.apk` | Максимальная совместимость для предыдущих поколений Android |

## **Ключевые возможности**

- **Прямая потоковая работа со сжатыми архивами (`NSZ / NCZ / XCZ`)**: Мгновенный запуск сжатых дампов и объединённых контейнеров (`Base + Update + DLC`) на лету без предварительной распаковки на диск с кольцевым LRU-кэшем Zstandard.
- **Расширенная база автопрофилей (`GameFix Database`)**: Более 350 проверенных профилей (с охватом региональных и альтернативных Title ID) для автоматической настройки памяти, точности компилятора CPU, синхронных/асинхронных шейдеров, барьеров обратной связи Vulkan, декодера NVDEC и текстур ASTC под конкретные коммерческие игры (*Fire Emblem: Fortune's Weave*, *Mario Kart World*, *Mario Tennis Fever*, *Xenoblade Chronicles X / 2 / DE*, *The Legend of Zelda: Ocarina of Time*, *Tears of the Kingdom*, *Breath of the Wild*, *Unravel Two*, *Cricket 24*, *Sonic Origins Plus*, *Graveyard Keeper*, *Kingdom Hearts HD 1.5+2.5 ReMIX* и др.).
- **Универсальная оптимизация Vulkan и 4-компонентный GPL**: Многопоточная компиляция дискового кэша конвейеров Vulkan с поддержкой 4-частного `VK_EXT_graphics_pipeline_library`, быстрой линковкой и фоновой LTO, а также специализированные профили под Qualcomm Adreno (Turnip / Proprietary), ARM Mali (`malisx2` / PanVK), Samsung Xclipse, Imagination PowerVR, NVIDIA GeForce, AMD Radeon и Intel Arc / Iris Xe.
- **Полный паритет Switch 2 на Android и настройка геймпадов**: Аппаратное и программное декодирование AV1 через Android `AMediaCodec`, укреплённый NCE для 39-битных ядер и ARMv8.2 SoC, пороговый профиль ОЗУ 8 ГБ для Android, индивидуальный `drirc` Turnip и переключатель раскладки лицевых кнопок физических контроллеров (`Auto / Standard / Nintendo / Xbox`) без двойного обмена VID.
- **Быстрые сохранения `Zstd` и внутриигровой сайдбар**: Мгновенные Quick Save / Quick Load с разреженным кодированием страниц памяти и быстрый вызов панели настроек и телеметрии прямо во время игры (`F10` на ПК и боковая панель на Android).
- **Единый центр каталогов и модификаций**: Встроенные модули **STORM GAMES WORLD**, **STORM SAVE SYNC** (трёхстороннее разрешение конфликтов сохранений между ПК и Android), **Менеджер читов**, **Менеджер Amiibo**, **Моды GameBanana / LayeredFS** и живое превью всех 74 шейдеров RetroArch.
- **Поддержка архитектуры Nintendo Switch 2 (Tegra T239 / Ampere)**: Изоляция очередей VEID, понижение инструкций шейдеров Ampere SM 8.7 (`IMAD.HI`, `OUT`, `LEPC`, `MUFU`, `TEX`, `HMMA`), масштабирование compute `ImageWrite`, выравнивание вершинных буферов `69B -> 72B`, контейнеры `.nup`, наследование DLC Switch 1, области апскейла DLSS, Sparse Tile Mapping и редирект NPLN.

## **Инструкция по использованию и горячие клавиши**

### Быстрый старт (Android и Windows)
1. Перейдите в раздел **Releases** репозитория GitHub или на страницу проекта в каталоге **STORM GAMES WORLD**.
2. **Для Windows**: скачайте установщик `STORM_SWITCH_<версия>_Setup.exe` либо портативный архив `STORM_SWITCH_<версия>_Windows11.zip` / `STORM_SWITCH_<версия>_Windows10.zip`, распакуйте в удобную папку и запустите `STORM_SWITCH.exe`.
3. **Для Android**: установите подходящий подписанный APK (`STORM_SWITCH_<версия>.apk`, `_LEGACY.apk` или `_SDK27.apk`; поддерживается бесшовное обновление поверх предыдущих сборок по схеме APK Signature Scheme V1+V2+V3).
4. Укажите папку с играми, установите системные ключи (`prod.keys`) и прошивку (Firmware) через меню настроек эмулятора.

### Горячие клавиши (Windows)
- **`F5`** - Быстрое сохранение (Quick Save)
- **`F8`** - Быстрая загрузка (Quick Load)
- **`F10`** - Внутриигровая боковая панель настроек и телеметрии
- **`Esc`** - Пауза / меню выхода из полноэкранного режима
- **`F11`** - Переключение полноэкранного режима

## **Сборка из исходного кода**

### Требования
- **Windows x64**: Visual Studio 2022 / Insiders (MSVC), CMake `3.22+`, Ninja, Qt 6, Vulkan SDK, Inno Setup 6
- **Android**: JDK 17/21, Android SDK, NDK, CMake, Ninja, Gradle

### Команды сборки
```bash
git clone https://github.com/ReiKatari/STORM_SWITCH.git
cd STORM_SWITCH

# 1. Сборка клиента Windows x64 (низконагруженная сборка)
cmake -B build-win -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-win --parallel 4

# 2. Сборка Android APK (низконагруженная сборка)
cd src/android
./gradlew :app:assembleRelease --max-workers=2 -Dorg.gradle.priority=low
```

## **Благодарности и открытые проекты (Credits)**

Проект **STORM SWITCH** создан благодаря многолетнему труду, открытым исследованиям и инженерному мастерству разработчиков мирового сообщества эмуляции и свободного ПО. Выражаем глубокую признательность и уважение всем авторам, командам и участникам:

### 1. Базовые эмуляторы и фундамент архитектуры
- **Команда Eden Emulator (Camille LaVey, Crueter и все контрибьюторы Eden)** - за открытую кодовую базу, независимое развитие ядра, продвинутые оптимизации компилятора, графического стека и системных сервисов.
- **Команда Yuzu и Citra (Bunnei, Lioncache, Subv, BreadFish64, Blinkhawk, Morph, Rodrigo, MerryMage, byte[], FearlessTobi, ogniK, german77, toastUnlimited и контрибьюторы)** - за создание фундаментальной открытой архитектуры эмуляции Nintendo Switch и Nintendo 3DS, заложившей основу всей современной сцены.
- **Команда Ryujinx и Ryubing (gdkchan, Ac_K, Mary, riperiperi, Thog, LotP1, GreemDev и контрибьюторы)** - за эталонную точность эмуляции, фундаментальные исследования операционной системы Horizon OS, системных сервисов HLE, аудиоподсистемы и графического процессора Maxwell.
- **jarrodnorwell и проект Sudachi** - за ключевые исправления совместимости современных игр, системных апплетов, сервисов HLE и актуальных ревизий прошивок.
- **Команда Citron Emulator (zephyron, BignBooty, EmuGamer)** - за развитие мобильной и настольной платформ, улучшение диспетчеризации шейдеров и стабильности на Android.
- **Ghael-V и команда Lemon-Project** - за исследования потоковой декомпрессии сжатых форматов `NSZ` и `XCZ`, барьеров синхронизации Vulkan и разреженных быстрых сохранений.
- **Команды Suyu, Torzu, Uzuy и Sumi** - за сохранение, аудит и развитие независимых открытых ветвей эмуляции в сообществе.

### 2. Исследования архитектуры Nintendo Switch 2 и Next-Gen проектов
- **Команда Eglantine** - за пионерские исследования низкоуровневых механизмов, системных вызовов и архитектурных принципов консоли нового поколения.
- **MythosOfs и проект Orchid** - за глубокие изыскания в области архитектуры Tegra T239 (Ampere), трансляции шейдерного микрокода, HLE-сервисов и графических интерфейсов следующего поколения.
- **zortos293 и проект Lichii** - за инновационные исследования структур ядра, сервиса системных шрифтов `pl:u`, метаданных NACP и формата контейнеров `.nup`.
- **moceure (BananaNative и eden-nx2-android)** - за выдающиеся достижения в адаптации Native Code Execution (NCE), виртуальной памяти и мобильной эмуляции архитектуры NX2 на Android.
- **sikoGD и проект playDB-CNT** - за разработку инфраструктуры сетевого протокола NPLN и stand-in серверов локального мультиплеера.
- **Команда Pound (pound-emu)** - за открытые исследования, декомпиляцию и анализ алгоритмов графического конвейера, активных областей DLSS и тайловой памяти нового поколения.
- **0xNikilite и проект Oboromi** - за неоценимый вклад в реверс-инжиниринг и анализ подсистем операционной системы NX2.

### 3. Графические драйверы, компиляторы ЦП и низкоуровневое ядро
- **Rob Clark, Danylo Piliaiev, Connor Abbott, Samuel Iglesias Gonsálvez и разработчики Mesa 3D / Turnip / Freedreno** - за открытый мобильный драйвер Vulkan под графические процессоры Qualcomm Adreno.
- **Alyssa Rosenzweig, Boris Brezillon, Erik Faye-Lund, команда Collabora и разработчики PanVK / Panfrost** - за открытые драйверы и компиляторы шейдеров для графических архитектур ARM Mali (Bifrost, Valhall, Immortals).
- **bylaws (Billy Laws)** - за создание библиотеки `libadrenotools`, открывшей возможность динамической загрузки пользовательских GPU-драйверов на Android без прав суперпользователя.
- **K11MCH1, MrPurple666, Weab-chan, whitebelyash и мейнтейнеры сборок Turnip / Qualcomm** - за регулярную сборку, патчинг, профилирование и тестирование мобильных видеодрайверов для сообщества.
- **MerryMage (merryhime) и контрибьюторы Dynarmic** - за высокоскоростной и эталонный динамический JIT-компилятор архитектур ARM64 и ARM32.
- **Команда Skyline и Strato (Mark, Billy Laws, Lynx и контрибьюторы)** - за новаторские наработки по прямому исполнению гостевого кода ARM64 NCE (Native Code Execution) на Android.
- **Mitsunari Shigeo (herumi / xbyak) и авторы Oak** - за высокопроизводительные генераторы машинного кода `x86_64` и `AArch64` в реальном времени.
- **Команды `Atmosphère` и `Switchbrew` (SciresM, TuxSH, fincs, hexkyz, mtheall)** - за фундаментальную документацию аппаратной платформы, спецификации ядра Mesosphere, криптографии NCA и инструментарий `hactool` / `libnx`.

### 4. Форматы данных, графические технологии, аудио и системные библиотеки
- **nicoboss и контрибьюторы проекта NSZ** - за создание спецификации и алгоритмов потоково-совместимого сжатия игровых контейнеров `NSZ / NCZ / XCZ`.
- **Yann Collet и команды Zstandard (Meta) и LZ4** - за эталонные сверхбыстрые алгоритмы сжатия и декомпрессии данных в реальном времени.
- **Команда Khronos Group** - за развитие спецификаций графического стандарта Vulkan, байткода SPIR-V, `Vulkan-Headers`, `glslang` и транслятора шейдеров `SPIRV-Cross`.
- **Команда AMD GPUOpen (FidelityFX и Vulkan Memory Allocator)** - за открытые технологии масштабирования изображения `FidelityFX Super Resolution (FSR)` / `CAS` и библиотеку управления видеопамятью `VMA`.
- **Команда Sirit (Rodrigo и контрибьюторы)** - за компактную и быструю библиотеку динамической генерации модулей SPIR-V.
- **The Qt Company и контрибьюторы проекта Qt** - за кроссплатформенный графический фреймворк настольного интерфейса.
- **Sam Lantinga и команда Simple DirectMedia Layer (SDL), Mozilla (Cubeb) и Google Oboe / OpenAL** - за надёжный кроссплатформенный стек ввода геймпадов, датчиков движения, вибрации HD-Rumble и вывода аудио с минимальной задержкой.
- **Команды FFmpeg, VideoLAN (`dav1d`) и Xiph (`Opus`)** - за высокопроизводительное декодирование мультимедийных видеопотоков (`H.264 / VP9 / AV1`) и многоканального звука.
- **Авторы и мейнтейнеры библиотек Boost, `fmt` (Victor Zverovich), `nlohmann/json`, OpenSSL, MbedTLS, `libusb`, `enet` и Inno Setup (Jordan Russell)** - за надёжный фундамент системного программирования, сетевого обмена и системы установки.

### 5. Модификации, базы метаданных и сообщество
- **Платформа GameBanana и авторы модификаций сообщества** - за открытый API и крупнейший каталог пользовательских модов, графических улучшений и локализаций.
- **blawar и контрибьюторы TitleDB, а также N3evin и проект AmiiboAPI** - за открытые базы идентификаторов игр, обложек, обновлений и метаданных фигурок Amiibo.
- **Авторы технических патчей 60 FPS, Dynamic FPS и Ultrawide (ChanseyIsTheBest, StevensND, Fl4sh, KeatonTheBot, boy181 и др.)** - за развитие патчей производительности и совместимости для библиотеки игр Switch.
- **Участники сообщества, авторы баг-репортов и тестировщики с 4PDA, GitHub, Discord и профильных форумов** - за тестирование сотен игр на самых разных конфигурациях ПК и смартфонов, подробные отчёты, логи и неоценимую обратную связь.

## **Лицензия, конфиденциальность и информация о бесплатности**

**STORM SWITCH** - **100% бесплатное программное обеспечение с открытым исходным кодом**. В приложении нет рекламы, платных подписок, встроенных покупок и скрытой телеметрии. Эмулятор не содержит защищённых авторским правом файлов прошивки, ключей (`prod.keys`) или игровых образов.

- Лицензия проекта: [LICENSE](LICENSE) (GPL-3.0)
- Сторонние лицензии и компоненты: [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md)
- Политика конфиденциальности: [PRIVACY_POLICY.md](PRIVACY_POLICY.md)
- Официальная страница и загрузки: [STORM GAMES WORLD](https://stormgamesworld.ru/programs?repo=STORM_SWITCH)
