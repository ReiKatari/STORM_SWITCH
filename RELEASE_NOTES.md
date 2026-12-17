# STORM SWITCH 20.2.0
## Русский (RU)
- **Расширенная архитектура Nintendo Switch 2 (Tegra T239 / Ampere SM 8.7):** добавлены декодер 128-байтных заголовков шейдеров SM 8.7 (`ampere_sm87_ext.h`), трекер переполнения 36-битных адресов GPU >= 64 ГБ (`nx2.h`), декодер видеопотоков 10-bit HDR (`P010` / `Rgb10A2`), поддержка `nvhost_ofa`, расширения HID/GSV/системных настроек NX2, модули `nx2_upscaler.h` и `nx2_compression.h`, кэширование типа программ `.nup` (`IsSwitch2ProgramCached`), профили ОЗУ 10 ГБ и 12 ГБ в `GameFixDialog`, кнопки Switch 2 в настройках ввода и сортировка с приоритетом Switch 2 на Android (`Switch2SettingsRegistry.kt`, `Switch2GameHelper.kt`).
- **Графический стек Vulkan и производительность:** добавлена поддержка Mesh Shaders (`DrawMeshTasksEXT`), расширены таблицы совместимости форматов глубины/трафарета и цвета, внедрена защита от зависаний компиляции конвейеров (`timed_out_pipelines`), обновлены структуры кэша конвейеров (`nx2_abi_compat`, `NativeEnvExtra`), улучшен адаптивный масштабатор разрешения (`DynamicPerformanceScaler`, пороги 40/120 FPS и минимум `0.25x`) и целевая частота кадров для генерации кадров на Android.
- **Предпросмотр шейдеров RetroArch, GameBanana и Amiibo:** добавлено живое превью всех 74 шейдеров RetroArch (~15 FPS) с разделяемой панелью, верифицированный каталог ID игр GameBanana (включая Switch 2 тайтлы) с User-Agent `STORM-SWITCH-Client/20.2.0` и обновлённая база Amiibo (*Mario Kart World*, *Donkey Kong Bananza*, *Kirby Air Riders*, *Metroid Prime 4: Beyond*, *Hyrule Warriors*).
- **Сжатие `FSSystem`, интерфейс и сборка:** добавлена декомпрессия Zstandard в `fssystem_compression_configuration.cpp`, оптимизировано адаптивное обновление статус-бара (`ScheduleStatusBarResponsiveUpdate`), обновлены каталог **STORM GAMES WORLD**, все 13 локализаций Qt, все 11 тем оформления и защита `sign_binaries.ps1` от захвата установщика в портативные архивы.

## English (EN)
- **Expanded Nintendo Switch 2 (Tegra T239 / Ampere SM 8.7) Support:** added 128-byte SM 8.7 shader header decoder (`ampere_sm87_ext.h`), sparse 36-bit+ (>= 64 GiB) GPU address overflow tracking (`nx2.h`), 10-bit HDR video decoder (`P010` / `Rgb10A2`), `nvhost_ofa`, NX2 HID/GSV/system settings extensions, `nx2_upscaler.h` and `nx2_compression.h`, cached `.nup` Switch 2 program detection, 10 GB / 12 GB RAM profiles, Switch 2 controller mapping, and Android Switch 2 priority sorting (`Switch2SettingsRegistry.kt`, `Switch2GameHelper.kt`).
- **Vulkan Graphics Stack & Performance:** added Mesh Shaders (`DrawMeshTasksEXT`), expanded depth/stencil/color format fallback tables, pipeline timeout guard (`timed_out_pipelines`), updated pipeline cache structures (`nx2_abi_compat`, `NativeEnvExtra`), tuned `DynamicPerformanceScaler` (40/120 FPS thresholds, `0.25x` floor), and Android frame-generation target surface rate handling.
- **RetroArch Shader Preview, GameBanana & Amiibo:** added live ~15 FPS preview across all 74 RetroArch shaders with `QSplitter`, verified GameBanana game ID catalog (including Switch 2 titles) with `STORM-SWITCH-Client/20.2.0`, and new Amiibo entries (*Mario Kart World*, *Donkey Kong Bananza*, *Kirby Air Riders*, *Metroid Prime 4: Beyond*, *Hyrule Warriors*).
- **FSSystem Compression, UI & Packaging:** added Zstandard decompression in `fssystem_compression_configuration.cpp`, responsive status bar scheduling (`ScheduleStatusBarResponsiveUpdate`), updated **STORM GAMES WORLD** catalog UI, all 13 Qt locales, 11 themes, and `sign_binaries.ps1` packaging guard.

## Español (ES)
- **Soporte ampliado de Nintendo Switch 2 (Tegra T239 / Ampere SM 8.7):** decodificador de cabeceras SM 8.7 de 128 bytes, seguimiento de direcciones GPU >= 64 GiB, decodificador de vídeo HDR de 10 bits (`P010` / `Rgb10A2`), `nvhost_ofa`, perfiles de 10 GB / 12 GB de RAM y ordenación prioritaria Switch 2 en Android.
- **Pila gráfica Vulkan y rendimiento:** soporte de Mesh Shaders (`DrawMeshTasksEXT`), protección contra bloqueos de pipelines, escalador dinámico de resolución (`0.25x` mínimo) y frecuencia objetivo para generación de fotogramas en Android.
- **Vista previa de shaders RetroArch, GameBanana y Amiibo:** vista previa en tiempo real de 74 shaders RetroArch (~15 FPS), catálogo verificado de GameBanana y nuevos Amiibo de Switch 2.
- **Compresión FSSystem e interfaz:** descompresión Zstandard en `fssystem_compression_configuration.cpp`, barra de estado adaptable, catálogo **STORM GAMES WORLD**, 13 idiomas y 11 temas actualizados.

## Français (FR)
- **Prise en charge étendue de la Nintendo Switch 2 (Tegra T239 / Ampere SM 8.7) :** décodeur d'en-têtes SM 8.7 sur 128 octets, suivi des adresses GPU >= 64 Gio, décodage vidéo HDR 10 bits (`P010` / `Rgb10A2`), `nvhost_ofa`, profils mémoire 10 Go / 12 Go et tri prioritaire Switch 2 sur Android.
- **Pile Vulkan et performances :** prise en charge des Mesh Shaders (`DrawMeshTasksEXT`), protection contre les timeouts de pipeline, mise à l'échelle dynamique (`0.25x` min.) et fréquence cible de génération d'images sur Android.
- **Aperçu des shaders RetroArch, GameBanana et Amiibo :** aperçu en direct de 74 shaders RetroArch (~15 FPS), catalogue GameBanana vérifié et nouveaux Amiibo Switch 2.
- **Compression FSSystem et interface :** décompression Zstandard dans `fssystem_compression_configuration.cpp`, barre d'état réactive, catalogue **STORM GAMES WORLD**, 13 langues et 11 thèmes mis à jour.

## Deutsch (DE)
- **Erweiterte Nintendo Switch 2 Unterstützung (Tegra T239 / Ampere SM 8.7):** 128-Byte-SM-8.7-Shader-Header-Decoder, Tracking für GPU-Adressen >= 64 GiB, 10-Bit-HDR-Videodecodierung (`P010` / `Rgb10A2`), `nvhost_ofa`, 10 GB / 12 GB RAM-Profile und Switch-2-Sortierung unter Android.
- **Vulkan-Grafikstack und Leistung:** Mesh Shaders (`DrawMeshTasksEXT`), Schutz vor Pipeline-Timeouts, dynamische Auflösungsskalierung (`0.25x` Minimum) und Zielbildrate für Frame Generation unter Android.
- **RetroArch-Shader-Vorschau, GameBanana und Amiibo:** Echtzeit-Vorschau für 74 RetroArch-Shader (~15 FPS), verifizierter GameBanana-Katalog und neue Switch-2-Amiibo.
- **FSSystem-Kompression und UI:** Zstandard-Dekomprimierung in `fssystem_compression_configuration.cpp`, reaktive Statusleiste, **STORM GAMES WORLD**-Katalog, alle 13 Sprachen und 11 Designs aktualisiert.

## Italiano (IT)
- **Supporto esteso Nintendo Switch 2 (Tegra T239 / Ampere SM 8.7):** decodificatore header shader SM 8.7 a 128 byte, tracciamento indirizzi GPU >= 64 GiB, decoder video HDR 10 bit (`P010` / `Rgb10A2`), `nvhost_ofa`, profili RAM 10 GB / 12 GB e ordinamento prioritario Switch 2 su Android.
- **Stack Vulkan e prestazioni:** supporto Mesh Shaders (`DrawMeshTasksEXT`), protezione timeout pipeline, scaling dinamico della risoluzione e frequenza target Frame Generation su Android.
- **Anteprima shader RetroArch, GameBanana e Amiibo:** anteprima live per 74 shader RetroArch (~15 FPS), catalogo GameBanana verificato e nuovi Amiibo Switch 2.
- **Compressione FSSystem e interfaccia:** decompressione Zstandard, barra di stato adattiva, catalogo **STORM GAMES WORLD**, 13 lingue e 11 temi aggiornati.

## Português (PT-BR)
- **Suporte expandido ao Nintendo Switch 2 (Tegra T239 / Ampere SM 8.7):** decodificador de cabeçalhos SM 8.7 de 128 bytes, rastreamento de endereços GPU >= 64 GiB, vídeo HDR 10-bit (`P010` / `Rgb10A2`), `nvhost_ofa`, perfis de 10 GB / 12 GB de RAM e ordenação prioritária Switch 2 no Android.
- **Vulkan e desempenho:** suporte a Mesh Shaders (`DrawMeshTasksEXT`), proteção contra timeout de pipelines, escalonamento dinâmico de resolução e taxa alvo de geração de quadros no Android.
- **Pré-visualização de shaders RetroArch, GameBanana e Amiibo:** pré-visualização ao vivo de 74 shaders RetroArch (~15 FPS), catálogo GameBanana verificado e novos Amiibo do Switch 2.
- **Compressão FSSystem e interface:** descompressão Zstandard, barra de status responsiva, catálogo **STORM GAMES WORLD**, 13 idiomas e 11 temas atualizados.

## Bahasa Indonesia (ID)
- **Dukungan Nintendo Switch 2 yang diperluas (Tegra T239 / Ampere SM 8.7):** dekoder header shader SM 8.7 128-byte, pelacakan alamat GPU >= 64 GiB, dekoder video HDR 10-bit (`P010` / `Rgb10A2`), `nvhost_ofa`, profil RAM 10 GB / 12 GB, dan urutan prioritas Switch 2 di Android.
- **Grafis Vulkan dan performa:** dukungan Mesh Shaders (`DrawMeshTasksEXT`), perlindungan timeout pipeline, penskalaan resolusi dinamis, dan target frame rate untuk Frame Generation di Android.
- **Pratinjau shader RetroArch, GameBanana, dan Amiibo:** pratinjau langsung 74 shader RetroArch (~15 FPS), katalog GameBanana terverifikasi, dan entri Amiibo Switch 2 baru.
- **Kompresi FSSystem dan UI:** dekompresi Zstandard, pembaruan bilah status responsif, katalog **STORM GAMES WORLD**, 13 bahasa, dan 11 tema diperbarui.

## 日本語 (JA)
- **Nintendo Switch 2 (Tegra T239 / Ampere SM 8.7) 対応強化:** 128バイト SM 8.7 シェーダーヘッダーデコーダー、64 GiB 以上の GPU アドレス追跡、10-bit HDR 映像デコード (`P010` / `Rgb10A2`)、`nvhost_ofa`、10 GB / 12 GB メモリプロファイル、Android での Switch 2 優先ソートを追加。
- **Vulkan とパフォーマンス:** Mesh Shaders (`DrawMeshTasksEXT`) 対応、パイプラインタイムアウト保護、動的解像度スケーラー調整 (`0.25x` 下限)、Android フレーム生成ターゲットレート対応を実装。
- **RetroArch シェーダープレビュー、GameBanana、Amiibo:** 全74種の RetroArch シェーダーのリアルタイムプレビュー (~15 FPS)、検証済み GameBanana ゲームIDカタログ、Switch 2 新作 Amiibo を追加。
- **FSSystem 圧縮と UI:** Zstandard 解凍対応、レスポンシブなステータスバー更新、**STORM GAMES WORLD** カタログ、全13言語・11テーマを更新。

## 한국어 (KO)
- **Nintendo Switch 2 (Tegra T239 / Ampere SM 8.7) 지원 확장:** 128바이트 SM 8.7 셰이더 헤더 디코더, 64 GiB 이상 GPU 주소 추적, 10비트 HDR 비디오 디코더 (`P010` / `Rgb10A2`), `nvhost_ofa`, 10 GB / 12 GB RAM 프로필 및 Android Switch 2 우선 정렬 추가.
- **Vulkan 그래픽 및 성능:** Mesh Shaders (`DrawMeshTasksEXT`) 지원, 파이프라인 타임아웃 보호, 동적 해상도 스케일러 개선 (`0.25x` 하한) 및 Android 프레임 생성 목표 주사율 지원.
- **RetroArch 셰이더 미리보기, GameBanana 및 Amiibo:** 74개 RetroArch 셰이더 실시간 미리보기 (~15 FPS), 검증된 GameBanana 카탈로그 및 Switch 2 Amiibo 항목 추가.
- **FSSystem 압축 및 UI:** Zstandard 압축 해제 지원, 반응형 상태 표시줄 업데이트, **STORM GAMES WORLD** 카탈로그, 13개 언어 및 11개 테마 업데이트.

## 简体中文 (ZH-Hans)
- **全面扩展 Nintendo Switch 2 (Tegra T239 / Ampere SM 8.7) 支持:** 新增 128 字节 SM 8.7 着色器头解码器、64 GiB 以上 GPU 地址溢出追踪、10-bit HDR 视频解码 (`P010` / `Rgb10A2`)、`nvhost_ofa`、10 GB / 12 GB 内存配置及 Android 端 Switch 2 优先排序。
- **Vulkan 图形栈与性能优化:** 支持 Mesh Shaders (`DrawMeshTasksEXT`)、管线超时保护、动态分辨率缩放微调 (`0.25x` 下限) 以及 Android 帧生成目标帧率控制。
- **RetroArch 着色器预览、GameBanana 与 Amiibo:** 新增 74 款 RetroArch 着色器实时预览 (~15 FPS)、已验证的 GameBanana 游戏 ID 目录与 Switch 2 新版 Amiibo 数据。
- **FSSystem 压缩与界面:** 新增 Zstandard 解压支持、自适应状态栏更新、**STORM GAMES WORLD** 目录界面以及全部 13 种语言和 11 套主题更新。

## हिन्दी (HI)
- **विस्तारित Nintendo Switch 2 (Tegra T239 / Ampere SM 8.7) समर्थन:** 128-बाइट SM 8.7 शेडर हेडर डिकोडर, 64 GiB+ GPU पता ट्रैकिंग, 10-बिट HDR वीडियो डिकोडर (`P010` / `Rgb10A2`), `nvhost_ofa`, 10 GB / 12 GB RAM प्रोफाइल और Android पर Switch 2 प्राथमिकता क्रम जोड़ा गया।
- **Vulkan ग्राफिक्स और प्रदर्शन:** Mesh Shaders (`DrawMeshTasksEXT`) समर्थन, पाइपलाइन टाइमआउट सुरक्षा, डायनामिक रिज़ॉल्यूशन स्केलर सुधार और Android फ्रेम जेनरेशन लक्ष्य दर समर्थन।
- **RetroArch शेडर पूर्वावलोकन, GameBanana और Amiibo:** सभी 74 RetroArch शेडर्स का लाइव पूर्वावलोकन (~15 FPS), सत्यापित GameBanana कैटलॉग और नए Switch 2 Amiibo।
- **FSSystem संपीड़न और UI:** Zstandard डीकम्प्रेशन, रिस्पॉन्सिव स्टेटस बार, **STORM GAMES WORLD** कैटलॉग, सभी 13 भाषाएं और 11 थीम अपडेट की गईं।
