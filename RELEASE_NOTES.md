# STORM SWITCH 20.7.0
## Русский (RU)
- **Закрыты все 7 открытых задач GitHub (#111, #108, #105, #103, #100, #94, #87):** исправлена постраничная очистка I-cache в NCE при работе читов и ускорение/турбо/Dynarmic ARM64 (#111); автоинвалидация кэша шейдеров при смене `build_id` игры и профили Cricket 24 (#108); исправлен фокус и порог осей при маппинге геймпадов P1-P4, fallback триггеров `AXIS_BRAKE`/`AXIS_GAS` и отключение слотов (#105); корректный разбор `driverVersion` Intel Arc и отключение нестабильного `VK_EXT_descriptor_buffer` + проверка прошивки для Switch 2 (#103); профили Super Meat Boy/Forever, Sonic Origins Plus и обход `VK_GOOGLE_display_timing` на Adreno 61x (#100); сохранение пользовательского `TU_DEBUG` (`sysmem`), `.drirc` и кастомных драйверов Turnip от автоперезаписи (#94); профиль и одноразовый фикс Unravel Two `010099900B224000` с CPU NVDEC (#87).
- **Устранена бесконечная загрузка Amiibo (ПК и Android):** добавлена встроенная офлайн-база `amiibo_database.json` (932 записи, парсинг `3.35 мс`), стратегия мгновенного показа из кэша (Instant Cache-First SWR), единый путь `amiibo_cache.json`, жесткие таймауты (`setTransferTimeout`/`callTimeout`), watchdog, отключение HTTP/2, закрытие сокетов `.use {}`, очистка битого зеркала `www.amiiboapi.org/images` и замена мёртвого `amiiboapi.com`, кнопка обновления на ПК, ограничение `Semaphore(4)` и авто-тест `verify_amiibo_offline_and_online.py`.
- **Оптимизации Vulkan, фреймпейсинга, CPU/NCE и TBDR:** снят захват `submit_mutex` на время `wait_for_present` и включено ожидание для `FIFO_RELAXED`/`FIFO_LATEST_READY`; `Conductor` учитывает режимы `90/120/Auto` на Switch 1 и снижает холостой спам таймеров при разблокированном FPS; ограниченный spin tail `< 200 мкс` в `SpeedLimiter`; пул командных буферов расширен `4 -> 32`; тёплый staging-буфер на Switch 2; `condition_variable` вместо `sleep_for(200 мкс)` в `Scheduler::WaitForSubmission`; пропуск `GENERAL->GENERAL` барьеров для `STORE_OP_DONT_CARE` MSAA; динамический бюджет VRAM Switch 1 на Android (до 2048/3072 МиБ); быстрый путь `MRS` в NCE (`CNTVCT_EL0`/`TPIDRRO_EL0`/`CTR_EL0`); привязка потоков GPU и аудио к P-ядрам; порог `65%` для 1+X+Y big.LITTLE; термальный контроль Mali/Xclipse по `thermal_zone*/temp`.

## English (EN)
- **Resolved All 7 Open GitHub Issues (#111, #108, #105, #103, #100, #94, #87):** page-by-page NCE `InvalidateCacheRange` for cheats plus adaptive ARM64 Dynarmic cache and fast-forward/turbo fixes (#111); shader cache invalidation on game `build_id` change and Cricket 24 profile update (#108); Android physical controller mapping focus/baseline deadzone, `AXIS_BRAKE`/`AXIS_GAS` trigger fallback, and per-slot connect preservation (#105); Intel Arc Windows `driverVersion` decode, `VK_EXT_descriptor_buffer` workaround, and Switch 2 firmware check (#103); Super Meat Boy/Forever and Sonic Origins Plus profiles plus Adreno 61x `VK_GOOGLE_display_timing` bypass (#100); preserve user `TU_DEBUG` (`sysmem`), custom `.drirc`, and third-party Turnip drivers (#94); Unravel Two `010099900B224000` registry entry and CPU NVDEC self-heal (#87).
- **Fixed Amiibo Infinite Loading Regression (Desktop and Android):** bundled offline `amiibo_database.json` (932 entries, `3.35 ms` parse) in Android assets and Qt `yuzu.qrc`, implemented Instant Cache-First SWR, unified `amiibo_cache.json`, hard timeouts (`setTransferTimeout`/`callTimeout`), watchdog timers, HTTP/2 disabled, OkHttp `.use {}`, removed dead `amiiboapi.com` and 404 `www.amiiboapi.org/images`, added Desktop refresh button, `Semaphore(4)` image throttling, and `verify_amiibo_offline_and_online.py`.
- **Vulkan, Frame Pacing, CPU/NCE, and TBDR Upgrades:** unlocked `submit_mutex` before `wait_for_present` (also supporting `FIFO_RELAXED`/`FIFO_LATEST_READY`); `Conductor` honors `90/120/Auto` on Switch 1 and caps unlocked VSync ticks at ~240 Hz; bounded `< 200 us` spin tail in single-core `SpeedLimiter`; command pool raised `4 -> 32`; warm upload staging buffer on Switch 2; CV wakeup in `Scheduler::WaitForSubmission`; skipped `GENERAL->GENERAL` barriers on `STORE_OP_DONT_CARE` MSAA attachments; RAM-scaled Android S1 VRAM budget (up to 2048/3072 MiB); fast-path NCE `MRS` decode; P-core affinity for GPU and audio renderer threads; 65% threshold for 1+X+Y big.LITTLE; Mali/Xclipse `thermal_zone` throttling fallback.

## Español (ES)
- **Resueltos 7 issues (#111, #108, #105, #103, #100, #94, #87):** NCE cheats/turbo, invalidación de caché por `build_id`, mapeo de mandos Android P1-P4, Intel Arc/Switch 2 firmware, perfiles SMB/Sonic/Adreno 61x, preservación de `TU_DEBUG` Turnip y corrección de Unravel Two.
- **Amiibo instantáneo (PC y Android):** base offline integrada (932 entradas, `3.35 ms`), SWR cache-first, timeouts estrictos, mirrors corregidos y pruebas automáticas.
- **Vulkan, pacing, CPU/NCE y TBDR:** `submit_mutex` liberado antes de `wait_for_present`, `Conductor` 90/120/Auto, pool de comandos 32, CV en scheduler, VRAM dinámica Android S1, ruta rápida `MRS` en NCE, afinidad P-core y guardia térmica Mali/Xclipse.

## Français (FR)
- **7 issues résolus (#111, #108, #105, #103, #100, #94, #87) :** NCE cheats/turbo, invalidation shader par `build_id`, mapping manettes Android P1-P4, Intel Arc/firmware Switch 2, profils SMB/Sonic/Adreno 61x, préservation `TU_DEBUG` Turnip et correctif Unravel Two.
- **Amiibo instantané (PC et Android) :** base hors-ligne intégrée (932 entrées, `3.35 ms`), SWR cache-first, timeouts stricts, miroirs corrigés et tests automatisés.
- **Vulkan, pacing, CPU/NCE et TBDR :** `submit_mutex` libéré avant `wait_for_present`, `Conductor` 90/120/Auto, pool de commandes 32, CV scheduler, VRAM dynamique Android S1, chemin rapide `MRS` NCE, affinité P-core et protection thermique Mali/Xclipse.

## Deutsch (DE)
- **Alle 7 Issues behoben (#111, #108, #105, #103, #100, #94, #87):** NCE-Cheats/Turbo, Shader-Cache-Invalidierung per `build_id`, Android-Controller-Mapping P1-P4, Intel Arc/Switch-2-Firmware, SMB/Sonic/Adreno-61x-Profile, Erhalt von Turnip-`TU_DEBUG` und Unravel-Two-Fix.
- **Amiibo Sofortladung (PC und Android):** gebündelte Offline-DB (932 Einträge, `3.35 ms`), SWR-Cache-First, harte Timeouts, bereinigte Mirrors und Tests.
- **Vulkan, Pacing, CPU/NCE und TBDR:** `submit_mutex` vor `wait_for_present` gelöst, `Conductor` 90/120/Auto, Command-Pool 32, Scheduler-CV, dynamisches Android-S1-VRAM, schneller NCE-`MRS`-Pfad, P-Core-Affinität und Mali/Xclipse-Thermalschutz.

## Italiano (IT)
- **Risolti 7 issue (#111, #108, #105, #103, #100, #94, #87):** cheat/turbo NCE, invalidazione shader per `build_id`, mappatura controller Android P1-P4, Intel Arc/firmware Switch 2, profili SMB/Sonic/Adreno 61x, preservazione `TU_DEBUG` Turnip e fix Unravel Two.
- **Amiibo istantaneo (PC e Android):** database offline integrato (932 voci, `3.35 ms`), SWR cache-first, timeout rigorosi, mirror corretti e test automatici.
- **Vulkan, pacing, CPU/NCE e TBDR:** `submit_mutex` rilasciato prima di `wait_for_present`, `Conductor` 90/120/Auto, command pool 32, CV scheduler, VRAM dinamica Android S1, percorso rapido `MRS` NCE, affinità P-core e guardia termica Mali/Xclipse.

## Português (PT-BR)
- **Resolvidas 7 issues (#111, #108, #105, #103, #100, #94, #87):** cheats/turbo NCE, invalidação de shader por `build_id`, mapeamento de controles Android P1-P4, Intel Arc/firmware Switch 2, perfis SMB/Sonic/Adreno 61x, preservação de `TU_DEBUG` Turnip e correção de Unravel Two.
- **Amiibo instantâneo (PC e Android):** base offline embutida (932 itens, `3.35 ms`), SWR cache-first, timeouts rígidos, espelhos corrigidos e testes.
- **Vulkan, pacing, CPU/NCE e TBDR:** `submit_mutex` liberado antes de `wait_for_present`, `Conductor` 90/120/Auto, command pool 32, CV no scheduler, VRAM dinâmica Android S1, caminho rápido `MRS` NCE, afinidade P-core e proteção térmica Mali/Xclipse.

## Bahasa Indonesia (ID)
- **7 issue selesai (#111, #108, #105, #103, #100, #94, #87):** cheat/turbo NCE, invalidasi shader `build_id`, pemetaan kontroler Android P1-P4, Intel Arc/firmware Switch 2, profil SMB/Sonic/Adreno 61x, proteksi `TU_DEBUG` Turnip, dan perbaikan Unravel Two.
- **Amiibo instan (PC & Android):** DB offline bawaan (932 entri, `3.35 ms`), SWR cache-first, timeout ketat, mirror diperbaiki, dan uji otomatis.
- **Vulkan, pacing, CPU/NCE & TBDR:** lepas `submit_mutex` sebelum `wait_for_present`, `Conductor` 90/120/Auto, command pool 32, CV scheduler, VRAM dinamis Android S1, jalur cepat `MRS` NCE, afinitas P-core, dan proteksi termal Mali/Xclipse.

## 日本語 (JA)
- **7件の Issue を修正 (#111, #108, #105, #103, #100, #94, #87):** NCE チート/ターボ、`build_id` 変更時のシェーダーキャッシュ無効化、Android コントローラー割当 P1-P4、Intel Arc/Switch 2 ファームウェア、SMB/Sonic/Adreno 61x プロファイル、Turnip `TU_DEBUG` 保持、Unravel Two 修正。
- **Amiibo 即時読み込み (PC/Android):** 内蔵オフライン DB (932件、`3.35 ms`)、SWR キャッシュ優先、厳格タイムアウト、ミラー修正、検証テスト追加。
- **Vulkan・pacing・CPU/NCE・TBDR:** `wait_for_present` 前の `submit_mutex` 解放、`Conductor` 90/120/Auto、コマンドプール 32、スケジューラ CV、Android S1 動的 VRAM、NCE `MRS` 高速パス、Pコア固定、Mali/Xclipse 温度制御。

## 한국어 (KO)
- **7개 이슈 해결 (#111, #108, #105, #103, #100, #94, #87):** NCE 치트/터보, `build_id` 변경 시 셰이더 캐시 무효화, Android 컨트롤러 매핑 P1-P4, Intel Arc/Switch 2 펌웨어, SMB/Sonic/Adreno 61x 프로필, Turnip `TU_DEBUG` 유지, Unravel Two 수정.
- **Amiibo 즉시 로딩 (PC/Android):** 내장 오프라인 DB (932개, `3.35 ms`), SWR 캐시 우선, 엄격한 타임아웃, 미러 정리, 자동 테스트.
- **Vulkan, 페이싱, CPU/NCE, TBDR:** `wait_for_present` 전 `submit_mutex` 해제, `Conductor` 90/120/Auto, 커맨드 풀 32, 스케줄러 CV, Android S1 동적 VRAM, NCE `MRS` 빠른 경로, P코어 할당, Mali/Xclipse 발열 보호.

## 简体中文 (ZH-Hans)
- **修复全部 7 个 Issue (#111, #108, #105, #103, #100, #94, #87)：** NCE 金手指/加速、`build_id` 变更自动失效着色器缓存、Android 手柄 P1-P4 映射、Intel Arc/Switch 2 固件检测、SMB/Sonic/Adreno 61x 配置、保留 Turnip `TU_DEBUG` 与 Unravel Two 修复。
- **修复 Amiibo 无限加载 (PC 与 Android)：** 内置离线数据库 (932 条，`3.35 ms`)、SWR 缓存优先、硬超时、修复镜像源并添加自动化验证脚本。
- **Vulkan、帧节奏、CPU/NCE 与 TBDR 优化：** 在 `wait_for_present` 前释放 `submit_mutex`、`Conductor` 支持 90/120/Auto、命令池扩至 32、调度器改用 CV、Android S1 动态 VRAM、NCE `MRS` 快速路径、GPU/音频绑定 P 核及 Mali/Xclipse 温控保护。

## हिन्दी (HI)
- **सभी 7 GitHub Issue ठीक (#111, #108, #105, #103, #100, #94, #87):** NCE चीट्स/टर्बो, `build_id` बदलने पर शेडर कैश इनवैलिडेशन, Android कंट्रोलर मैपिंग P1-P4, Intel Arc/Switch 2 फर्मवेयर, SMB/Sonic/Adreno 61x प्रोफाइल, Turnip `TU_DEBUG` सुरक्षा और Unravel Two सुधार।
- **Amiibo त्वरित लोडिंग (PC और Android):** इनबिल्ट ऑफलाइन DB (932 प्रविष्टियाँ, `3.35 ms`), SWR कैश-फर्स्ट, सख्त टाइमआउट, सही मिरर और ऑटो-टेस्ट।
- **Vulkan, पेसिंग, CPU/NCE और TBDR:** `wait_for_present` से पहले `submit_mutex` अनलॉक, `Conductor` 90/120/Auto, कमांड पूल 32, शेड्यूलर CV, Android S1 डायनामिक VRAM, NCE `MRS` फास्ट-पाथ, P-कोर एफिनिटी और Mali/Xclipse थर्मल गार्ड।
