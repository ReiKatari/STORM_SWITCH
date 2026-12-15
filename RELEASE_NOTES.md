# STORM SWITCH 20.0.1
## Русский (RU)
- **Ускорение и плавность окна настроек (`ConfigureDialog` и индивидуальные настройки игр):** ленивая инициализация категорий и слотов игроков 2-8, кэширование системных шрифтов, асинхронный фоновый опрос аудиоустройств и сетевых интерфейсов, дебаунс быстрого поиска (110 мс), однопроходное оформление форм и отключение фонового 60 Гц таймера превью контроллера при скрытии. Холодное открытие окна настроек сокращено до ~288 мс.
- **Глобальное исправление обрезки текста кнопок:** обобщён движок авто-подгонки кнопок `EnsureButtonTextFit` (для `QPushButton` и `QToolButton`), исправлена обрезка кнопки «Обновить список» в браузере публичных комнат, кнопок «ОК», «Скопировать отчет», «Исправить» и диалоговых кнопок во всех 11 темах оформления; устранена рекурсия `DynamicPropertyChange` с переходом на бесшумный `thread_local` гард.
- **Улучшения ядра, рендера, аудио и Android (по результатам аудита Azahar):**
  - встроенная контрольная сумма xxHash32 (`ZSTD_c_checksumFlag = 1`) и безопасная проверка границ декомпрессии (`<= 8 GiB`) в `ZSTD`;
  - атомарная запись сохранений состояний с принудительной синхронизацией диска (`FlushFileBuffers` на Windows / `fsync` файла и родительского каталога на POSIX/Android) перед переименованием `.tmp -> .ses`;
  - `VK_ATTACHMENT_STORE_OP_DONT_CARE` для транзиентных MSAA depth/stencil вложений на тайловых GPU;
  - сглаживатель аудиовывода `OutputPacer` с нулевым выделением памяти на RT-потоке (`0.988..1.012`, мёртвая зона 1.0 без искажения тона);
  - поддержка `VK_GOOGLE_display_timing` (`VkPresentTimesInfoGOOGLE`) для плавной подачи кадров на совместимых драйверах;
  - на Android добавлен не-отладочный сборочный тип `profile` и быстрое переключение Левый стик <-> Крестовина (D-Pad) в боковом меню игры с полной локализацией на всех языках.
- **Исправления библиотеки, интерфейса и стабильности:** устранено бесконечное мерцание иконок в режиме «Список», исправлены артефакты и обрезка первой карточки в режиме «Сетка», исправлено зависание эмулятора при остановке игры, выровнена единая огранка пиллов прошивки (`FW`) и сети в статус-баре, добавлены бейджи языковых модов (`MOD - RUS`, `MOD - M. RUS` и др.) и ускорена инкрементальная сборка (`storm_version_config.h`, `sccache`, `PCH`).

## English (EN)
- **Settings Dialog Performance & Smoothness:** lazy construction of settings categories and Players 2-8, cached font enumeration, asynchronous background audio/network interface probing, 110 ms search debounce, single-pass form styling, and visibility-gated 60 Hz controller preview timer (~288 ms cold open).
- **Global Button Text Clipping Fix:** generalized `EnsureButtonTextFit` across `QPushButton` and `QToolButton` in all 11 themes, fixing clipped buttons such as Refresh List in the Public Lobby Browser, OK, Copy Report, and dialog button boxes, with a zero-event `thread_local` guard preventing recursion.
- **Core, Vulkan, Audio & Android Improvements (Azahar audit):** ZSTD xxHash32 content checksums with safe decompression bounds, durable atomic savestates (`FlushFileBuffers` / `fsync` + parent dir sync), tile-GPU MSAA depth/stencil `VK_ATTACHMENT_STORE_OP_DONT_CARE`, zero-allocation pitch-preserving audio `OutputPacer`, `VK_GOOGLE_display_timing` presentation pacing, Android non-debuggable `profile` build type, and runtime Left Stick <-> D-Pad quick swap in the in-game drawer.
- **Library, UI & Stability:** fixed List View icon flicker, Grid View card glitches and duplicates, Stop Game shutdown deadlock, unified status bar pill framing (`FW` and `Network`), language mod badges in Grid View, and faster incremental builds (`storm_version_config.h`, `sccache`, `PCH`).

## Español (ES)
- **Optimización de la ventana de configuración:** carga diferida de categorías y jugadores 2-8, sondeo asíncrono de audio y red, búsqueda con retardo de 110 ms y apertura en frío en ~288 ms.
- **Corrección global de botones recortados:** ajuste automático de ancho y padding en todos los botones (`Actualizar lista`, `Aceptar`, `Copiar informe`) en los 11 temas.
- **Mejoras del núcleo, Vulkan, audio y Android:** sumas de verificación ZSTD, guardado atómico con `FlushFileBuffers`/`fsync`, `VK_ATTACHMENT_STORE_OP_DONT_CARE` para MSAA depth/stencil, `OutputPacer` sin asignaciones, `VK_GOOGLE_display_timing` e intercambio rápido Stick izquierdo <-> Cruceta en Android.

## Français (FR)
- **Optimisation de la fenêtre des paramètres :** initialisation paresseuse des catégories et des joueurs 2-8, détection asynchrone audio/réseau, recherche fluide (110 ms) et ouverture à froid en ~288 ms.
- **Correction globale du texte tronqué sur les boutons :** ajustement automatique sur l'ensemble des boutons (`Actualiser la liste`, `OK`, `Copier le rapport`) dans les 11 thèmes.
- **Améliorations noyau, Vulkan, audio et Android :** sommes de contrôle ZSTD, sauvegardes atomiques avec `FlushFileBuffers`/`fsync`, `VK_ATTACHMENT_STORE_OP_DONT_CARE` MSAA depth/stencil, `OutputPacer` audio, `VK_GOOGLE_display_timing` et inversion rapide Stick gauche <-> Croix directionnelle sur Android.

## Deutsch (DE)
- **Schnelleres Einstellungsfenster:** Lazy-Initialisierung der Kategorien und Spieler 2-8, asynchrone Audio-/Netzwerkabfrage, 110-ms-Such-Debounce und Kaltstart in ~288 ms.
- **Globale Behebung abgeschnittener Schaltflächen:** automatische Textanpassung für alle Schaltflächen (`Liste aktualisieren`, `OK`, `Bericht kopieren`) in allen 11 Designs.
- **Kern-, Vulkan-, Audio- und Android-Verbesserungen:** ZSTD-Prüfsummen, atomare Spielstände mit `FlushFileBuffers`/`fsync`, MSAA-Depth/Stencil `VK_ATTACHMENT_STORE_OP_DONT_CARE`, Audio-`OutputPacer`, `VK_GOOGLE_display_timing` sowie schneller Wechsel Linker Stick <-> Steuerkreuz unter Android.

## Italiano (IT)
- **Finestra impostazioni più veloce e fluida:** caricamento pigro di categorie e giocatori 2-8, scansione asincrona audio/rete, debounce ricerca 110 ms e apertura a freddo in ~288 ms.
- **Correzione globale testi tagliati sui pulsanti:** ridimensionamento automatico su tutti i pulsanti (`Aggiorna elenco`, `OK`, `Copia rapporto`) in tutti gli 11 temi.
- **Miglioramenti core, Vulkan, audio e Android:** checksum ZSTD, salvataggi atomici con `FlushFileBuffers`/`fsync`, MSAA depth/stencil `VK_ATTACHMENT_STORE_OP_DONT_CARE`, `OutputPacer` audio, `VK_GOOGLE_display_timing` e scambio rapido Levetta sinistra <-> D-Pad su Android.

## Português (PT-BR)
- **Janela de configurações mais rápida:** carregamento sob demanda de categorias e jogadores 2-8, detecção assíncrona de áudio/rede, debounce de busca de 110 ms e abertura em ~288 ms.
- **Correção global de botões cortados:** ajuste automático de texto em todos os botões (`Atualizar lista`, `OK`, `Copiar relatório`) em todos os 11 temas.
- **Melhorias de núcleo, Vulkan, áudio e Android:** checksum ZSTD, savestates atômicos com `FlushFileBuffers`/`fsync`, MSAA depth/stencil `VK_ATTACHMENT_STORE_OP_DONT_CARE`, `OutputPacer` de áudio, `VK_GOOGLE_display_timing` e troca rápida Analógico esquerdo <-> Direcional no Android.

## Bahasa Indonesia (ID)
- **Optimasi jendela pengaturan:** inisialisasi tunda kategori dan pemain 2-8, pemindaian audio/jaringan asinkron, debounce pencarian 110 ms, dan waktu buka ~288 ms.
- **Perbaikan global teks tombol terpotong:** penyesuaian otomatis ukuran semua tombol di seluruh 11 tema.
- **Peningkatan inti, Vulkan, audio & Android:** checksum ZSTD, savestate atomik dengan `FlushFileBuffers`/`fsync`, MSAA depth/stencil `VK_ATTACHMENT_STORE_OP_DONT_CARE`, `OutputPacer` audio, `VK_GOOGLE_display_timing`, dan tukar cepat Stik Kiri <-> D-Pad di Android.

## 日本語 (JA)
- **設定ダイアログの高速化:** カテゴリとプレイヤー2-8の遅延生成、オーディオ/ネットワークの非同期取得、110ms検索デバウンスにより約288msで高速起動。
- **ボタン文字切れの全体修正:** 全11テーマで「リストを更新」「OK」「レポートをコピー」などのボタン幅を自動調整。
- **コア・Vulkan・オーディオ・Android改善:** ZSTDチェックサム検証、`FlushFileBuffers`/`fsync`による安全なステートセーブ、MSAA深度/ステンシルの`VK_ATTACHMENT_STORE_OP_DONT_CARE`、ゼロ確保オーディオ`OutputPacer`、`VK_GOOGLE_display_timing`、Androidゲーム内メニューでの左スティック<->十字キー切替を追加。

## 한국어 (KO)
- **설정 창 속도 및 부드러움 최적화:** 카테고리 및 플레이어 2-8 지연 생성, 오디오/네트워크 비동기 조회, 110ms 검색 디바운스로 ~288ms 만에 빠른 열기.
- **전역 버튼 텍스트 잘림 수정:** 모든 11개 테마에서 목록 새로고침, 확인, 보고서 복사 등 모든 버튼 자동 맞춤 적용.
- **코어, Vulkan, 오디오 및 Android 개선:** ZSTD 체크섬, `FlushFileBuffers`/`fsync` 원자적 세이브스테이트, MSAA depth/stencil `VK_ATTACHMENT_STORE_OP_DONT_CARE`, 무할당 `OutputPacer`, `VK_GOOGLE_display_timing`, Android 왼쪽 스틱 <-> 방향키 빠른 전환 추가.

## 简体中文 (ZH-Hans)
- **设置窗口全面提速:** 分类与玩家 2-8 延迟构建、音频与网络接口异步探测、110 毫秒搜索防抖，冷启动打开缩短至约 288 毫秒。
- **全局按钮文字裁切修复:** 统一修复全部 11 套主题中的按钮自适应排版（「刷新列表」「确定」「复制报告」等不再裁切）。
- **核心、Vulkan、音频与 Android 改进:** ZSTD 内容校验和与安全边界检查、`FlushFileBuffers`/`fsync` 原子即时存档、瓦片 GPU MSAA 深度/模板 `VK_ATTACHMENT_STORE_OP_DONT_CARE`、零分配音频 `OutputPacer`、`VK_GOOGLE_display_timing` 帧呈现节拍及 Android 侧边栏左摇杆 <-> 十字键快速切换。

## हिन्दी (HI)
- **सेटिंग्स विंडो का तेज़ और स्मूथ प्रदर्शन:** श्रेणियों और प्लेयर 2-8 की लेज़ी लोडिंग, एसिंक्रोनस ऑडियो/नेटवर्क स्कैन और 110ms सर्च डिबाउंस (~288ms में खुलता है)।
- **बटन टेक्स्ट कटने का वैश्विक समाधान:** सभी 11 थीम में सभी बटनों के लिए स्वचालित टेक्स्ट फिटिंग।
- **कोर, Vulkan, ऑडियो और Android सुधार:** ZSTD चेकसम, `FlushFileBuffers`/`fsync` एटॉमिक सेवस्टेट, MSAA depth/stencil `VK_ATTACHMENT_STORE_OP_DONT_CARE`, ऑडियो `OutputPacer`, `VK_GOOGLE_display_timing` और Android में लेफ्ट स्टिक <-> डी-पैड त्वरित स्विच।
