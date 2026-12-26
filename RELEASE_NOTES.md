# STORM SWITCH 20.12.0
## Русский (RU)
- **Управление мышью и клавиатурой (WASD + Мышь):** полностью устранён захват и скрытие курсора при отключённой мыши (`hide_mouse = false` по умолчанию в оконном режиме, сброс `mouse_enabled`, `mouse_panning` и `mouse_mode = Off`, отключение `WA_Hover` на `child_widget`, удаление безусловных вызовов `Mouse::Move`/`PressButton`). Добавлен единый селектор режима мыши в `Настройки - Управление - Продвинутые` (`Выключено`, `Игровая камера (WASD + Мышь)`, `USB HID мышь`, `Мышь Joy-Con 2`, `Виртуальный сенсорный курсор`) и слой-компаньон `KBM_UUID` в `EmulatedController`: движение `WASD` и обзор мышью (`Raw Input` 250 Гц) работают поверх профилей `"Any"` и геймпада, захват снимается по `Esc` или `Ctrl+F9`.
- **Полноценный объёмный 3D-геймпад и 26 официальных изданий:** старый плоский 2.5D-виджет заменён на честный 3D-движок с полигональной сеткой, Z-буфером и PBR-освещением (реалистичная толщина, объёмные рукоятки, полупрозрачный корпус с внутренней платой, аккумулятором и вибромоторами). Реализованы анимации нажатия кнопок, наклона крестовины, 3D-отклонения стиков и кликов `L3/R3`, хода аналоговых триггеров, кнопок Switch 2 `C / GL / GR`, живой вибрации HD Rumble, светодиодов игрока и глубинных подписей кнопок. Добавлены 26 официальных изданий Nintendo (Switch Pro, Joy-Con, OLED, Switch 2, GameCube).
- **Стабильность Android (Souldiers и Prince of Persia: The Lost Crown):** восстановлена защита запросов окклюзии в `vk_query_cache.cpp` и ограниченное 50 мс ожидание на всех мобильных драйверах (Qualcomm, ARM Mali, Mesa Turnip), возвращён безопасный `WaitForIdle` (`TOP_OF_PIPE`) на мобильных GPU, восстановлена задержка `FenceManager::SignalFence` (`Balanced`/`Accurate`/`Strict`), исключён пропуск 2D UI/карты в `vk_pipeline_cache.cpp`, включена активная сборка мусора VRAM по умолчанию на Android, ограничен host-RAM spill >= 16 MiB, добавлен 35 мс троттлинг вибрации в `YuzuVibrator.kt` (защита BT HID, включая `Bebocool.MC500`) и обновлены профили `GameFixDatabase` / `PerGameDrircGenerator` (355 профилей) для *Souldiers* (`0100439016FF6000`) и *Prince of Persia: The Lost Crown* (`0100210019428000` и все альтернативные Title ID).
- **Чистота репозитория, безопасность и документация:** удалены отслеживаемые логи сборки `build_trash_*`, устаревший `send_to_telegram.ps1`, нерабочие `.forgejo/` и дубликаты upstream; очищены жёстко заданные личные пути из скриптов сборки, `gradle.properties`, `CMakeLists.txt` и `key_manager.cpp`; добавлен защищённый workflow `.github/workflows/repo-hygiene-security.yml`; усилен `.gitignore`; обновлён `CONTRIBUTING.md` и шаблоны `.github/`; `THIRD_PARTY_LICENSES.md` исправлен на `SDL3`; `README.md` приведён к стандарту STORM с расширенным списком благодарностей без URL.
- **Включает все обновления 20.11.0:** Law 68 (подъём окна из трея/панели задач), чистый тултип трея, локализация `post_proc_*`/`frame_skip`, 19 фильтров масштабирования (dFdx/dFdy), живое переключение шейдеров и оптимизации Vulkan/аудио.

## English (EN)
- **Mouse Capture and WASD + Mouse Camera:** eliminated all stray cursor capture, hiding, and warping when mouse controls are disabled (`hide_mouse = false` default in windowed mode, clearing `mouse_enabled`/`mouse_panning`/`mouse_mode = Off`, disabling `WA_Hover` on `child_widget`, removing fallback `Mouse::Move`/`PressButton` calls). Added a unified Mouse Mode selector in `Settings - Controls - Advanced` (`Off`, `Gameplay Camera (WASD + Mouse)`, `USB HID Mouse`, `Joy-Con 2 Mouse`, `Touch Virtual Cursor`) and a `KBM_UUID` companion input layer in `EmulatedController` so `WASD` movement and 250 Hz Raw Input mouse camera work cleanly on top of `"Any"` and gamepad profiles (`Esc` / `Ctrl+F9` release).
- **True Volumetric 3D Controller Preview and 26 Official Editions:** replaced the flat 2.5D slice renderer with a true indexed triangle-mesh Z-buffer PBR 3D engine (authentic thickness, sculpted swept grips, translucent polycarbonate shell revealing internal PCB, battery, and HD Rumble motors). Added live animations for all buttons, D-pad tilt, 3D thumbstick pitch/roll + `L3/R3` click, hinged analog triggers, Switch 2 `C / GL / GR` paddles, HD Rumble shake/glow, player LEDs, and depth-tested 3D button legends across 26 authentic Nintendo editions (Switch Pro, Joy-Con, OLED, Switch 2, GameCube).
- **Android Stability Fixes (Souldiers and Prince of Persia: The Lost Crown):** restored mobile driver query-cache skip guards and bounded 50 ms sync timeouts across Qualcomm/ARM/Turnip, restored safe mobile `WaitForIdle` (`TOP_OF_PIPE`), restored `FenceManager::SignalFence` delay semantics (`Balanced`/`Accurate`/`Strict`), prevented dropping 2D UI/map pipelines in `vk_pipeline_cache.cpp`, enabled Android VRAM GC by default, guarded >= 16 MiB host-RAM image spills on Android, added 35 ms BT rumble throttling + `Throwable` guards in `YuzuVibrator.kt` (e.g. `Bebocool.MC500`), and updated 355 GameFix/drirc profiles for *Souldiers* (`0100439016FF6000`) and *Prince of Persia: The Lost Crown* (`0100210019428000` + alt IDs).
- **Repository Hygiene, Security, and README Standardization:** removed tracked `build_trash_*` logs, obsolete `send_to_telegram.ps1`, broken `.forgejo/`, and upstream leftovers; sanitized hardcoded personal paths from build scripts, `gradle.properties`, `CMakeLists.txt`, and `key_manager.cpp`; added hardened `.github/workflows/repo-hygiene-security.yml`; tightened `.gitignore`; updated `.github/` templates, `CONTRIBUTING.md`, and `THIRD_PARTY_LICENSES.md` (`SDL3`); standardized `README.md` with expanded URL-free acknowledgements.
- **Includes all 20.11.0 changes:** Law 68 single-instance restore, clean tray tooltip, `post_proc_*`/`frame_skip` localization, 19 pixel-aware scaling filters, live shader switching fix, and Vulkan/audio optimizations.

## Español (ES)
- **Ratón y cámara WASD + Ratón:** eliminada la captura residual con ratón desactivado; añadido selector de modo de ratón y capa `KBM_UUID` para movimiento `WASD` y cámara con ratón (`Esc` / `Ctrl+F9`).
- **Mando 3D real y 26 ediciones oficiales:** nuevo motor 3D Z-buffer PBR con animaciones completas de botones, cruceta, sticks, gatillos, `C/GL/GR` de Switch 2 y HD Rumble.
- **Estabilidad Android y limpieza del repositorio:** correcciones para *Souldiers* y *Prince of Persia: The Lost Crown* (query cache, `WaitForIdle`, `FenceManager`, VRAM GC, throttle BT rumble `YuzuVibrator`), limpieza de seguridad y `README.md` estandarizado.

## Français (FR)
- **Souris et caméra WASD + Souris :** suppression de la capture résiduelle lorsque la souris est désactivée ; ajout du sélecteur de mode et de la couche `KBM_UUID` (`WASD` + caméra souris, `Échap` / `Ctrl+F9`).
- **Manette 3D volumétrique et 26 éditions officielles :** nouveau moteur 3D Z-buffer PBR avec animations complètes, gâchettes analogiques, palettes Switch 2 `C/GL/GR` et HD Rumble.
- **Stabilité Android et hygiène du dépôt :** correctifs *Souldiers* et *Prince of Persia: The Lost Crown*, sécurité des scripts/workflows et `README.md` conforme avec crédits élargis.

## Deutsch (DE)
- **Maussteuerung und WASD + Maus:** keine ungewollte Maus-Erfassung mehr bei deaktivierter Maus; neuer Modus-Umschalter und `KBM_UUID`-Layer für `WASD`-Steuerung und Mauskamera (`Esc` / `Strg+F9`).
- **Echter 3D-Controller und 26 offizielle Editionen:** neue Z-Buffer-PBR-3D-Engine mit vollständigen Tasten-, Stick-, Trigger-, Switch-2-`C/GL/GR`- und HD-Rumble-Animationen.
- **Android-Stabilität und Repo-Bereinigung:** Fixes für *Souldiers* und *Prince of Persia: The Lost Crown*, entfernte Altlasten/Pfade, Sicherheits-Workflow und standardisiertes `README.md`.

## Italiano (IT)
- **Mouse e telecamera WASD + Mouse:** eliminata la cattura indesiderata a mouse disattivato; aggiunto selettore modalità e livello `KBM_UUID` (`Esc` / `Ctrl+F9`).
- **Controller 3D reale e 26 edizioni ufficiali:** nuovo motore 3D Z-buffer PBR con animazioni complete di pulsanti, stick, grilletti, tasti Switch 2 `C/GL/GR` e HD Rumble.
- **Stabilità Android e pulizia repo:** correzioni per *Souldiers* e *Prince of Persia: The Lost Crown*, hardening sicurezza e `README.md` standardizzato.

## Português (PT-BR)
- **Mouse e câmera WASD + Mouse:** captura residual eliminada quando o mouse está desativado; seletor de modo e camada `KBM_UUID` (`Esc` / `Ctrl+F9`).
- **Controle 3D real e 26 edições oficiais:** novo motor 3D Z-buffer PBR com animações completas, gatilhos analógicos, botões Switch 2 `C/GL/GR` e HD Rumble.
- **Estabilidade Android e segurança:** correções para *Souldiers* e *Prince of Persia: The Lost Crown*, limpeza do repositório e `README.md` padronizado.

## Bahasa Indonesia (ID)
- **Mouse dan kamera WASD + Mouse:** tidak ada lagi tangkapan kursor saat mouse nonaktif; pemilih mode baru dan lapisan `KBM_UUID` (`Esc` / `Ctrl+F9`).
- **Kontroler 3D nyata dan 26 edisi resmi:** mesin 3D Z-buffer PBR baru dengan animasi lengkap tombol, stik, trigger, `C/GL/GR` Switch 2, dan HD Rumble.
- **Stabilitas Android dan keamanan repo:** perbaikan *Souldiers* dan *Prince of Persia: The Lost Crown*, pembersihan file lama, dan `README.md` standar.

## 日本語 (JA)
- **マウスキャプチャ修正と WASD + マウス視点:** マウス無効時の誤キャプチャを完全に解消し、モード選択と `KBM_UUID` レイヤーで `WASD` 移動 + マウス視点操作に対応しました (`Esc` / `Ctrl+F9`)。
- **本格 3D コントローラー表示と 26 種公式エディション:** Z-buffer PBR 3D エンジンを新実装し、ボタン・十字キー・スティック・トリガー・Switch 2 `C/GL/GR`・HD 振動をアニメーション化。
- **Android 安定化とリポジトリ整理:** *Souldiers* と *Prince of Persia: The Lost Crown* を修正し、セキュリティ強化と `README.md` 標準化を実施。

## 한국어 (KO)
- **마우스 캡처 수정 및 WASD + 마우스 카메라:** 마우스 비활성화 시 잔류 캡처를 제거하고 모드 선택 및 `KBM_UUID` 레이어를 추가해 `WASD` 이동 + 마우스 시점 제어를 지원합니다 (`Esc` / `Ctrl+F9`).
- **입체 3D 컨트롤러 및 공식 26종 에디션:** Z-buffer PBR 3D 엔진으로 전면 교체하여 버튼/십자키/스틱/트리거/Switch 2 `C/GL/GR`/HD 진동을 실시간 애니메이션화.
- **Android 안정화 및 저장소 정리:** *Souldiers* 및 *Prince of Persia: The Lost Crown* 수정, 보안 강화 및 `README.md` 표준화 완료.

## 简体中文 (ZH-Hans)
- **鼠标捕获修复与 WASD + 鼠标视角：** 彻底消除关闭鼠标时的残留捕获；新增鼠标模式选择器与 `KBM_UUID` 伴随层，支持 `WASD` 移动与 250 Hz 鼠标视角（`Esc` / `Ctrl+F9` 释放）。
- **真实体积 3D 手柄与 26 款官方限定版：** 全新 Z-buffer PBR 3D 引擎，支持半透明内部主板/电池/马达及全部按键、十字键、摇杆、扳机、Switch 2 `C/GL/GR` 与 HD 震动动画。
- **Android 稳定性与仓库安全清理：** 修复 *Souldiers* 重启与 *Prince of Persia: The Lost Crown* 地图卡死，清理旧文件与个人路径，新增安全检查 workflow 并标准化 `README.md`。

## हिन्दी (HI)
- **माउस कैप्चर सुधार और WASD + माउस कैमरा:** माउस बंद होने पर अनचाहा कैप्चर हटाया गया; नया मोड चयनकर्ता और `KBM_UUID` लेयर जोड़ा गया (`Esc` / `Ctrl+F9`)।
- **वास्तविक 3D कंट्रोलर और 26 आधिकारिक संस्करण:** Z-buffer PBR 3D इंजन के साथ बटन, डी-पैड, स्टिक, ट्रिगर, Switch 2 `C/GL/GR` और HD रंबल एनिमेशन।
- **Android स्थिरता और रिपॉजिटरी सुरक्षा:** *Souldiers* और *Prince of Persia: The Lost Crown* के सुधार, सुरक्षा हार्डनिंग और मानकीकृत `README.md`।
