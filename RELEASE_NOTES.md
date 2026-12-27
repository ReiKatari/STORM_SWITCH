# STORM SWITCH 20.13.0
## Русский (RU)
- **Радикальная оптимизация для старых и 3-4 ГБ Android-устройств (SM-A075F / Helio G99 MT6789 / Mali-G57 MC2):** устранён принудительный перевод ASTC в BC3 на ARM Mali (теперь используется нативный аппаратный ASTC с 4-6x меньшим расходом VRAM и 0 затрат на декодирование); на 2-ядерных Mali-G57 MC2 тяжёлый 2-проходный FSR заменён на однопроходный SGSR/Bilinear и `VSyncMode::FifoRelaxed` (устраняет обвал 60->15->12 FPS); исправлено определение PowerVR; убрана принудительная блокировка частот `setSustainedPerformanceMode(true)` при старте; выделена чистая привязка 2x Cortex-A76 на 2+6 SoC (`thread.cpp`); урезаны лимиты `TextureCache` (256/448 MiB), `BufferCache` (128/256 MiB), Vulkan VRAM floor (512 MiB) и Switch 2 layout (4 GiB) на устройствах <= 4 ГБ; добавлены `YuzuApplication.onTrimMemory`/`onLowMemory` для защиты от LMKD; переводчик (`GameTranslatorManager` + ML Kit OCR + TTS) переведён на полностью ленивую загрузку с 64-битным dHash-фильтром кадров (0 МБ ОЗУ в простое).
- **Чистый Android HUD без перекрытия диалогов:** исправлен сдвиг таблицы `ResolutionSetup` (`0.25X`/`0.50X`/`0.75X`/`1.0X`), убрано дублирование модели GPU (`Mali-G57 MC2`) и вывод сырого `N/A`, убрано пересоздание `layoutParams` каждую секунду, строка нагрузки плотно прижата под строкой SoC с тенью текста (больше не наползает на субтитры) и разблокирована кнопка автокоррекции при просадке `<22 FPS` и `>=85% ОЗУ`.
- **Графическая стабильность Vulkan и 1X-6X производительность:** устранён вызов `vkCmdPipelineBarrier2`/`vkQueueSubmit2` при отключённой фиче `synchronization2` на Mali (`VUID-03848`); возвращён лимит `sets_per_pool = 64` на Mali (`vk_descriptor_pool.cpp`); промежуточные буферы `FSR2`, `FXAA` и `SMAA` переведены на 32-bpp на мобильных/встроенных GPU (вдвое меньше VRAM и полосы памяти при сохранении 8-битной альфы для `SMAA::Blend`); атомарная запись `SaveStaticPipelineCache` (`.tmp` + rename); очистка состояния Switch 2 (`Nx2Clear*`) в деструкторе рендерера; `#pragma once` перенесён выше `#include` в `gpu.h`.
- **База автофиксов `GameFixDatabase` (356 профилей):** исправлено автоопределение вендора GPU (`mali`/`adreno`/`xclipse`) и слияние `vendorOverrides` (активированы все 14 Mali-оверрайдов), защищены homebrew Title ID от коллизий маски `~0x1FFF`, добавлен оптимизированный профиль *Ys IX: Monstrum Nox* (`010099F0138D2000` и региональные ID).
- **Аудио, память, ввод, Switch 2 и 3D-контроллер:** исправлен порядок `CoUninitialize()` в `cubeb_sink.cpp`, добавлен авто-`NullSink` при `STORM_QA_SILENT_BG=1`/`SDL_AUDIODRIVER=dummy`, плавная кривая громкости >100% + soft-knee лимитер 5.1->2.0; исправлен возврат `false` в `Memory::WriteExclusive*` при `nullptr` и TBI/overflow проверки в `IsValidVirtualAddressRange`; добавлена защита от `nullptr` в `SDLDriver::SetVibration`; открыта передача кнопок Switch 2 `C / GL / GR` в `npad.cpp`; добавлен откат sysfs и уважение `eco_thermal_mode` в `vk_turbo_mode.cpp`; подняты центральные кнопки 3D-контроллера (`-`, `+`, `Capture`, `Home`, `C`) над куполом корпуса.

## English (EN)
- **Major Optimization for Legacy & 3-4 GB Android Devices (SM-A075F / Helio G99 MT6789 / Mali-G57 MC2):** stopped forcing ASTC->BC3 recompression on ARM Mali GPUs (restoring native hardware ASTC for 4-6x lower VRAM and zero decode overhead); switched budget Mali-G57 MC2 from heavy 2-pass FSR to single-pass SGSR/Bilinear and `FifoRelaxed` VSync (eliminating 60->15->12 FPS lockstep drops); fixed PowerVR detection; removed unconditional `setSustainedPerformanceMode(true)` clock throttling on startup; kept 2x Cortex-A76 performance cores pure on 2+6 SoCs (`thread.cpp`); added 4 GB Android memory caps for `TextureCache` (256/448 MiB), `BufferCache` (128/256 MiB), Vulkan VRAM floor (512 MiB), and Switch 2 layout (4 GiB); added `YuzuApplication.onTrimMemory`/`onLowMemory` LMKD protection; made `GameTranslatorManager` (ML Kit OCR + TTS) strictly lazy with 64-bit dHash frame-skip (0 MB idle RAM).
- **Clean Non-Overlapping Android HUD:** fixed `ResolutionSetup` scale table (`0.25X`/`0.50X`/`0.75X`/`1.0X`), deduplicated GPU model names, hid raw `N/A` firmware strings, stopped per-second `layoutParams` churn, stacked Load tightly under SoC with drop shadow (zero dialogue overlap), and enabled the Auto-Correction prompt on `<22 FPS` + `>=85% RAM`.
- **Vulkan Graphics Fixes & 1X-6X Performance:** nulled `vkCmdPipelineBarrier2`/`vkQueueSubmit2` when `synchronization2` is disabled on Mali (`VUID-03848`); restored `sets_per_pool = 64` on Mali; switched `FSR2`, `FXAA`, and `SMAA` intermediate buffers to 32-bpp on TBDR/integrated GPUs (preserving 8-bit alpha for `SMAA::Blend`); made `SaveStaticPipelineCache` atomic; ensured `Nx2Clear*` on renderer teardown; fixed `#pragma once` ordering in `gpu.h`.
- **GameFixDatabase (356 Profiles):** fixed live GPU vendor auto-detection and `vendorOverrides` merging (enabling all 14 Mali overrides), protected homebrew IDs from `~0x1FFF` collisions, and added an optimized *Ys IX: Monstrum Nox* profile (`010099F0138D2000` + regional IDs).
- **Audio, Memory, Input, Switch 2 & 3D Controller:** fixed premature `CoUninitialize()` in `cubeb_sink.cpp`, added automatic `NullSink` for `STORM_QA_SILENT_BG=1`/`SDL_AUDIODRIVER=dummy`, smooth >100% volume + soft-knee 5.1->2.0 limiter; fixed `WriteExclusive*` nullptr return & TBI/overflow checks in `memory.cpp`; added `if (!joystick)` crash guard in `SDLDriver::SetVibration`; passed Switch 2 `C / GL / GR` bits in `npad.cpp`; added sysfs rollback and `eco_thermal_mode` check in `vk_turbo_mode.cpp`; lifted Pro/Switch 2 center buttons flush above the 3D controller dome.

## Español (ES)
- **Optimización para dispositivos Android antiguos y de 3-4 GB (Mali-G57 MC2 / Helio G99):** ASTC nativo por hardware en Mali, SGSR/Bilinear y `FifoRelaxed`, límites de RAM de 4 GB + `onTrimMemory`, afinidad 2x A76, ML Kit OCR bajo demanda con dHash y HUD compacto sin solapamiento.
- **Vulkan, GameFix (356 perfiles), Audio, Switch 2 y Mando 3D:** corrección de `synchronization2`/`sets_per_pool` en Mali, buffers 32-bpp en FSR2/FXAA/SMAA, perfil *Ys IX* y `vendorOverrides`, limitador de audio 5.1->2.0, `WriteExclusive`/TBI, botones `C/GL/GR` y rollback sysfs.

## Français (FR)
- **Optimisation Android 3-4 Go et Mali-G57 MC2 (Helio G99) :** ASTC matériel natif sur Mali, SGSR/Bilinear et `FifoRelaxed`, quotas RAM 4 Go + `onTrimMemory`, affinité 2x A76, OCR ML Kit paresseux avec dHash et HUD sans chevauchement.
- **Vulkan, GameFix (356 profils), Audio, Switch 2 et Manette 3D :** correctifs `synchronization2`/`sets_per_pool`, buffers 32-bpp FSR2/FXAA/SMAA, profil *Ys IX* + `vendorOverrides`, limiteur audio 5.1->2.0, `WriteExclusive`/TBI, boutons `C/GL/GR` et restauration sysfs.

## Deutsch (DE)
- **Optimierung für ältere & 3-4-GB-Android-Geräte (Mali-G57 MC2 / Helio G99):** natives Hardware-ASTC auf Mali, SGSR/Bilinear & `FifoRelaxed`, 4-GB-RAM-Limits + `onTrimMemory`, 2x-A76-Affinität, Lazy-ML-Kit-OCR mit dHash und überlappungsfreies HUD.
- **Vulkan, GameFix (356 Profile), Audio, Switch 2 & 3D-Controller:** `synchronization2`/`sets_per_pool`-Fixes, 32-bpp FSR2/FXAA/SMAA, *Ys IX*-Profil & `vendorOverrides`, 5.1->2.0 Soft-Limiter, `WriteExclusive`/TBI, `C/GL/GR`-Tasten und sysfs-Rollback.

## Italiano (IT)
- **Ottimizzazione Android 3-4 GB e Mali-G57 MC2 (Helio G99):** ASTC hardware nativo su Mali, SGSR/Bilinear e `FifoRelaxed`, limiti RAM 4 GB + `onTrimMemory`, affinità 2x A76, ML Kit OCR lazy con dHash e HUD senza sovrapposizioni.
- **Vulkan, GameFix (356 profili), Audio, Switch 2 e Controller 3D:** fix `synchronization2`/`sets_per_pool`, buffer 32-bpp FSR2/FXAA/SMAA, profilo *Ys IX* e `vendorOverrides`, limiter 5.1->2.0, `WriteExclusive`/TBI, tasti `C/GL/GR` e rollback sysfs.

## Português (PT-BR)
- **Otimização Android 3-4 GB e Mali-G57 MC2 (Helio G99):** ASTC nativo em Mali, SGSR/Bilinear e `FifoRelaxed`, limites de RAM 4 GB + `onTrimMemory`, afinidade 2x A76, OCR ML Kit sob demanda com dHash e HUD sem sobreposição.
- **Vulkan, GameFix (356 perfis), Áudio, Switch 2 e Controle 3D:** correções `synchronization2`/`sets_per_pool`, buffers 32-bpp FSR2/FXAA/SMAA, perfil *Ys IX* e `vendorOverrides`, limiter 5.1->2.0, `WriteExclusive`/TBI, botões `C/GL/GR` e rollback sysfs.

## Bahasa Indonesia (ID)
- **Optimasi Android 3-4 GB & Mali-G57 MC2 (Helio G99):** ASTC hardware asli di Mali, SGSR/Bilinear & `FifoRelaxed`, batas RAM 4 GB + `onTrimMemory`, afinitas 2x A76, ML Kit OCR lazy + dHash, dan HUD bersih tanpa tumpang tindih.
- **Vulkan, GameFix (356 profil), Audio, Switch 2 & Kontroler 3D:** perbaikan `synchronization2`/`sets_per_pool`, buffer 32-bpp FSR2/FXAA/SMAA, profil *Ys IX* & `vendorOverrides`, soft-limiter 5.1->2.0, `WriteExclusive`/TBI, tombol `C/GL/GR`, dan rollback sysfs.

## 日本語 (JA)
- **旧型および 3-4 GB Android 端末向け大幅最適化 (Mali-G57 MC2 / Helio G99):** Mali でのネイティブ ASTC 維持、SGSR/Bilinear と `FifoRelaxed`、4 GB RAM 上限 + `onTrimMemory`、2x A76 アフィニティ、dHash 付き遅延 ML Kit OCR、重なりのない HUD を実装。
- **Vulkan・GameFix (356 件)・オーディオ・Switch 2・3D コントローラー:** `synchronization2`/`sets_per_pool` 修正、FSR2/FXAA/SMAA の 32-bpp 化、*Ys IX* プロファイルと `vendorOverrides`、5.1->2.0 ソフトリミッター、`WriteExclusive`/TBI、`C/GL/GR` ボタン、sysfs ロールバックを実装。

## 한국어 (KO)
- **구형 및 3-4 GB Android 기기 대폭 최적화 (Mali-G57 MC2 / Helio G99):** Mali 하드웨어 네이티브 ASTC 유지, SGSR/Bilinear 및 `FifoRelaxed`, 4 GB RAM 제한 + `onTrimMemory`, 2x A76 어피니티, dHash 기반 지연 ML Kit OCR, 겹침 없는 HUD 구현.
- **Vulkan, GameFix (356개), 오디오, Switch 2 및 3D 컨트롤러:** `synchronization2`/`sets_per_pool` 수정, FSR2/FXAA/SMAA 32-bpp 전환, *Ys IX* 프로필 및 `vendorOverrides`, 5.1->2.0 소프트 리미터, `WriteExclusive`/TBI, `C/GL/GR` 버튼 및 sysfs 롤백 적용.

## 简体中文 (ZH-Hans)
- **老旧与 3-4 GB 安卓设备深度优化 (Mali-G57 MC2 / Helio G99)：** 在 ARM Mali 上保留原生硬件 ASTC，切换至单通道 SGSR/Bilinear 与 `FifoRelaxed`，引入 4 GB 内存上限与 `onTrimMemory`，优化 2x A76 大核绑定、dHash 延迟加载 ML Kit OCR 及无遮挡紧凑 HUD。
- **Vulkan、GameFix (356 档案)、音频、Switch 2 与 3D 手柄：** 修复 Mali `synchronization2`/`sets_per_pool`，将 FSR2/FXAA/SMAA 切换为 32-bpp 缓冲，启用 Mali `vendorOverrides` 并新增 *Ys IX* 档案，修复 5.1->2.0 软限幅、`WriteExclusive`/TBI、`C/GL/GR` 按键与 sysfs 回滚。

## हिन्दी (HI)
- **पुराने और 3-4 GB Android उपकरणों के लिए बड़ा ऑप्टिमाइज़ेशन (Mali-G57 MC2 / Helio G99):** Mali पर नेटिव ASTC, SGSR/Bilinear व `FifoRelaxed`, 4 GB RAM सीमा + `onTrimMemory`, 2x A76 एफ़िनिटी, लेज़ी ML Kit OCR + dHash और ओवरलैप-मुक्त HUD।
- **Vulkan, GameFix (356 प्रोफ़ाइल), ऑडियो, Switch 2 और 3D कंट्रोलर:** `synchronization2`/`sets_per_pool` सुधार, 32-bpp FSR2/FXAA/SMAA, *Ys IX* प्रोफ़ाइल व `vendorOverrides`, 5.1->2.0 सॉफ्ट-लिमिटर, `WriteExclusive`/TBI, `C/GL/GR` बटन और sysfs रोलबैक।
