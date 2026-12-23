# STORM SWITCH 20.8.0
## Русский (RU)
- **Производительность (Task 3, 30-300 FPS и VRR):** добавлены режимы синхронизации кадров 144, 165, 240, 300 FPS и пользовательский лимит `30-300 FPS` (`custom_fps_limit`); `Conductor` поддерживает частоты 30-300 Гц (порог разблокированного FPS снижен с 4.17 до 3.33 мс); выбор `FIFO_LATEST_READY_EXT` / `FIFO_RELAXED_KHR` при включенном VRR; автоматический сброс бинарного кэша драйверных пайплайнов Vulkan после фонового прогрева; обновлены профили Mortal Kombat 1 (`01006560184E6000`) и оптимизированы настройки на 3X.
- **UI/UX (ПК и Android):** унифицированная система оформления `StormDesign` с семантическими вариантами кнопок `primary`/`secondary`/`success`/`danger`/`chip` и полными состояниями hover/pressed/focus/disabled во всех светлых и темных темах; исправлена невидимая кнопка «Приложить Amiibo» на ПК; проведен аудит более 20 вторичных диалогов на ПК и Android с устранением нечитаемых цветов и перезаписей стилей; полностью переработано боковое меню Android (убраны 8 дубликатов, 4 четкие категории, 18 уникальных векторных иконок) и быстрые настройки Quick Settings (3 секции, адаптивная сетка, полная навигация с геймпада/D-Pad).
- **Новые функции (Issues #114, #115, #116):** единый однопроходный конвейер постобработки Vulkan на 12 комбинируемых эффектов (резкость CAS, красочность, насыщенность, контрастность, яркость, гамма, свечение Bloom, HDR tone mapping, цветовая температура, виньетка, устранение бандинга, CRT scanlines) с 5 пресетами и живым обновлением без пересборки пайплайнов (ПК `Ctrl+Shift+E` и Android); кнопка и горячая клавиша мгновенной очистки памяти/VRAM (`enable_flush_memory`, `Ctrl+Alt+M`, JNI `flushMemoryCaches()`); переключатель кэша LRU (`use_lru_cache`).
- **Исправления ошибок (Issues #113 и Task 1/5):** исправлена регрессия Mali G77 MC9 (VUID-vkCmdDraw-None-07831/07832 для viewport/scissor, отключение `VK_KHR_synchronization2` на старых Mali, обход `A2B10G10R10` в SGSR, строгий allowlist чистых ALU-операций в `redundant_barrier_pass`, профиль PvZ BfN для Mali); нормализация тегов SGW `[RU]` -> `[RUS]`, автодобавление `ENG` для официального `RUS`, отображение `MOD - ...` без квадратных скобок в колонке языков на ПК и Android; исправлена логика «Пропустить версию» в обновлении (semver-сравнение `remote <= skipped`, автосброс при более новой версии, явный сброс пропуска при ручной проверке).
- **Android:** обновлены боковое меню, быстрые настройки, диалоги Amiibo/читов/модов/профилей/логов/сброса и диалог обновлений; добавлен `PostProcessingDialogFragment`, `framePacingModeEntries` и JNI-привязка `flushMemoryCaches()`.
- **Локализация:** добавлены и полностью переведены 84 новые строки Android (+8 единиц FPS) во всех 14 обязательных локалях и 63 новые строки Qt во всех 11 полных локалях (`100%` паритет, пройдены `verify_qt_l10n.py`, `verify_android_l10n.py` и `verifyAndroidLocalizationCompleteness`).

## English (EN)
- **Performance (Task 3, 30-300 FPS and VRR):** extended `FramePacingMode` with 144, 165, 240, 300 FPS and Custom (`custom_fps_limit` 30-300 FPS); updated `Conductor` for 30-300 Hz pacing (unlocked minimum ticks lowered from 4.17 to 3.33 ms); VRR-aware `FIFO_LATEST_READY_EXT` / `FIFO_RELAXED_KHR` swapchain selection; thread-safe Vulkan binary pipeline cache flush after background preload; tuned Mortal Kombat 1 (`01006560184E6000`) profile for 3X performance.
- **UI/UX (Desktop and Android):** unified `StormDesign` semantic button variants (`primary`/`secondary`/`success`/`danger`/`chip`) with full hover/pressed/focus/disabled states across light and dark themes; fixed invisible Apply Amiibo button on Desktop; audited 20+ secondary dialogs across Desktop and Android to eliminate broken hardcoded colors and borderless overrides; redesigned Android in-game drawer with zero duplication (8 duplicate quick items removed, 4 categorized sections, 18 unique 24dp icons) and compact 3-section Quick Settings with portrait/landscape grid and full D-pad/gamepad focus.
- **Features (Issues #114, #115, #116):** unified single-pass stackable Vulkan post-processing pipeline with 12 live effects (CAS sharpening, vibrance, saturation, contrast, brightness, gamma, bloom, HDR tone mapping, color temperature, vignette, debanding, scanlines), 5 presets, and zero pipeline rebuilds (Desktop `Ctrl+Shift+E` and Android); opt-in Flush Memory quick button and hotkey (`enable_flush_memory`, `Ctrl+Alt+M`, JNI `flushMemoryCaches()`); configurable LRU cache toggle (`use_lru_cache`).
- **Bug Fixes (Issues #113 and Tasks 1/5):** fixed Mali G77 MC9 regression (viewport/scissor count matching to eliminate VUID-vkCmdDraw-None-07831/07832, disabled `VK_KHR_synchronization2` on legacy Mali, SGSR format fallback, strict pure-ALU allowlist in `redundant_barrier_pass`, PvZ BfN Mali override); normalized SGW tags `[RU]` -> `[RUS]`, auto-added `ENG` for official `RUS`, stripped brackets from `MOD - ...` language tags on Desktop and Android; fixed Updater "Skip this version" semver logic (`remote <= skipped` suppresses auto-prompt, newer releases clear skip, manual check shows skipped version with reset control).
- **Android:** refreshed secondary dialogs, updater UI, drawer, and Quick Settings with full Material attribute theming; added `PostProcessingDialogFragment`, `framePacingModeEntries`, and `NativeLibrary.flushMemoryCaches()`.
- **Localization:** merged 84 new translatable Android strings (+8 FPS unit strings) across all mandatory locales and 63 new Qt strings across all 11 complete locales (`100%` parity, passing `verify_qt_l10n.py`, `verify_android_l10n.py`, and Gradle `verifyAndroidLocalizationCompleteness`).

## Español (ES)
- **Rendimiento:** modos de cadencia 144/165/240/300 FPS y límite personalizado 30-300 FPS, selección VRR, guardado de caché de pipelines Vulkan tras precarga y perfil ajustado de Mortal Kombat 1.
- **UI/UX:** variantes semánticas unificadas `StormDesign` (corregido el botón invisible de Amiibo), más de 20 diálogos revisados, menú lateral Android sin duplicados (4 secciones, 18 iconos) y ajustes rápidos compactos con foco D-pad.
- **Funciones (#114, #115, #116):** posprocesado Vulkan de una pasada con 12 efectos en tiempo real y 5 preajustes, botón/atajo de vaciado de memoria (`flushMemoryCaches`) y conmutador de caché LRU.
- **Correcciones (#113, SGW, Updater):** corrección de regresión Mali G77 MC9 y barreras de shaders, normalización SGW `[RU]` -> `[RUS]` con `ENG` automático y etiquetas `MOD - ...` sin corchetes, y lógica semver de omisión en el actualizador.
- **Android:** nuevos diálogos consistentes, `PostProcessingDialogFragment` y soporte completo de temas claro/oscuro.
- **Localización:** 100% de paridad en las 14 locales obligatorias de Android y 11 locales de Qt.

## Français (FR)
- **Performances :** modes 144/165/240/300 FPS et limite personnalisée 30-300 FPS, swapchain VRR, vidage sécurisé du cache binaire Vulkan après préchargement et profil Mortal Kombat 1 optimisé.
- **UI/UX :** variantes sémantiques `StormDesign` unifiées (bouton Amiibo corrigé), 20+ dialogues audités, menu latéral Android sans doublons (4 catégories, 18 icônes) et Quick Settings compacts avec navigation manette.
- **Fonctionnalités (#114, #115, #116) :** post-traitement Vulkan en une passe à 12 effets cumulables et 5 préréglages, purge mémoire manuelle (`flushMemoryCaches`) et option cache LRU.
- **Correctifs (#113, SGW, Updater) :** correctif Mali G77 MC9 et liste blanche ALU dans `redundant_barrier_pass`, normalisation SGW `[RU]` -> `[RUS]`, ajout auto `ENG`, tags `MOD - ...` sans crochets, et logique semver pour ignorer une version.
- **Android :** dialogues cohérents clair/sombre, `PostProcessingDialogFragment` et `framePacingModeEntries`.
- **Localisation :** parité 100% sur toutes les langues obligatoires Android et les 11 langues Qt.

## Deutsch (DE)
- **Leistung:** Frame-Pacing 144/165/240/300 FPS und benutzerdefiniertes 30-300-FPS-Limit, VRR-Swapchain, Vulkan-Pipeline-Cache-Flush nach Preload und abgestimmtes Mortal-Kombat-1-Profil.
- **UI/UX:** einheitliche semantische `StormDesign`-Schaltflächen (unsichtbarer Amiibo-Button behoben), 20+ Dialoge geprüft, Android-Seitenmenü ohne Duplikate (4 Kategorien, 18 Symbole) und kompakte Quick Settings mit D-Pad-Fokus.
- **Funktionen (#114, #115, #116):** einstufige Vulkan-Nachbearbeitung mit 12 Echtzeiteffekten und 5 Presets, Speicher-Leeren-Schaltfläche (`flushMemoryCaches`) und LRU-Cache-Schalter.
- **Fehlerbehebungen (#113, SGW, Updater):** Mali-G77-MC9-Regression und strenge ALU-Allowlist behoben, SGW-Normalisierung `[RU]` -> `[RUS]` mit Auto-`ENG` und `MOD - ...` ohne Klammern, sowie Semver-Überspringlogik im Updater.
- **Android:** einheitliche helle/dunkle Dialoge, `PostProcessingDialogFragment` und `framePacingModeEntries`.
- **Lokalisierung:** 100% Abdeckung in allen Pflichtsprachen von Android und allen 11 Qt-Sprachen.

## Italiano (IT)
- **Prestazioni:** modalità 144/165/240/300 FPS e limite personalizzato 30-300 FPS, swapchain VRR, flush sicuro della cache pipeline Vulkan e profilo Mortal Kombat 1 ottimizzato.
- **UI/UX:** varianti semantiche `StormDesign` unificate (pulsante Amiibo corretto), 20+ finestre riviste, menu laterale Android senza duplicati (4 sezioni, 18 icone) e Impostazioni rapide compatte con navigazione D-pad.
- **Funzionalità (#114, #115, #116):** post-elaborazione Vulkan a singolo passaggio con 12 effetti in tempo reale e 5 preset, svuotamento memoria (`flushMemoryCaches`) e selettore cache LRU.
- **Correzioni (#113, SGW, Updater):** fix Mali G77 MC9 e allowlist ALU rigorosa, normalizzazione SGW `[RU]` -> `[RUS]` con `ENG` automatico e tag `MOD - ...` senza parentesi quadre, più logica semver per saltare una versione.
- **Android:** dialoghi coerenti chiaro/scuro, `PostProcessingDialogFragment` e `framePacingModeEntries`.
- **Localizzazione:** parità 100% in tutte le lingue obbligatorie Android e 11 lingue Qt.

## Português (PT-BR)
- **Desempenho:** modos 144/165/240/300 FPS e limite personalizado 30-300 FPS, swapchain VRR, flush seguro do cache binário Vulkan e perfil Mortal Kombat 1 ajustado.
- **UI/UX:** variantes semânticas `StormDesign` unificadas (botão Amiibo corrigido), 20+ diálogos revisados, menu lateral Android sem duplicatas (4 seções, 18 ícones) e Configurações Rápidas compactas com foco D-pad.
- **Recursos (#114, #115, #116):** pós-processamento Vulkan de passagem única com 12 efeitos ao vivo e 5 predefinições, limpeza manual de memória (`flushMemoryCaches`) e opção de cache LRU.
- **Correções (#113, SGW, Updater):** correção Mali G77 MC9 e allowlist ALU estrita, normalização SGW `[RU]` -> `[RUS]` com `ENG` automático e tags `MOD - ...` sem colchetes, e lógica semver ao pular versão.
- **Android:** diálogos consistentes claro/escuro, `PostProcessingDialogFragment` e `framePacingModeEntries`.
- **Localização:** 100% de paridade em todos os idiomas obrigatórios do Android e nos 11 idiomas do Qt.

## Bahasa Indonesia (ID)
- **Performa:** mode 144/165/240/300 FPS dan batas kustom 30-300 FPS, swapchain VRR, flush cache pipeline Vulkan aman, serta profil Mortal Kombat 1 yang dioptimalkan.
- **UI/UX:** varian tombol semantik `StormDesign` terpadu (tombol Amiibo diperbaiki), 20+ dialog diaudit, sidebar Android tanpa duplikat (4 bagian, 18 ikon), dan Quick Settings ringkas dengan fokus D-pad.
- **Fitur (#114, #115, #116):** pascapemrosesan Vulkan satu lintasan dengan 12 efek langsung dan 5 preset, tombol pembersih memori (`flushMemoryCaches`), dan sakelar cache LRU.
- **Perbaikan (#113, SGW, Updater):** perbaikan Mali G77 MC9 dan allowlist ALU ketat, normalisasi SGW `[RU]` -> `[RUS]` dengan `ENG` otomatis dan tag `MOD - ...` tanpa kurung siku, serta logika semver lewati versi.
- **Android:** dialog tema terang/gelap konsisten, `PostProcessingDialogFragment`, dan `framePacingModeEntries`.
- **Lokalisasi:** paritas 100% untuk semua bahasa wajib Android dan 11 bahasa Qt.

## 日本語 (JA)
- **パフォーマンス:** 144/165/240/300 FPS およびカスタム 30-300 FPS 制限、VRR 対応スワップチェーン、バックグラウンド読込後の Vulkan パイプラインキャッシュ保存、Mortal Kombat 1 プロファイル調整を追加。
- **UI/UX:** `StormDesign` の統一ボタンバリアント（Amiibo 適用ボタンの視認性修正）、20 以上のダイアログ監査、Android サイドバーの重複排除（4 セクション・18 アイコン）、D-Pad 対応のコンパクトなクイック設定を実装。
- **新機能 (#114, #115, #116):** パイプライン再構築不要の 1 パス Vulkan ポストプロセス（12 効果・5 プリセット）、手動メモリ解放 (`flushMemoryCaches`)、LRU キャッシュ切替を追加。
- **不具合修正 (#113, SGW, Updater):** Mali G77 MC9 回帰と厳格な ALU ホワイトリストを修正、SGW タグ `[RU]` -> `[RUS]` 正規化・公式 `RUS` への `ENG` 自動追加・`MOD - ...` 括弧除去、アップデータの semver スキップ判定を修正。
- **Android:** ライト/ダーク統一ダイアログ、`PostProcessingDialogFragment`、`framePacingModeEntries` を追加。
- **ローカライズ:** Android 全必須ロケールと Qt 11 ロケールで 100% 翻訳完了。

## 한국어 (KO)
- **성능:** 144/165/240/300 FPS 및 사용자 지정 30-300 FPS 제한, VRR 스왑체인 선택, 사전 로드 후 Vulkan 파이프라인 캐시 저장, Mortal Kombat 1 프로필 최적화.
- **UI/UX:** 통합 `StormDesign` 버튼 변형(Amiibo 적용 버튼 수정), 20개 이상 대화상자 점검, 중복 없는 Android 사이드바(4개 섹션, 18개 아이콘), D-Pad 포커스를 지원하는 빠른 설정 재설계.
- **기능 (#114, #115, #116):** 파이프라인 재빌드 없는 단일 패스 Vulkan 후처리(12개 효과, 5개 프리셋), 메모리 비우기 버튼(`flushMemoryCaches`), LRU 캐시 토글 추가.
- **버그 수정 (#113, SGW, Updater):** Mali G77 MC9 회귀 및 엄격한 ALU 허용 목록 수정, SGW `[RU]` -> `[RUS]` 정규화·공식 `RUS` 자동 `ENG` 추가·`MOD - ...` 괄호 제거, 업데이터 semver 건너뛰기 로직 개선.
- **Android:** 라이트/다크 일관된 대화상자, `PostProcessingDialogFragment`, `framePacingModeEntries` 추가.
- **현지화:** Android 필수 전체 로케일 및 Qt 11개 로케일 100% 동기화 완료.

## 简体中文 (ZH-Hans)
- **性能：** 新增 144/165/240/300 FPS 及 30-300 FPS 自定义帧率上限、VRR 交换链选择、预热后安全刷新 Vulkan 二进制管线缓存及 Mortal Kombat 1 3X 调优。
- **UI/UX：** 统一 `StormDesign` 语义按钮样式（修复 Amiibo 应用按钮不可见问题），审计 20+ 个次级对话框，重构 Android 零重复侧边栏（4 大分类、18 枚独立图标）与支持手柄导航的紧凑快捷设置。
- **新功能 (#114, #115, #116)：** 单通道 Vulkan 实时叠加后处理（12 项效果与 5 组预设，无需重建管线）、手动清理内存按钮与快捷键 (`flushMemoryCaches`) 及 LRU 缓存开关。
- **问题修复 (#113, SGW, Updater)：** 修复 Mali G77 MC9 回归与严格 ALU 白名单，规范 SGW `[RU]` -> `[RUS]`、官方 `RUS` 自动补全 `ENG` 并去除 `MOD - ...` 方括号，修复更新器跳过版本的 semver 比较逻辑。
- **Android：** 统一明暗主题对话框，新增 `PostProcessingDialogFragment` 与 `framePacingModeEntries`。
- **本地化：** Android 全部必需语言与 Qt 11 种语言实现 100% 翻译一致。

## हिन्दी (HI)
- **प्रदर्शन:** 144/165/240/300 FPS और कस्टम 30-300 FPS सीमा, VRR स्वैपचेन चयन, प्रीलोड के बाद Vulkan पाइपलाइन कैश फ्लश और Mortal Kombat 1 प्रोफ़ाइल अनुकूलन।
- **UI/UX:** एकीकृत `StormDesign` बटन वेरिएंट (अदृश्य Amiibo बटन ठीक), 20+ संवादों की जांच, बिना दोहराव वाला Android साइडबार (4 अनुभाग, 18 आइकन) और D-pad समर्थित क्विक सेटिंग्स।
- **नई सुविधाएं (#114, #115, #116):** बिना पाइपलाइन रीबिल्ड 12 रीयल-टाइम प्रभावों और 5 प्रीसेट के साथ सिंगल-पास Vulkan पोस्ट-प्रोसेसिंग, मेमोरी फ्लश बटन (`flushMemoryCaches`) और LRU कैश टॉगल।
- **बग फिक्स (#113, SGW, Updater):** Mali G77 MC9 रिग्रेशन और सख्त ALU अलाउलिस्ट ठीक, SGW `[RU]` -> `[RUS]` सामान्यीकरण व `ENG` ऑटो-जोड़ तथा बिना ब्रैकेट `MOD - ...` टैग, अपडेटर में semver स्किप लॉजिक सुधार।
- **Android:** सुसंगत लाइट/डार्क डायलॉग, `PostProcessingDialogFragment` और `framePacingModeEntries`।
- **स्थानीयकरण:** सभी अनिवार्य Android लोकेल और 11 Qt लोकेल में 100% अनुवाद समानता।
