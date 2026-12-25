# STORM SWITCH 20.10.0
## Русский (RU)
- **Удаление внешнего лаунчера Banana Native (Issue #135):** полностью удалена обертка запуска стороннего APK (`dev.nxnative` / `Banana Native`) из Android-версии, меню выбора движка и всех файлов локализации (`strings.xml`). STORM SWITCH запускает игры исключительно на собственном движке.
- **Пользовательские частоты ЦП и ГПУ в МГц (Issue #119):** добавлен режим `Custom` для `cpu_clock` и `gpu_clock` с настройками `custom_cpu_clock_mhz` (510-2600 МГц) и `custom_gpu_clock_mhz` (153-1600 МГц) в ядре (`core_timing`, `gpu`, `gpu_timestamp`, `pcv`/`clkrst`), интерфейсе Windows (Qt) и Android (слайдеры с локализацией).
- **Независимая резкость для всех фильтров масштабирования (Issue #120):** ползунок резкости теперь работает для всех фильтров окна (Nearest, Bilinear, Bicubic, Lanczos, CAS, OmniScale и др.) через `PostProcessPass` без двойного повышения резкости для FSR/FSR3/SGSR.
- **Все доступные обновления игр в параметрах (Issue #121):** в окне свойств игры (Дополнения) теперь отображаются все найденные обновления из внешних и ручных каталогов вместо только последней версии, с дедупликацией по номеру версии и корректным выбором.
- **Панель быстрых настроек и пост-эффекты на Android (Issues #115, #133, #134):** кнопка очистки памяти (`Flush Memory`) включена по умолчанию в быстрых настройках; в альбомной ориентации быстрые настройки переведены в компактную боковую панель справа (360dp), а менеджер пост-обработки - в компактную панель слева (310dp) с минимальным затемнением, оставляя игру видимой.
- **Ускорение пропуска кадров Hokkaido (Issue #132):** ранний выход в `PrepareDraw` до `FlushWork()`, параметр `skip_unbuilt` для пропуска некритичных несобранных пайплайнов (при сохранении ожидания для draw с побочными эффектами), сниженные лимиты ожидания в `PipelineCache`, порог `VK_GOOGLE_display_timing` = 3 для Mali/frame_skip и оптимизация MSAA-барьера для PanVK.
- **Совместимость Mali/PanVK и стабильность шейдеров (Issues #117, #118):** исправлена нормализация вендора `"ARM"` -> `"mali"` в `GameFixDatabase`, добавлена настройка `bcn_patching_mode` (`Auto` сохраняет нативный BCn на PanVK и Mali v9/v10+), убрано безусловное принудительное выставление `PAN_MESA_DEBUG=nocrc,noafbc`, добавлены проверки границ cbuf/RT в `CollectShaderInfoPass` и защита от висячих псевдоопераций в `FoldImageSampleImplicitLod`.

## English (EN)
- **Removed External Banana Native Launcher (Issue #135):** removed the external APK launcher wrapper (`dev.nxnative` / `Banana Native`) from Android code, Game Properties UI, and all 17 locale `strings.xml` files. Games run solely on the native STORM SWITCH engine.
- **Custom CPU and GPU Clocks in MHz (Issue #119):** added `Custom` mode to `cpu_clock` and `gpu_clock` with `custom_cpu_clock_mhz` (510-2600 MHz) and `custom_gpu_clock_mhz` (153-1600 MHz) across core timing, GPU timestamps, `pcv`/`clkrst`, Desktop Qt UI, and Android UI with full localization.
- **Independent Sharpening on All Scaling Filters (Issue #120):** the sharpening slider now applies across all window adapting filters via `PostProcessPass` while avoiding double-sharpening on FSR/FSR3/SGSR.
- **All Available Game Updates in Add-Ons (Issue #121):** Desktop Properties now lists all available updates merged from manual and external directories instead of hiding older updates, deduplicated by numeric version.
- **Android Quick Settings and Post-FX Panels (Issues #115, #133, #134):** `Flush Memory` is enabled by default in Quick Settings; landscape Quick Settings now opens as a compact right-side panel (up to 360dp) and Post-Processing Effects opens as a compact left-side panel (310dp) with minimal dimming so the live game remains visible.
- **Hokkaido Frame Skip Performance (Issue #132):** added early skip check in `PrepareDraw` before `FlushWork()`, non-blocking `skip_unbuilt` lookup for non-side-effect draws during skipped frames, lower burst wait caps when frame skip is enabled, reduced `VK_GOOGLE_display_timing` miss threshold (3) on Mali/frame_skip, and discarded MSAA barrier optimization on PanVK.
- **Mali/PanVK Hardening and Shader IR Safety (Issues #117, #118):** fixed `"ARM"` -> `"mali"` GPU vendor normalization in `GameFixDatabase`, added `bcn_patching_mode` (`Auto` preserves native driver BCn on PanVK and Mali v9/v10+), stopped unconditionally forcing `PAN_MESA_DEBUG=nocrc,noafbc`, added cbuf/RT bounds guards in `CollectShaderInfoPass`, and guarded pseudo-operations in `FoldImageSampleImplicitLod`.

## Español (ES)
- **Eliminación de Banana Native (#135):** eliminado el lanzador APK externo en Android y todos los archivos de idioma.
- **Relojes CPU/GPU personalizados en MHz (#119):** modo `Custom` para `cpu_clock` (510-2600 MHz) y `gpu_clock` (153-1600 MHz) en núcleo, Windows y Android.
- **Nitidez independiente (#120) y actualizaciones (#121):** nitidez activa en todos los filtros sin doble enfoque en FSR/SGSR; Propiedades ahora muestra todas las actualizaciones disponibles.
- **Android UI (#115, #133, #134), Frame Skip (#132) y PanVK (#117, #118):** `Flush Memory` visible por defecto, paneles laterales compactos en horizontal, optimización de salto de fotogramas, modo `bcn_patching_mode`, normalización `"ARM"` -> `"mali"` y guardas IR de shaders.

## Français (FR)
- **Suppression de Banana Native (#135) :** lanceur APK externe retiré d'Android et de toutes les traductions.
- **Fréquences CPU/GPU personnalisées en MHz (#119) :** mode `Custom` pour CPU (510-2600 MHz) et GPU (153-1600 MHz) sur le cœur, Windows et Android.
- **Netteté indépendante (#120) et mises à jour (#121) :** netteté active sur tous les filtres sans double accentuation FSR/SGSR; toutes les mises à jour disponibles sont listées.
- **UI Android (#115, #133, #134), Frame Skip (#132) et PanVK (#117, #118) :** `Flush Memory` affiché par défaut, panneaux latéraux compacts en paysage, saut d'images optimisé, `bcn_patching_mode`, correction `"ARM"` -> `"mali"` et sécurisation IR des shaders.

## Deutsch (DE)
- **Banana Native entfernt (#135):** externer APK-Starter unter Android und aus allen Sprachdateien entfernt.
- **Eigene CPU-/GPU-Takte in MHz (#119):** Modus `Custom` für CPU (510-2600 MHz) und GPU (153-1600 MHz) in Core, Windows und Android.
- **Unabhängige Schärfe (#120) und Updates (#121):** Schärfe für alle Skalierungsfilter ohne Doppelschärfung bei FSR/SGSR; alle verfügbaren Updates werden in den Eigenschaften angezeigt.
- **Android-UI (#115, #133, #134), Frame Skip (#132) und PanVK (#117, #118):** `Flush Memory` standardmäßig sichtbar, kompakte Seitenleisten im Querformat, schnelleres Frame Skipping, `bcn_patching_mode`, `"ARM"` -> `"mali"`-Fix und Shader-IR-Prüfungen.

## Italiano (IT)
- **Rimozione di Banana Native (#135):** rimosso il launcher APK esterno su Android e da tutte le traduzioni.
- **Clock CPU/GPU personalizzati in MHz (#119):** modalità `Custom` per CPU (510-2600 MHz) e GPU (153-1600 MHz) su core, Windows e Android.
- **Nitidezza indipendente (#120) e aggiornamenti (#121):** nitidezza attiva su tutti i filtri senza doppia nitidezza su FSR/SGSR; elencati tutti gli aggiornamenti disponibili.
- **UI Android (#115, #133, #134), Frame Skip (#132) e PanVK (#117, #118):** `Flush Memory` visibile di default, pannelli laterali compatti in orizzontale, frame skip ottimizzato, `bcn_patching_mode`, fix `"ARM"` -> `"mali"` e controlli IR shader.

## Português (PT-BR)
- **Remoção do Banana Native (#135):** removido o inicializador APK externo do Android e de todas as traduções.
- **Clocks CPU/GPU personalizados em MHz (#119):** modo `Custom` para CPU (510-2600 MHz) e GPU (153-1600 MHz) no núcleo, Windows e Android.
- **Nitidez independente (#120) e atualizações (#121):** nitidez em todos os filtros sem dupla nitidez em FSR/SGSR; todas as atualizações disponíveis são exibidas.
- **UI Android (#115, #133, #134), Frame Skip (#132) e PanVK (#117, #118):** `Flush Memory` ativo por padrão, painéis laterais compactos em paisagem, frame skip otimizado, `bcn_patching_mode`, correção `"ARM"` -> `"mali"` e segurança IR de shaders.

## Bahasa Indonesia (ID)
- **Penghapusan Banana Native (#135):** wrapper peluncur APK eksternal dihapus dari Android dan semua file bahasa.
- **Clock CPU/GPU kustom dalam MHz (#119):** mode `Custom` untuk CPU (510-2600 MHz) dan GPU (153-1600 MHz) di core, Windows, dan Android.
- **Ketajaman independen (#120) dan pembaruan (#121):** ketajaman aktif di semua filter tanpa penajaman ganda FSR/SGSR; semua pembaruan game ditampilkan.
- **UI Android (#115, #133, #134), Frame Skip (#132), dan PanVK (#117, #118):** `Flush Memory` tampil default, panel samping ringkas di lanskap, frame skip lebih cepat, `bcn_patching_mode`, perbaikan `"ARM"` -> `"mali"`, dan penjagaan IR shader.

## 日本語 (JA)
- **Banana Native 外部ランチャー削除 (#135):** Android と全言語ファイルから外部 APK 起動ラッパーを削除しました。
- **カスタム CPU/GPU クロック MHz (#119):** コア、Windows、Android に `Custom` モード (CPU 510-2600 MHz / GPU 153-1600 MHz) を追加しました。
- **全フィルター独立シャープネス (#120) と全アップデート表示 (#121):** FSR/SGSR の二重シャープ化を防ぎつつ全フィルターでシャープネスが有効化され、追加コンテンツに利用可能な全アップデートを表示します。
- **Android UI (#115, #133, #134)・Frame Skip (#132)・PanVK (#117, #118):** `Flush Memory` を既定表示、横画面で左右のコンパクトパネル化、フレームスキップ最適化、`bcn_patching_mode`、`"ARM"` -> `"mali"` 修正、シェーダー IR 境界チェックを追加。

## 한국어 (KO)
- **Banana Native 외부 런처 제거 (#135):** Android 및 모든 언어 파일에서 외부 APK 실행 래퍼를 제거했습니다.
- **사용자 지정 CPU/GPU 클럭 MHz (#119):** 코어, Windows, Android에 `Custom` 모드(CPU 510-2600 MHz / GPU 153-1600 MHz)를 추가했습니다.
- **모든 필터 독립 선명도 (#120) 및 전체 업데이트 표시 (#121):** FSR/SGSR 이중 선명화 없이 모든 필터에서 선명도를 적용하며 사용 가능한 모든 업데이트를 표시합니다.
- **Android UI (#115, #133, #134), Frame Skip (#132), PanVK (#117, #118):** `Flush Memory` 기본 표시, 가로 모드 좌우 소형 패널, 프레임 스킵 최적화, `bcn_patching_mode`, `"ARM"` -> `"mali"` 수정, 셰이더 IR 안전성 강화.

## 简体中文 (ZH-Hans)
- **移除 Banana Native 外部启动器 (#135)：** 从 Android 与全部语言文件中移除了外部 APK 启动封装。
- **自定义 CPU/GPU 频率 MHz (#119)：** 在核心、Windows 与 Android 中新增 `Custom` 模式（CPU 510-2600 MHz，GPU 153-1600 MHz）。
- **全滤镜独立锐化 (#120) 与全部更新显示 (#121)：** 在避免 FSR/SGSR 双重锐化的前提下支持所有缩放滤镜锐化；属性窗口现在显示全部可用更新。
- **Android UI (#115, #133, #134)、跳帧 (#132) 与 PanVK (#117, #118)：** 默认显示 `Flush Memory`，横屏采用左右紧凑侧边栏，优化跳帧性能，新增 `bcn_patching_mode`，修复 `"ARM"` -> `"mali"` 归一化并增强着色器 IR 边界保护。

## हिन्दी (HI)
- **Banana Native बाहरी लॉन्चर हटाया गया (#135):** Android और सभी भाषा फ़ाइलों से बाहरी APK लॉन्चर हटा दिया गया।
- **कस्टम CPU/GPU क्लॉक MHz (#119):** कोर, Windows और Android में `Custom` मोड (CPU 510-2600 MHz, GPU 153-1600 MHz) जोड़ा गया।
- **सभी फ़िल्टर पर स्वतंत्र शार्पनेस (#120) और सभी अपडेट (#121):** FSR/SGSR डबल शार्पनिंग के बिना सभी फ़िल्टर पर शार्पनेस और सभी उपलब्ध अपडेट की सूची।
- **Android UI (#115, #133, #134), Frame Skip (#132) और PanVK (#117, #118):** `Flush Memory` डिफ़ॉल्ट रूप से दृश्यमान, लैंडस्केप में कॉम्पैक्ट साइड पैनल, तेज़ फ्रेम स्किप, `bcn_patching_mode`, `"ARM"` -> `"mali"` सुधार और शेडर IR सुरक्षा।
