<p align="center">
  <img src="dist/app_icon.png" alt="STORM SWITCH" width="128" height="128"/>
</p>

<h1 align="center">STORM SWITCH</h1>

<p align="center">
  <img src="https://img.shields.io/badge/Platform-Windows_x64_%7C_Android_ARM64-06b6d4?style=for-the-badge&logo=cplusplus&logoColor=white" alt="Platform Windows x64 | Android ARM64"/>
  <img src="https://img.shields.io/badge/Core-Eden_%7C_Dynarmic_%2B_NCE-10b981?style=for-the-badge&logo=c&logoColor=white" alt="Core Eden | Dynarmic + NCE"/>
  <img src="https://img.shields.io/badge/Android-Kotlin_%7C_Java_%7C_NDK-8b5cf6?style=for-the-badge&logo=android&logoColor=white" alt="Android Kotlin | Java | NDK"/>
  <img src="https://img.shields.io/badge/Desktop-C%2B%2B20_%7C_Qt_%7C_SDL3-6366f1?style=for-the-badge&logo=cplusplus&logoColor=white" alt="Desktop C++20 | Qt | SDL3"/>
  <img src="https://img.shields.io/badge/Graphics-Vulkan_GPL_%7C_Turnip_%7C_FSR-f59e0b?style=for-the-badge" alt="Graphics Vulkan GPL | Turnip | FSR"/>
  <img src="https://img.shields.io/badge/Console-Switch_%7C_Switch_2_%28T239%29-3b82f6?style=for-the-badge" alt="Console Switch | Switch 2 (T239)"/>
</p>

## Описание

**STORM SWITCH** - высокопроизводительный мультиплатформенный эмулятор гибридных игровых консолей **Nintendo Switch** и **Nintendo Switch 2** для **Windows PC** и **Android**. Проект ориентирован на максимальную скорость компиляции Dynarmic JIT и NCE, стабильность 4-компонентного конвейера Vulkan GPL на настольных и мобильных видеочипах, потоковую поддержку сжатых игровых контейнеров (`NSZ / NCZ / XCZ` на лету с кольцевым LRU-кэшем Zstandard), контейнеры нового поколения (`.nup`), архитектуру Tegra T239 (Ampere), сетевые сервисы NPLN, облачную синхронизацию сохранений **STORM SAVE SYNC**, расширенную базу автопрофилей **GameFix Database** (более 355 профилей), реалистичный объемный Z-buffer + PBR 3D-рендерер контроллеров с 26 официальными изданиями Nintendo, изолированный режим управления **WASD и мышь** и дизайн-систему **STORM AURORA FLUID**.

## Происхождение и форки

**STORM SWITCH** является форком эмулятора **Eden**, основанного на проектах **Citron** и **Yuzu**, и объединяет открытые наработки **Sudachi**, **Ryujinx**, **Ryubing**, **Lemon-Project**, **Skyline / Strato**, а также исследовательских проектов архитектуры следующего поколения **Eglantine**, **Orchid**, **BananaNative**, **Lichii**, **playDB-CNT**, **Pound** и **Oboromi**.

## Описание технологического стека

- **Языки программирования и сборка**: C++20, C, Kotlin, Java, CMake, Ninja, Gradle.
- **Графический стек**: Vulkan 1.4 (Desktop и Mobile), 4-компонентный `VK_EXT_graphics_pipeline_library` (GPL) с фоновой LTO, Qualcomm Adreno Turnip и Freedreno Extensions, ARM Mali / PanVK / `malisx2`, Samsung Xclipse, SPIRV-Cross, Sirit, Shader Recompiler, AMD FidelityFX (`FSR` / `CAS`), Qualcomm `SGSR`, 19 фильтров масштабирования (`MMPX`, `OmniScale HQ`, `ScaleForce`, `Lanczos 3`, `Area`, `Bicubic`, `Gaussian`, `B-Spline`, `Mitchell`, `Spline-1`, `Zero-Tangent`), 74 шейдера RetroArch, транслятор микрокода Ampere SM 8.7 и эмуляция Tensor Core (`HMMA`).
- **Архитектура Switch 2**: Tegra T239 HLE/LLE, изоляция очередей `nvhost_tsg_gpu` VEID, синхронизация снапшотов GPFIFO, асинхронная разреженная загрузка текстур, ленивое выделение GPU-областей, системный сервис шрифтов Switch 2 (`pl:u`) и декодер `hwacod` Opus.
- **Компиляция кода и ЦП**: Dynarmic (ARM64/ARM32 JIT), Native Code Execution (NCE) для Android ARM64 с детерминированным резервированием 39-битного VA (`/proc/self/maps`) и эмуляцией `FEAT_PAuth`, поддержка BTI, диспетчеризация P-ядер гибридных процессоров Windows.
- **Память и виртуализация**: разреженное адресное пространство VMM (4 / 6 / 8 / 10 / 12 GiB), активная сборка мусора VRAM на Android и защита от переполнения системной памяти при загрузке сцен Unity.
- **Аудио, ввод и 3D-рендеринг контроллеров**: Cubeb, SDL3 Audio, OpenSL ES / Oboe / AAudio, `libopus`, SDL3, Win32 Raw Input, изолированный режим камеры WASD и мышь, троттлинг вибрации Bluetooth-контроллеров на Android, объемный Z-buffer + PBR-движок предпросмотра геймпадов (26 изданий).
- **Декомпрессия, видео и сеть**: `.nup`, Zstandard (`NSZ / NCZ / XCZ` на лету с кольцевым LRU-кэшем), `hactool`, LZ4, 7-Zip (`sevenzipjbinding-4android`), `QuaZip`, `FFmpeg`, `libdav1d`, 10-bit HDR, Android `AMediaCodec` AV1, локальный мультиплеер, протокол NPLN (`playDB-CNT`), **STORM GAMES WORLD**, **STORM SAVE SYNC**, **GameBanana Mods**, **TitleDB**, **AmiiboAPI**.
- **Пользовательский интерфейс и установщик**: Qt 6 (Windows), Material / Native Android UI (Android), **StormInstaller** (.NET 10, эталон **STORM CONNECT**), дизайн-система **STORM AURORA FLUID**.

## Ключевые возможности

- **Реалистичное 3D-превью геймпадов**: объемный Z-buffer + PBR-рендерер с реалистичной толщиной корпуса, эргономичными рукоятками, полупрозрачными корпусами (внутренняя плата, аккумулятор и вибромоторы), анимациями нажатия кнопок, наклона крестовины, 3D-отклонения стиков и кликов `L3/R3`, хода аналоговых триггеров, кнопок `C / GL / GR` (Switch 2), живой вибрацией HD Rumble и 26 официальными изданиями Nintendo.
- **Профессиональное управление WASD и мышь**: единый селектор режима мыши в настройках управления (`Выключено`, `Игровая камера (WASD + Мышь)`, `USB HID мышь`, `Мышь Joy-Con 2`, `Виртуальный сенсорный курсор`); при отключенной мыши курсор не захватывается и не скрывается, а в режиме игровой камеры движение выполняется через `WASD` с плавным Raw Input обзором и освобождением по `Esc` или `Ctrl+F9`.
- **Потоковый запуск сжатых архивов (NSZ / NCZ / XCZ)**: запуск базовых игр, обновлений и DLC на лету без предварительной распаковки на диск с кольцевым LRU-кэшем Zstandard и поддержкой формата нового поколения `.nup`.
- **База автопрофилей GameFix Database (355+ профилей)**: автоматическая настройка точности GPU/CPU, синхронных и асинхронных шейдеров, `Reactive Flushing`, `GPU Fence`, драйверных флагов Turnip `drirc`, сборки мусора VRAM и декодера NVDEC для ключевых игр Switch и Switch 2.
- **Мобильная стабильность Vulkan и Bluetooth-геймпадов**: защита запросов окклюзии и барьеров `WaitForIdle` на драйверах Qualcomm, ARM Mali и Mesa Turnip, активная сборка мусора VRAM на Android, защита от переполнения памяти в сценах Unity и троттлинг вибрации для предотвращения сбоев Bluetooth HID.
- **Быстрые сохранения Zstd и единый центр модификаций**: мгновенные сохранения (`F5` / `F8`), единственный экземпляр окна с закрытием по `[X]` без ухода в трей, встроенные модули **STORM GAMES WORLD**, **STORM SAVE SYNC**, менеджер читов, менеджер Amiibo, внутриигровая панель телеметрии (`F10`) и 74 шейдера RetroArch.

## Поддерживаемые платформы и форматы

- **Операционные системы**: Windows 10 x64, Windows 11 x64, Android ARM64-v8a (Snapdragon, MediaTek Dimensity, Exynos, Tensor).
- **Поддерживаемые консоли и форматы**: Nintendo Switch и Nintendo Switch 2 (Horizon OS / NX2); игровые контейнеры `NUP`, `NSP`, `NSZ`, `XCI`, `XCZ`, `NRO`, `NSO`.
- **Совместимость экосистемы и системные файлы**: формат данных и сохранений совместим с Eden, Citron, Sudachi, Yuzu, Suyu, Torzu, Lemon-Project и Ryujinx; пользовательские ключи `prod.keys` и прошивка Firmware устанавливаются отдельно.
- **Релизные пакеты Windows и Android**: подписанный установщик `Setup.exe`, портативные сборки `Windows11.zip`, `Windows10.zip`, `Windows_AVX2.zip` (`x86-64-v3`) и три варианта APK (`mainline`, `LEGACY` и `SDK27`).

## Установка и запуск

- **Установщик Windows (`*Setup.exe`)**: скачайте подписанный автономный установщик из GitHub Releases и установите эмулятор в стандартном или портативном режиме (эталон **STORM CONNECT**).
- **Портативные сборки Windows (`*Windows11.zip`, `*Windows10.zip`, `*Windows_AVX2.zip`)**: распакуйте подходящий архив (включая оптимизированную сборку `x86-64-v3` AVX2 или пакет со встроенными MSVC CRT) в удобную папку и запустите `STORM_SWITCH.exe`.
- **Установка на Android (`*.apk`, `*_LEGACY.apk`, `*_SDK27.apk`)**: выберите основной APK для современных Qualcomm Adreno / Turnip, сборку `LEGACY` для ARM Mali / PowerVR / Xclipse или `SDK27` для ранних версий Android (поддерживается бесшовное обновление с подписью APK Signature Scheme V1+V2+V3).
- **Первичная настройка и горячие клавиши**: укажите каталог с играми, установите пользовательские ключи `prod.keys` и прошивку Firmware в настройках; в Windows используйте `F5`/`F8` (быстрое сохранение/загрузка), `F10` (боковая панель телеметрии), `F11` (полный экран), `Ctrl+F9` (захват камеры `WASD + Мышь`) и `Esc` (освобождение курсора).
- **Сборка из исходного кода**: клонируйте репозиторий и запустите `build_storm.bat` для Windows x64 (Visual Studio 2022 / MSVC, CMake, Ninja, Qt 6, Vulkan SDK, .NET 10 SDK) или `build_android.bat` для Android APK (JDK 21, Android SDK, NDK, CMake, Ninja, Gradle).

## Благодарности

- **Eden Emulator (Camille LaVey, Crueter и контрибьюторы)**: за открытую кодовую базу, развитие ядра, оптимизации компилятора, графического стека и системных сервисов.
- **Yuzu и Citra (Bunnei, Lioncache, Subv, BreadFish64, Blinkhawk, Morph, Rodrigo, MerryMage, byte[], FearlessTobi, ogniK, german77, toastUnlimited и контрибьюторы)**: за фундаментальную открытую архитектуру эмуляции Nintendo Switch и Nintendo 3DS.
- **Ryujinx и Ryubing (gdkchan, Ac_K, Mary, riperiperi, Thog, LotP1, GreemDev и контрибьюторы)**: за точность эмуляции, исследования Horizon OS, сервисов HLE, аудиоподсистемы и GPU Maxwell.
- **Sudachi и Citron (jarrodnorwell, zephyron, BignBooty, EmuGamer)**: за исправления совместимости современных игр, системных апплетов, диспетчеризации шейдеров и мобильной стабильности Android.
- **Lemon-Project, Skyline, Strato, Suyu, Torzu, Uzuy и Sumi**: за исследования потоковой декомпрессии NSZ/XCZ, барьеров синхронизации Vulkan, разреженных быстрых сохранений и развитие открытых веток эмуляции.
- **Исследовательские проекты Switch 2 (Eglantine, Orchid / MythosOfs, Lichii / zortos293, BananaNative / moceure, playDB-CNT / sikoGD, Pound, Oboromi / 0xNikilite)**: за изыскания в архитектуре Tegra T239 (Ampere), микрокоде SM 8.7, NCE для NX2, сервисе шрифтов pl:u, контейнерах .nup и сетевом протоколе NPLN.
- **Драйверы и GPU-инструменты (Mesa 3D, Turnip / Freedreno, PanVK / Panfrost, libadrenotools и liblinkernsbypass)**: за открытые мобильные драйверы Vulkan для Qualcomm Adreno и ARM Mali, компиляторы шейдеров и динамическую загрузку пользовательских драйверов на Android (Rob Clark, Danylo Piliaiev, Connor Abbott, Alyssa Rosenzweig, Boris Brezillon, Erik Faye-Lund, Collabora, bylaws, K11MCH1, MrPurple666, Weab-chan, whitebelyash).
- **Компиляторы, аудио, мультимедиа и библиотеки (Dynarmic, SPIRV-Cross, Sirit, AMD FidelityFX FSR/CAS, Qualcomm SGSR, RetroArch Shaders, SDL3, Cubeb, Oboe, FFmpeg, libdav1d, libopus, Zstandard, LZ4, hactool, 7-Zip, QuaZip, Qt 6)**: за ключевые открытые движки JIT, рекомпиляцию шейдеров, масштабирование, декодирование видео и потоковую работу с архивами.

## Локализация и описание на 16 языках

<details>
<summary><strong>Deutsch</strong></summary>

<div>

**Plattformuebergreifender Emulator fuer Nintendo Switch und Nintendo Switch 2 unter Windows x64 und Android ARM64 auf Basis von Vulkan 1.4, NCE und Dynarmic JIT.**

- **Vulkan-GPL-Grafikpipeline**: 4-Komponenten-Pipeline-Bibliothek mit Hintergrund-LTO, Unterstuetzung fuer Turnip, PanVK, Xclipse, AMD FSR/CAS, Qualcomm SGSR und 74 RetroArch-Shadern.
- **Switch- und Switch-2-Architektur**: Dynarmic JIT und Native Code Execution (NCE) auf Android ARM64 sowie Tegra-T239-(Ampere)-HLE/LLE, SM-8.7-Uebersetzer und pl:u-Schriftdienst.
- **Streaming von NSZ / NCZ / XCZ und .nup**: Direktes Ausfuehren komprimierter Spiele, Updates und DLCs ohne vorheriges Entpacken ueber einen Zstandard-LRU-Ringcache.
- **3D-Controller-Vorschau und WASD + Maus**: PBR-Renderer mit Z-Buffer fuer 26 offizielle Nintendo-Editionen sowie ein isolierter Raw-Input-Kameramodus fuer WASD und Maus.
- **GameFix-Datenbank mit 355+ Profilen**: Automatische Anpassung von GPU/CPU-Genauigkeit, Android-VRAM-Bereinigung, NVDEC und Bluetooth-Vibrationsdrosselung.

Laden Sie fuer Windows das Setup.exe-Paket oder ein portables ZIP-Archiv bzw. fuer Android ARM64 die passende APK aus den GitHub Releases herunter und richten Sie prod.keys sowie Firmware ein.

</div>

</details>

<details>
<summary><strong>English</strong></summary>

<div>

**Cross-platform Nintendo Switch and Nintendo Switch 2 emulator for Windows x64 and Android ARM64 powered by Vulkan 1.4, NCE, and Dynarmic JIT.**

- **4-Component Vulkan GPL Pipeline**: Fast pipeline linking with background LTO, Qualcomm Adreno Turnip, ARM Mali PanVK, Samsung Xclipse, AMD FSR/CAS, Qualcomm SGSR, 19 upscalers, and 74 RetroArch shaders.
- **Switch & Switch 2 Architecture**: Dynarmic ARM64/ARM32 JIT and Android NCE alongside Tegra T239 (Ampere) HLE/LLE, SM 8.7 microcode translation, pl:u font service, and hwacod Opus decoding.
- **On-the-Fly NSZ / NCZ / XCZ & .nup Streaming**: Launch base games, updates, and DLC directly from compressed containers without prior disk extraction using a Zstandard LRU ring cache.
- **3D PBR Controller Preview & WASD + Mouse**: Volumetric Z-buffer renderer across 26 official Nintendo editions with live HD Rumble and an isolated Raw Input WASD + mouse camera mode.
- **GameFix Database (355+ Profiles)**: Automatic GPU/CPU accuracy tuning, Turnip drirc flags, Android VRAM garbage collection, Unity scene OOM protection, and Bluetooth vibration throttling.

Download the Windows Setup.exe installer or portable ZIP archive, or install the matching Android ARM64 APK (mainline, LEGACY, or SDK27) from GitHub Releases, then add prod.keys and firmware.

</div>

</details>

<details>
<summary><strong>Español</strong></summary>

<div>

**Emulador multiplataforma de Nintendo Switch y Nintendo Switch 2 para Windows x64 y Android ARM64 basado en Vulkan 1.4, NCE y Dynarmic JIT.**

- **Canal grafico Vulkan GPL de 4 componentes**: Enlazado rapido con LTO en segundo plano, compatibilidad con Turnip, PanVK, Xclipse, AMD FSR/CAS, Qualcomm SGSR y 74 shaders de RetroArch.
- **Arquitectura Switch y Switch 2**: Dynarmic JIT y NCE en Android ARM64 junto con Tegra T239 (Ampere), traduccion de microcodigo SM 8.7 y servicio de fuentes pl:u.
- **Ejecucion en flujo de NSZ / NCZ / XCZ y .nup**: Inicia juegos, actualizaciones y DLC al vuelo sin descompresion previa mediante una cache circular LRU de Zstandard.
- **Vista previa 3D PBR y modo WASD + raton**: Renderizador Z-buffer para 26 ediciones oficiales de mandos con HD Rumble y modo de camara aislado por Raw Input.
- **Base de datos GameFix (355+ perfiles)**: Ajuste automatico de precision GPU/CPU, recoleccion de basura VRAM en Android y limitacion de vibracion Bluetooth.

Descarga el instalador Setup.exe o el ZIP portatil para Windows, o el APK adecuado para Android ARM64 desde GitHub Releases y configura prod.keys y el firmware.

</div>

</details>

<details>
<summary><strong>Français</strong></summary>

<div>

**Emulateur multiplateforme Nintendo Switch et Nintendo Switch 2 pour Windows x64 et Android ARM64 base sur Vulkan 1.4, NCE et Dynarmic JIT.**

- **Pipeline Vulkan GPL a 4 composants**: Liaison rapide avec LTO en arriere-plan, prise en charge Turnip, PanVK, Xclipse, AMD FSR/CAS, Qualcomm SGSR et 74 shaders RetroArch.
- **Architecture Switch et Switch 2**: Dynarmic JIT et NCE sous Android ARM64 avec Tegra T239 (Ampere), traduction de microcode SM 8.7 et service de polices pl:u.
- **Lecture en flux NSZ / NCZ / XCZ et .nup**: Lancement direct des jeux, mises a jour et DLC sans decompression prealable via un cache circulaire LRU Zstandard.
- **Apercu 3D PBR des manettes et WASD + souris**: Rendu Z-buffer de 26 editions officielles Nintendo avec HD Rumble et mode camera isole Raw Input.
- **Base GameFix (355+ profils)**: Reglage automatique de la precision GPU/CPU, gestion de la VRAM sur Android et regulation des vibrations Bluetooth.

Telechargez l'installateur Setup.exe ou l'archive portable pour Windows, ou l'APK adapte pour Android ARM64 depuis GitHub Releases, puis ajoutez prod.keys et le firmware.

</div>

</details>

<details>
<summary><strong>Italiano</strong></summary>

<div>

**Emulatore multipiattaforma per Nintendo Switch e Nintendo Switch 2 su Windows x64 e Android ARM64 basato su Vulkan 1.4, NCE e Dynarmic JIT.**

- **Pipeline Vulkan GPL a 4 componenti**: Linking rapido con LTO in background, supporto per Turnip, PanVK, Xclipse, AMD FSR/CAS, Qualcomm SGSR e 74 shader RetroArch.
- **Architettura Switch e Switch 2**: Dynarmic JIT e NCE su Android ARM64 con emulazione Tegra T239 (Ampere), traduzione microcodice SM 8.7 e servizio font pl:u.
- **Streaming diretto di NSZ / NCZ / XCZ e .nup**: Avvio al volo di giochi, aggiornamenti e DLC senza estrazione su disco tramite cache ad anello LRU Zstandard.
- **Anteprima 3D PBR e controllo WASD + mouse**: Renderer Z-buffer per 26 edizioni ufficiali Nintendo con HD Rumble e modalita telecamera Raw Input isolata.
- **Database GameFix (355+ profili)**: Configurazione automatica della precisione GPU/CPU, garbage collection VRAM su Android e protezione vibrazione Bluetooth.

Scarica il programma di installazione Setup.exe o il file ZIP portatile per Windows, oppure l'APK adatto per Android ARM64 da GitHub Releases, quindi aggiungi prod.keys e firmware.

</div>

</details>

<details>
<summary><strong>Português (Brasil)</strong></summary>

<div>

**Emulador multiplataforma de Nintendo Switch e Nintendo Switch 2 para Windows x64 e Android ARM64 baseado em Vulkan 1.4, NCE e Dynarmic JIT.**

- **Pipeline Vulkan GPL de 4 componentes**: Ligacao rapida com LTO em segundo plano, suporte a Turnip, PanVK, Xclipse, AMD FSR/CAS, Qualcomm SGSR e 74 shaders RetroArch.
- **Arquitetura Switch e Switch 2**: Dynarmic JIT e NCE no Android ARM64 com Tegra T239 (Ampere), traducao de microcodigo SM 8.7 e servico de fontes pl:u.
- **Streaming direto de NSZ / NCZ / XCZ e .nup**: Execucao imediata de jogos, atualizacoes e DLC sem extracao previa atraves de cache circular LRU Zstandard.
- **Pre-visualizacao 3D PBR e modo WASD + mouse**: Renderizador Z-buffer para 26 edicoes oficiais de controles com HD Rumble e modo de camera isolado via Raw Input.
- **Base de perfis GameFix (355+ perfis)**: Ajuste automatico de precisao GPU/CPU, coleta de lixo de VRAM no Android e controle de vibracao Bluetooth.

Baixe o instalador Setup.exe ou o ZIP portatil para Windows, ou o APK adequado para Android ARM64 em GitHub Releases e adicione prod.keys e firmware.

</div>

</details>

<details>
<summary><strong>Tiếng Việt</strong></summary>

<div>

**Trinh gia lap Nintendo Switch va Nintendo Switch 2 da nen tang cho Windows x64 va Android ARM64 su dung Vulkan 1.4, NCE va Dynarmic JIT.**

- **Pipeline Vulkan GPL 4 thanh phan**: Lien ket nhanh voi LTO nen, ho tro Turnip, PanVK, Xclipse, AMD FSR/CAS, Qualcomm SGSR va 74 shader RetroArch.
- **Kien truc Switch va Switch 2**: Dynarmic JIT va NCE cho Android ARM64 cung Tegra T239 (Ampere), bo dich vi ma SM 8.7 va dich vu phong chu pl:u.
- **Chay truc tiep NSZ / NCZ / XCZ va .nup**: Khoi chay game, ban cap nhat va DLC truc tiep khong can giai nen truoc nho bo dem vong LRU Zstandard.
- **Xem truoc tay cam 3D PBR va WASD + Chuot**: Trinh ket xuat Z-buffer voi 26 phien ban tay cam chinh thuc va che do camera Raw Input tach biet.
- **Co so du lieu GameFix (355+ ho so)**: Tu dong tinh chinh do chinh xac GPU/CPU, don dep VRAM tren Android va gioi han rung tay cam Bluetooth.

Tai trinh cai dat Setup.exe hoac ban nen di dong cho Windows, hoac tep APK phu hop cho Android ARM64 tu GitHub Releases roi them prod.keys va firmware.

</div>

</details>

<details>
<summary><strong>Беларуская</strong></summary>

<div>

**Кросплатформавы эмулятар Nintendo Switch і Switch 2 для Windows x64 і Android ARM64 на базе Vulkan 1.4, NCE і Dynarmic JIT.**

- **Графічны канвеер Vulkan GPL**: чатырохкампанентная лінкоўка шэйдараў з фонавай LTO, падтрымка Turnip, PanVK, Xclipse, AMD FSR/CAS, Qualcomm SGSR і 74 шэйдараў RetroArch.
- **Архітэктура Switch і Switch 2**: Dynarmic JIT і NCE для Android ARM64, эмуляцыя Tegra T239 (Ampere), транслятар SM 8.7 і сэрвіс шрыфтоў pl:u.
- **Патокавы запуск NSZ / NCZ / XCZ і .nup**: запуск гульняў, абнаўленняў і DLC на ляту без папярэдняй распакоўкі дзякуючы кальцавому LRU-кэшу Zstandard.
- **Аб'ёмнае 3D-прэв'ю геймпадаў і WASD + мыш**: Z-buffer + PBR-рэндэрар з 26 афіцыйнымі выданнямі кантролераў і ізаляваным рэжымам камеры праз Raw Input.
- **База аўтапрофіляў GameFix Database**: больш за 355 профіляў для аўтаматычнай налады дакладнасці GPU/CPU, зборкі смецця VRAM на Android і стабільнасці Bluetooth HID.

Спампуйце ўсталёўшчык Setup.exe або партатыўны архіў для Windows, ці прыдатны APK (mainline, LEGACY або SDK27) для Android ARM64 і дадайце ключы prod.keys і прашыўку.

</div>

</details>

<details>
<summary><strong>Русский</strong></summary>

<div>

**Кроссплатформенный эмулятор Nintendo Switch и Nintendo Switch 2 для Windows x64 и Android ARM64 на базе Vulkan 1.4, NCE и Dynarmic JIT.**

- **4-компонентный конвейер Vulkan GPL**: быстрая линковка с фоновой LTO, драйверы Turnip и PanVK, AMD FSR/CAS, Qualcomm SGSR, 19 фильтров масштабирования и 74 шейдера RetroArch.
- **Архитектура Switch и Switch 2**: Dynarmic JIT и NCE для Android ARM64, Tegra T239 (Ampere) HLE/LLE, транслятор микрокода SM 8.7, сервис шрифтов pl:u и декодер Opus.
- **Потоковый запуск NSZ / NCZ / XCZ и .nup**: запуск игр, обновлений и DLC на лету без распаковки на диск с кольцевым LRU-кэшем Zstandard.
- **3D-превью контроллеров и режим WASD + мышь**: объемный Z-buffer + PBR рендерер с 26 официальными изданиями геймпадов и изолированным Raw Input обзором камерой.
- **База автопрофилей GameFix Database**: более 355 профилей для автонастройки GPU/CPU, сборки мусора VRAM на Android и троттлинга вибрации Bluetooth.

Скачайте установщик Setup.exe или портативный архив для Windows, либо подходящий APK для Android ARM64 со страницы GitHub Releases и добавьте prod.keys и прошивку.

</div>

</details>

<details>
<summary><strong>Українська</strong></summary>

<div>

**Кросплатформний емулятор Nintendo Switch і Nintendo Switch 2 для Windows x64 та Android ARM64 на базі Vulkan 1.4, NCE і Dynarmic JIT.**

- **4-компонентний конвеєр Vulkan GPL**: швидке лінкування з фоновою LTO, підтримка Turnip, PanVK, Xclipse, AMD FSR/CAS, Qualcomm SGSR і 74 шейдерів RetroArch.
- **Архітектура Switch і Switch 2**: Dynarmic JIT і NCE для Android ARM64, емуляція Tegra T239 (Ampere), транслятор SM 8.7 та сервіс шрифтів pl:u.
- **Потоковий запуск NSZ / NCZ / XCZ і .nup**: запуск ігор, оновлень і DLC на льоту без попереднього розпакування завдяки кільцевому LRU-кешу Zstandard.
- **Об'ємне 3D-прев'ю геймпадів і WASD + миша**: Z-buffer + PBR-рендерер із 26 офіційними виданнями контролерів та ізольованим Raw Input режимом камери.
- **База автопрофілів GameFix Database**: понад 355 профілів для автоматичного налаштування точності GPU/CPU, збирання сміття VRAM на Android і стабільності Bluetooth HID.

Завантажте інсталятор Setup.exe або портативний архів для Windows, чи відповідний APK (mainline, LEGACY або SDK27) для Android ARM64 і додайте prod.keys та прошивку.

</div>

</details>

<details>
<summary><strong>اردو</strong></summary>

<div dir="rtl">

**Vulkan 1.4، NCE اور Dynarmic JIT پر مبنی Windows x64 اور Android ARM64 کے لیے کراس پلیٹ فارم Nintendo Switch اور Switch 2 ایمولیٹر۔**

- **چار جزوی Vulkan GPL پائپ لائن**: بیک گراؤنڈ LTO، Turnip، PanVK، Xclipse، AMD FSR/CAS، Qualcomm SGSR اور 74 RetroArch شیڈرز کی مکمل سپورٹ۔
- **Switch اور Switch 2 آرکیٹیکچر**: Android ARM64 پر Dynarmic JIT اور NCE، نیز Tegra T239 (Ampere)، SM 8.7 ترجمہ اور pl:u فونٹ سروس کی سہولت۔
- **NSZ / NCZ / XCZ اور .nup کی اسٹریمنگ**: Zstandard رِنگ LRU کیشے کے ذریعے ڈسک پر ان پیک کیے بغیر گیمز، اپ ڈیٹس اور DLC براہ راست چلانا۔
- **تھری ڈی PBR کنٹرولر پریویو اور WASD + ماؤس**: 26 آفیشل نینٹینڈو ایڈیشنز کی Z-buffer تھری ڈی رینڈرنگ اور Raw Input پر مبنی WASD کیمرہ موڈ۔
- **GameFix آٹو پروفائل ڈیٹا بیس**: GPU/CPU درستگی، Android VRAM کلین اپ اور بلوٹوتھ وائبریشن تحفظ کے لیے 355+ خودکار پروفائلز۔

GitHub Releases سے Windows کے لیے Setup.exe یا پورٹیبل ZIP، یا Android ARM64 کے لیے مناسب APK ڈاؤن لوڈ کریں اور prod.keys و فرم ویئر شامل کریں۔

</div>

</details>

<details>
<summary><strong>العربية</strong></summary>

<div dir="rtl">

**محاكي متعدد المنصات لنظامي Nintendo Switch وSwitch 2 لأجهزة Windows x64 وAndroid ARM64 يعتمد على Vulkan 1.4 وNCE وDynarmic JIT.**

- **معالجة الرسوميات المتقدمة عبر Vulkan**: خط أنابيب رباعي المكونات عبر Vulkan GPL مع دعم Turnip وPanVK وFSR وCAS وSGSR و74 مظللا من RetroArch.
- **دعم معمارية Switch وSwitch 2**: ترجمة Dynarmic JIT وتنفيذ الشيفرة الأصلي NCE على Android ARM64 مع محاكاة بنية Tegra T239 (Ampere).
- **تشغيل متدفق للحاويات المضغوطة**: تشغيل ملفات NSZ وNCZ وXCZ وNUP مباشرة دون فك ضغط مسبق عبر ذاكرة تخزين مؤقت LRU لـ Zstandard.
- **معاينة ثلاثية الأبعاد وتحكم WASD + ماوس**: محرك عرض PBR لـ 26 إصدارا رسميا من وحدات التحكم مع وضع كاميرا معزول لـ WASD والماوس عبر Raw Input.
- **قاعدة ملفات تعريف GameFix**: أكثر من 355 ملف ضبط تلقائي لدقة المعالج والرسوميات وحماية ذاكرة VRAM على الهواتف والحاسوب.

قم بتنزيل مثبت Setup.exe أو الأرشيف المحمول لنظام Windows أو حزمة APK المناسبة لنظام Android ARM64 من GitHub Releases وأضف مفاتيح prod.keys والنظام.

</div>

</details>

<details>
<summary><strong>हिन्दी</strong></summary>

<div>

**Vulkan 1.4, NCE और Dynarmic JIT पर आधारित Windows x64 और Android ARM64 के लिए क्रॉस-प्लेटफॉर्म Nintendo Switch और Switch 2 एमुलेटर।**

- **4-घटक Vulkan GPL पाइपलाइन**: बैकग्राउंड LTO, Turnip, PanVK, Xclipse, AMD FSR/CAS, Qualcomm SGSR और 74 RetroArch शेडर्स के साथ तेज ग्राफिक्स रेंडरिंग।
- **Switch और Switch 2 आर्किटेक्चर**: Android ARM64 पर Dynarmic JIT और NCE, साथ ही Tegra T239 (Ampere), SM 8.7 माइक्रोकोड अनुवाद और pl:u फॉन्ट सेवा का समर्थन।
- **NSZ / NCZ / XCZ और .nup की स्ट्रीमिंग**: Zstandard रिंग LRU कैश के जरिए बिना पहले अनपैक किए सीधे कंप्रेस्ड गेम्स, अपडेट और DLC चलाना।
- **3D PBR कंट्रोलर प्रीव्यू और WASD + माउस**: 26 आधिकारिक Nintendo संस्करणों का Z-buffer रेंडरर और आइसोलेटेड Raw Input WASD + माउस कैमरा मोड।
- **GameFix ऑटो-प्रोफाइल डेटाबेस**: GPU/CPU सटीकता, Android VRAM गार्बेज कलेक्शन और Bluetooth वाइब्रेशन सुरक्षा के लिए 355+ स्वचालित प्रोफाइल।

GitHub Releases से Windows के लिए Setup.exe या पोर्टेबल ZIP, या Android ARM64 के लिए उपयुक्त APK डाउनलोड करें और prod.keys व फर्मवेयर जोड़ें।

</div>

</details>

<details>
<summary><strong>বাংলা</strong></summary>

<div>

**Vulkan 1.4, NCE এবং Dynarmic JIT ভিত্তিক Windows x64 ও Android ARM64-এর জন্য ক্রস-প্ল্যাটফর্ম Nintendo Switch ও Switch 2 এমুলেটর।**

- **উন্নত Vulkan গ্রাফিক্স পাইপলাইন**: Turnip, PanVK, AMD FSR/CAS, Qualcomm SGSR এবং ৭৪টি RetroArch শেডার সহ ৪-উপাদানের Vulkan GPL।
- **Switch ও Switch 2 আর্কিটেকচার**: Android ARM64-এর জন্য Dynarmic JIT ও NCE, সাথে Tegra T239 (Ampere) ও pl:u ফন্ট পরিষেবার সমর্থন।
- **কম্প্রেসড আর্কাইভ স্ট্রিমিং**: Zstandard রিং LRU ক্যাশের মাধ্যমে আগে থেকে আনপ্যাক না করেই সরাসরি NSZ, NCZ, XCZ ও .nup চালানো।
- **৩ডি কন্ট্রোলার প্রিভিউ ও WASD + মাউস**: ২৬টি অফিশিয়াল গেমপ্যাড সংস্করণের Z-buffer + PBR রেন্ডারার এবং Raw Input ভিত্তিক WASD ক্যামেরা মোড।
- **GameFix অটো-প্রোফাইল ডেটাবেস**: GPU/CPU নির্ভুলতা, Android VRAM গার্বেজ কালেকশন এবং Bluetooth স্থিতিশীলতার জন্য ৩৫৫+ স্বয়ংক্রিয় প্রোফাইল।

GitHub Releases থেকে Windows-এর জন্য Setup.exe বা পোর্টেবল ZIP এবং Android ARM64-এর জন্য উপযুক্ত APK ডাউনলোড করে prod.keys ও ফার্মওয়্যার যোগ করুন।

</div>

</details>

<details>
<summary><strong>日本語</strong></summary>

<div>

**Vulkan 1.4、NCE、Dynarmic JITを採用したWindows x64およびAndroid ARM64向けのクロスプラットフォームNintendo Switch / Switch 2エミュレーター。**

- **4コンポーネントVulkan GPLパイプライン**: バックグラウンドLTO、Turnip、PanVK、Xclipse、AMD FSR/CAS、Qualcomm SGSR、74種のRetroArchシェーダーに対応。
- **SwitchおよびSwitch 2アーキテクチャ**: Android ARM64向けDynarmic JITとNCEに加え、Tegra T239 (Ampere) 実装、SM 8.7変換、pl:uフォントサービスを搭載。
- **NSZ / NCZ / XCZおよび.nupのオンザフライ再生**: ZstandardリングLRUキャッシュにより、事前展開なしで圧縮ゲーム・更新データ・DLCを直接起動。
- **3D PBRコントローラー表示とWASD + マウス操作**: 26種の公式エディションをZバッファPBR描画し、Raw Inputによる独立したWASD + マウスカメラ操作を提供。
- **GameFixデータベース (355以上のプロファイル)**: GPU/CPU精度、Android向けVRAM回収、Bluetooth振動スロットリングを自動最適化。

GitHub ReleasesからWindows用のSetup.exeまたはポータブルZIP、あるいはAndroid ARM64向けの適切なAPKを入手し、prod.keysとファームウェアを設定してください。

</div>

</details>

<details>
<summary><strong>简体中文</strong></summary>

<div>

**基于 Vulkan 1.4、NCE 与 Dynarmic JIT 的 Windows x64 与 Android ARM64 跨平台 Nintendo Switch / Switch 2 模拟器。**

- **四组件 Vulkan GPL 管线**: 支持后台 LTO 快速链接、Qualcomm Turnip、ARM Mali PanVK、AMD FSR/CAS、Qualcomm SGSR 与 74 款 RetroArch 着色器。
- **Switch 与 Switch 2 架构**: 面向 Android ARM64 的 Dynarmic JIT 与 NCE 原生执行，集成 Tegra T239 (Ampere) 模拟、SM 8.7 翻译与 pl:u 字体服务。
- **NSZ / NCZ / XCZ 与 .nup 流式直读**: 借助 Zstandard 环形 LRU 缓存，无需预先解压即可直接运行游戏本体、更新与 DLC。
- **3D PBR 手柄预览与 WASD + 鼠标控制**: 具备 Z-buffer 体积渲染与 26 款任天堂官方外观，并提供基于 Raw Input 的独立 WASD + 鼠标视角模式。
- **GameFix 自动配置库 (355+ 方案)**: 自动调节 GPU/CPU 精度、Turnip drirc 参数、Android VRAM 垃圾回收与蓝牙手柄震动限流。

从 GitHub Releases 下载 Windows 版 Setup.exe 安装程序或便携 ZIP 包，或安装对应的 Android ARM64 APK 后导入 prod.keys 与固件即可开始使用。

</div>

</details>
