# STORM SWITCH 20.11.0
## Русский (RU)
- **Единственный экземпляр и гарантированный подъём окна (Law 68):** переработана межпроцессная синхронизация Windows (`Local\STORM_SWITCH_SingleInstanceMutex`, автосбрасываемые события пробуждения/подтверждения, `QWinEventNotifier`, `AllowSetForegroundWindow` и `RegisterWindowMessageW`). Повторный запуск из любого каталога гарантированно разворачивает уже открытое окно из трея или панели задач без дублей. Аналогичный механизм внедрён в установщик `StormInstaller` (плюс фикс `[STAThread]` для Drag-and-Drop).
- **Интерфейс трея и локализация настроек:** из всплывающей подсказки и заголовка меню трея убран номер версии (`STORM SWITCH`). Закрытие по `[X]` завершает эмулятор напрямую без ухода в трей. Добавлены переводы на 12 языков для `frame_skip`, `post_proc_enabled` и всех 12 параметров `post_proc_*`, а сырые дублирующие ползунки убраны из общего списка графики (доступны в окне «Эффекты постобработки»).
- **Управление мышью и клавиатурой:** исправлен вылет `std::out_of_range` при маппинге мыши (`PreSetMotion` + безопасный `.find()`), защищён индекс пустого списка устройств и `eventFilter` в `ConfigureInputPlayer`. При выключении мыши корректно сбрасывается `mouse_mode = Off` и снимается захват/hover окна.
- **Фильтры масштабирования и живое переключение шейдеров:** добавлен учёт шага экранного пикселя (`dFdx`/`dFdy`) для `Gaussian`, `Lanczos`, `Bicubic`, `BSpline`, `Mitchell`, `Zero-Tangent`, `Spline-1`, `CAS`, `OmniScale`, `ScaleForce` и `MMPX` (на 2X-8X фильтры теперь дают заметный результат). Исправлены баги `MMPX` (альфа в `luma`, опечатки `src(0,-2)`/`src(1,-2)`), `Spline-1` (ось Y), `SGSR` (инверсия `ReverseSlider` на ПК), OpenGL `Area` и двойная резкость `CAS`. Исправлены зависание `0 FPS` и сжатие кадра в 1/4 экрана при смене шейдера (полный `DrainAllPresentWork()`, запрет мутации `resolution_info` из GUI-потока и синхронизация `FramebufferLayout` с `swapchain.GetExtent()` на Windows HiDPI).
- **Оптимизация производительности и плавности:** исключён лишний `scheduler.Finish()` при смене настроек без изменения разрешения; разделён `present_mutex` для выделенной очереди презентации; добавлено кэширование дескрипторов в `Layer`; устранены захваты `this` в отложенных командах `SMAA`/`FXAA`/`SGSR`/`FSR`; убрана 200-Гц аллокация в `SinkStream::AppendBuffer` (`upmix_scratch`); снижен опрос `update_input_timer` (2 -> 4 мс) и лишние `setText()` в строке состояния.
- **Включает все обновления 20.10.0:** удаление внешнего лаунчера Banana Native (#135), пользовательские частоты CPU/GPU в МГц (#119), независимая резкость для всех фильтров (#120), показ всех обновлений игр (#121), компактные боковые панели и `Flush Memory` по умолчанию на Android (#115, #133, #134), оптимизация пропуска кадров Hokkaido (#132) и совместимость Mali/PanVK (#117, #118).

## English (EN)
- **Single Instance and Guaranteed Window Restore (Law 68):** upgraded Windows IPC (`Local\STORM_SWITCH_SingleInstanceMutex`, auto-reset wake/ack events, `QWinEventNotifier`, `AllowSetForegroundWindow`, and `RegisterWindowMessageW`) so re-launching from any directory reliably restores the running window from tray or taskbar without duplicates. Applied the same IPC restore and `[STAThread]` Drag-and-Drop fix to `StormInstaller`.
- **Clean Tray Tooltip and Full Localization:** removed the version suffix from the tray tooltip and menu header (`STORM SWITCH`); closing `[X]` exits directly without hiding to tray. Added 12-language translations for `frame_skip`, `post_proc_enabled`, and all 12 `post_proc_*` keys, and removed duplicate raw sliders from the main Graphics list.
- **Mouse and Keyboard Stability:** fixed `std::out_of_range` crash during mouse mapping (`PreSetMotion` + safe `.find()`), guarded empty device indexing and `QWidget::eventFilter`, and properly reset `mouse_mode = Off` and release hover/capture when disabling mouse controls.
- **Scaling Filters and Live Shader Switching:** made `Gaussian`, `Lanczos`, `Bicubic`, `BSpline`, `Mitchell`, `Zero-Tangent`, `Spline-1`, `CAS`, `OmniScale`, `ScaleForce`, and `MMPX` output-pixel-aware (`dFdx`/`dFdy`) so they produce distinct results at 2X-8X downsampling too. Fixed `MMPX` (`luma` alpha bug + `src(0,-2)`/`src(1,-2)`), `Spline-1` Y-axis bug, Desktop `SGSR` inverted sharpness slider, OpenGL `Area` uniform upload, and double sharpening on `CAS`. Fixed `0 FPS` freezes and top-left 1/4-screen clipping during live shader switches (`DrainAllPresentWork()`, safe GUI backup restore, and Windows HiDPI swapchain layout sync).
- **Performance and Smoothness:** skipped redundant `scheduler.Finish()` on non-resolution setting changes, decoupled `present_mutex` on dedicated present queues, cached `Layer` descriptor sets, eliminated raw `this` captures in `SMAA`/`FXAA`/`SGSR`/`FSR`, reused `upmix_scratch` on the audio thread, and cut Qt UI polling/label churn (`update_input_timer` 2 -> 4 ms + `setText` dedup).
- **Includes all 20.10.0 changes:** Banana Native removal (#135), custom CPU/GPU MHz clocks (#119), independent sharpness (#120), all game updates listed (#121), compact landscape sidebars and default `Flush Memory` on Android (#115, #133, #134), Hokkaido frame skip optimizations (#132), and Mali/PanVK hardening (#117, #118).

## Español (ES)
- **Instancia única y restauración garantizada (Law 68):** IPC Windows mejorado (`QWinEventNotifier`, `AllowSetForegroundWindow`, eventos wake/ack) para restaurar siempre la ventana desde bandeja o barra de tareas, incluido `StormInstaller`.
- **Bandeja limpia, localización e entrada:** eliminada la versión del tooltip de bandeja; `post_proc_*` y `frame_skip` traducidos en 12 idiomas; corregido el fallo al habilitar ratón y la captura persistente al desactivarlo.
- **Filtros, shaders en vivo y rendimiento:** corregidos `MMPX`, `Spline-1`, `SGSR`, OpenGL `Area`, doble nitidez `CAS`, paso `dFdx`/`dFdy` en 2X-8X, congelamiento a `0 FPS` y recorte 1/4 al cambiar shaders. Incluye `present_mutex`, caché de descriptores, `upmix_scratch` y todos los cambios de 20.10.0 (#115, #117-#121, #132-#135).

## Français (FR)
- **Instance unique et restauration garantie (Law 68) :** IPC Windows refait (`QWinEventNotifier`, `AllowSetForegroundWindow`, événements wake/ack) pour restaurer immédiatement la fenêtre depuis la barre des tâches ou la zone de notification, y compris dans `StormInstaller`.
- **Zone de notification, traduction et contrôles :** numéro de version retiré de l'info-bulle; `post_proc_*` et `frame_skip` traduits en 12 langues; correction du plantage souris et de la capture persistante après désactivation.
- **Filtres, shaders en direct et performances :** corrections `MMPX`, `Spline-1`, `SGSR`, OpenGL `Area`, double netteté `CAS`, filtrage `dFdx`/`dFdy` en 2X-8X, blocage `0 FPS` et image 1/4 écran au changement de shader. Inclut `present_mutex`, cache descripteurs, `upmix_scratch` et les correctifs 20.10.0 (#115, #117-#121, #132-#135).

## Deutsch (DE)
- **Einzelinstanz und garantierte Wiederherstellung (Law 68):** Neues Windows-IPC (`QWinEventNotifier`, `AllowSetForegroundWindow`, Wake/Ack-Events) stellt das Fenster sicher aus Tray oder Taskleiste wieder her, auch im `StormInstaller`.
- **Tray, Lokalisierung und Eingabe:** Version aus Tray-Tooltip entfernt; `post_proc_*` und `frame_skip` in 12 Sprachen übersetzt; Maus-Absturz und hängende Maus-Erfassung nach Deaktivierung behoben.
- **Filter, Live-Shader und Leistung:** `MMPX`, `Spline-1`, `SGSR`, OpenGL `Area`, `CAS`-Doppelschärfung, `dFdx`/`dFdy` bei 2X-8X sowie `0 FPS`-Freeze und 1/4-Bild beim Shader-Wechsel behoben. Enthält `present_mutex`, Deskriptor-Cache, `upmix_scratch` und alle 20.10.0-Änderungen (#115, #117-#121, #132-#135).

## Italiano (IT)
- **Istanza singola e ripristino garantito (Law 68):** IPC Windows aggiornato (`QWinEventNotifier`, `AllowSetForegroundWindow`) per ripristinare sempre la finestra da tray o taskbar, incluso `StormInstaller`.
- **Tray, traduzione e input:** rimossa la versione dal tooltip tray; `post_proc_*` e `frame_skip` localizzati in 12 lingue; risolti crash mouse e cattura persistente dopo la disattivazione.
- **Filtri, shader dal vivo e prestazioni:** corretti `MMPX`, `Spline-1`, `SGSR`, OpenGL `Area`, `CAS`, filtro `dFdx`/`dFdy` su 2X-8X, freeze `0 FPS` e ritaglio 1/4 schermo al cambio shader. Include `present_mutex`, cache descrittori, `upmix_scratch` e tutte le novità 20.10.0 (#115, #117-#121, #132-#135).

## Português (PT-BR)
- **Instância única e restauração garantida (Law 68):** IPC Windows atualizado (`QWinEventNotifier`, `AllowSetForegroundWindow`) para restaurar a janela da bandeja ou barra de tarefas, incluindo o `StormInstaller`.
- **Bandeja, tradução e entrada:** versão removida da dica da bandeja; `post_proc_*` e `frame_skip` traduzidos em 12 idiomas; corrigidos travamento do mouse e captura persistente ao desativar.
- **Filtros, shaders ao vivo e desempenho:** corrigidos `MMPX`, `Spline-1`, `SGSR`, OpenGL `Area`, `CAS`, passo `dFdx`/`dFdy` em 2X-8X, congelamento em `0 FPS` e corte 1/4 de tela ao trocar shader. Inclui `present_mutex`, cache de descritores, `upmix_scratch` e todas as melhorias 20.10.0 (#115, #117-#121, #132-#135).

## Bahasa Indonesia (ID)
- **Instans tunggal & pemulihan jendela (Law 68):** IPC Windows ditingkatkan (`QWinEventNotifier`, `AllowSetForegroundWindow`) termasuk pada `StormInstaller`.
- **Tray, lokalisasi, dan input:** versi dihapus dari tooltip tray; `post_proc_*` & `frame_skip` dilokalkan; crash mouse dan tangkapan mouse yang menempel diperbaiki.
- **Filter, shader langsung, dan performa:** `MMPX`, `Spline-1`, `SGSR`, OpenGL `Area`, `CAS`, `dFdx`/`dFdy` 2X-8X, freeze `0 FPS`, dan gambar 1/4 layar diperbaiki. Mencakup `present_mutex`, cache deskriptor, `upmix_scratch`, dan seluruh pembaruan 20.10.0 (#115, #117-#121, #132-#135).

## 日本語 (JA)
- **単一インスタンスと確実なウィンドウ復帰 (Law 68):** Windows IPC (`QWinEventNotifier` / `AllowSetForegroundWindow`) を刷新し、トレイやタスクバーから確実に復帰します (`StormInstaller` にも対応)。
- **トレイ表示・多言語化・入力:** トレイのツールチップからバージョン表記を削除。`post_proc_*` と `frame_skip` を 12 言語対応化。マウス有効化クラッシュと無効化後のキャプチャ継続を修正。
- **フィルター・シェーダー切替・最適化:** `MMPX`/`Spline-1`/`SGSR`/OpenGL `Area`/`CAS` と 2X-8X 時の `dFdx`/`dFdy` を修正し、シェーダー変更時の `0 FPS` 停止と 1/4 画面崩れを解消。`present_mutex`、記述子キャッシュ、`upmix_scratch`、および 20.10.0 の全変更 (#115, #117-#121, #132-#135) を含みます。

## 한국어 (KO)
- **단일 인스턴스 및 창 복원 보장 (Law 68):** Windows IPC (`QWinEventNotifier`, `AllowSetForegroundWindow`)를 개선하여 트레이/작업 표시줄에서 항상 창이 복원되도록 수정했습니다 (`StormInstaller` 포함).
- **트레이, 다국어, 입력:** 트레이 툴팁 버전 제거, `post_proc_*` 및 `frame_skip` 12개 언어 번역 추가, 마우스 활성화 충돌 및 비활성화 후 캡처 유지 버그 수정.
- **필터, 셰이더 전환, 최적화:** `MMPX`, `Spline-1`, `SGSR`, OpenGL `Area`, `CAS`, 2X-8X `dFdx`/`dFdy` 개선 및 셰이더 변경 시 `0 FPS` 멈춤/1/4 화면 오류 수정. `present_mutex`, 디스크립터 캐시, `upmix_scratch` 및 20.10.0 전체 변경 (#115, #117-#121, #132-#135) 포함.

## 简体中文 (ZH-Hans)
- **单实例与窗口可靠恢复 (Law 68)：** 升级 Windows IPC（`QWinEventNotifier`、`AllowSetForegroundWindow`、唤醒/确认事件），确保从托盘或任务栏可靠恢复窗口（含 `StormInstaller`）。
- **托盘、本地化与输入：** 移除托盘提示中的版本号；为 `post_proc_*` 与 `frame_skip` 补全 12 语言翻译；修复启用鼠标崩溃与关闭后仍持续捕获的问题。
- **滤镜、实时着色器切换与优化：** 修复 `MMPX`、`Spline-1`、`SGSR`、OpenGL `Area`、`CAS` 双重锐化及 2X-8X 下 `dFdx`/`dFdy` 采样，解决切换着色器后 `0 FPS` 卡死与左上角 1/4 画面错乱。包含 `present_mutex`、描述符缓存、`upmix_scratch` 与 20.10.0 全部更新（#115, #117-#121, #132-#135）。

## हिन्दी (HI)
- **सिंगल इंस्टेंस और विंडो रीस्टोर (Law 68):** Windows IPC (`QWinEventNotifier`, `AllowSetForegroundWindow`) और `StormInstaller` को अपग्रेड किया गया।
- **ट्रे, अनुवाद और इनपुट:** ट्रे टूलटिप से संस्करण हटाया गया; `post_proc_*` और `frame_skip` 12 भाषाओं में अनुवादित; माउस क्रैश और अक्षम करने के बाद कैप्चर जारी रहने की समस्या ठीक की गई।
- **फ़िल्टर, शेडर और प्रदर्शन:** `MMPX`, `Spline-1`, `SGSR`, OpenGL `Area`, `CAS`, 2X-8X `dFdx`/`dFdy`, शेडर बदलने पर `0 FPS` फ़्रीज़ व 1/4 स्क्रीन बग ठीक किया गया। `present_mutex`, डिस्क्रिप्टर कैश, `upmix_scratch` और 20.10.0 के सभी सुधार (#115, #117-#121, #132-#135) शामिल।
