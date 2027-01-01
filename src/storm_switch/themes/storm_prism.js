/* =========================================================================
   STORM PRISM (5.0.0) - CANONICAL ECOSYSTEM RUNTIME MODULE SSOT JS
   Successor to STORM HYPERION 2026 (Law 76) & STORM HYPER VELVET (Laws 71-75)
   13 STORM Themes | 13 Accents | 5 Structures | 5 Icon Packs | 4 Layout Views
   Studio Tactile Precision Controls | Frosted Glass | DEF-029 Hardware Faders
   ========================================================================= */
(function (globalScope) {
  'use strict';

/* =========================================================================
   LOCALE FORMATTER (RU: comma decimal + space thousands!)
   ========================================================================= */
function fmt(n, d = 0) {
  return new Intl.NumberFormat("ru-RU", {
    minimumFractionDigits: d, maximumFractionDigits: d, useGrouping: true
  }).format(n).replace(/\u00a0|\u202f/g, " ");
}

/* =========================================================================
   13 BRAND-NEW STRUCTURALLY DIFFERENT STORM THEMES (STORM MIDNIGHT = DEFAULT!)
   ========================================================================= */
const THEMES = [
  { id: "t01", name: "STORM DAY",           mode: "light" },
  { id: "t02", name: "STORM NIGHT",         mode: "dark"  },
  { id: "t03", name: "STORM MIDNIGHT",      mode: "dark"  },
  { id: "t04", name: "STORM DREAM",         mode: "light" },
  { id: "t05", name: "STORM ELEMENTS",      mode: "light" },
  { id: "t06", name: "STORM GOTHIC",        mode: "dark"  },
  { id: "t07", name: "STORM ENERGY",        mode: "dark"  },
  { id: "t08", name: "STORM BLADE",         mode: "dark"  },
  { id: "t09", name: "STORM ELECTRO",       mode: "dark"  },
  { id: "t10", name: "STORM FANTASY",       mode: "dark"  },
  { id: "t11", name: "STORM CYBERPUNK 2077", mode: "dark"  },
  { id: "t12", name: "STORM WARHAMMER 40K",  mode: "dark"  },
  { id: "t13", name: "STORM CITY",          mode: "light" }
];

/* 13 INDEPENDENT WCAG-HARMONIZED COLOR ACCENTS */
const ACCENTS = [
  { name: "Электрик Синий", hex: "#2563eb", rgb: "37, 99, 235",  fg: "#ffffff" },
  { name: "Фиолет",         hex: "#7c3aed", rgb: "124, 58, 237", fg: "#ffffff" },
  { name: "Изумруд",        hex: "#059669", rgb: "5, 150, 105",  fg: "#ffffff" },
  { name: "Киан",           hex: "#0891b2", rgb: "8, 145, 178",  fg: "#ffffff" },
  { name: "Янтарь",         hex: "#b45309", rgb: "180, 83, 9",   fg: "#ffffff" },
  { name: "Коралл",         hex: "#ea580c", rgb: "234, 88, 12",  fg: "#ffffff" },
  { name: "Кармин",         hex: "#dc2626", rgb: "220, 38, 38",  fg: "#ffffff" },
  { name: "Роза",           hex: "#db2777", rgb: "219, 39, 119", fg: "#ffffff" },
  { name: "Индиго",         hex: "#4f46e5", rgb: "79, 70, 229",  fg: "#ffffff" },
  { name: "Бирюза",         hex: "#0f766e", rgb: "15, 118, 110", fg: "#ffffff" },
  { name: "Лайм",           hex: "#4d7c0f", rgb: "77, 124, 15",  fg: "#ffffff" },
  { name: "Охра",           hex: "#92400e", rgb: "146, 64, 14",  fg: "#ffffff" },
  { name: "Сталь",          hex: "#475569", rgb: "71, 85, 105",  fg: "#ffffff" }
];

/* 5 UNIVERSAL NAVIGATION STRUCTURES */
const STRUCTURES = [
  { id: "s1", name: "1. Сайдбар" },
  { id: "s2", name: "2. Хидер" },
  { id: "s3", name: "3. Док-футер" },
  { id: "s4", name: "4. Двойная (Рельс + Хидер)" },
  { id: "s5", name: "5. Плавающий остров" }
];

/* 5 RESTORED STORM MONOLITH ICON PACKS (studio_3d default) */
const ICON_PACKS = [
  { id: "minimal",     name: "1. Простой минимал",            desc: "Лаконичные цветные геометрические силуэты (сохраненный набор)" },
  { id: "studio_3d",   name: "2. Цветной объем (Деталь 3D)",  desc: "По умолчанию: многослойные цветные векторные иконки с объемом, тенями, бликами и микро-деталями" },
  { id: "neo_enamel",  name: "3. Цветной бейдж (Стекло)",     desc: "Насыщенные цветные эмалево-стеклянные медальоны с верхней световой линзой и детализированным центром" },
  { id: "vector_ink",  name: "4. Цветной вектор (Контур)",    desc: "Детализированные иллюстративные иконки с четкой обводкой, 4 цветными плоскостями и яркими акцентами" },
  { id: "duotone_pro", name: "5. Архитектурный дуотон",       desc: "Спокойный двухтональный векторный набор для максимально сдержанных экранов" }
];

const ICON_CATALOG = [
  { key: "home",     label: "Главная" },
  { key: "folder",   label: "Файлы" },
  { key: "layers",   label: "Слои" },
  { key: "chart",    label: "Аналитика" },
  { key: "shield",   label: "Защита" },
  { key: "settings", label: "Настройки" },
  { key: "search",   label: "Поиск" },
  { key: "play",     label: "Запуск" },
  { key: "cloud",    label: "Обновления" },
  { key: "cpu",      label: "Процессор" },
  { key: "lock",     label: "Сейф 2FA" },
  { key: "palette",  label: "Оформление" }
];

const NAV_DEFS = [
  { key: "main",   ico: "home",     label: "Рабочее пространство" },
  { key: "proj",   ico: "folder",   label: "Проекты и файлы" },
  { key: "flow",   ico: "layers",   label: "Потоки и слои" },
  { key: "stats",  ico: "chart",    label: "Аналитика" },
  { key: "shield", ico: "shield",   label: "Безопасность" },
  { key: "cfg",    ico: "settings", label: "Конфигурация" }
];

/* =========================================================================
   5 RESTORED STORM MONOLITH ICON PACKS (studio_3d default)
   Removed prism_* / sovereign_3d packs normalize gracefully to studio_3d.
   ========================================================================= */
function iconSvg(key, size = 18, onAccent = false, packOverride) {
  const rawPack = packOverride || (typeof state !== 'undefined' && state && state.iconPack) || 'studio_3d';
  return StormPrismIcons.render(key, size, rawPack, onAccent);
}

/* =========================================================================
   30 GENUINELY DIFFERENT SITE / APPLICATION ARCHETYPES
   (Zero template repetition! Every site starts in T03 STORM MIDNIGHT!)
   ========================================================================= */

/* =========================================================================
   STORM PRISM DATA & STATE (Law 79, successor to STORM HYPERION 2026)
   ========================================================================= */
const VIEW_MODES = [
  { id: "flagship",  name: "Флагман\u00a0Монолит",     desc: "Liquid Glass + 3D PBR + 2-слойный шейдер" },
  { id: "compact",   name: "Компакт\u00a0Pro",      desc: "Повышенная плотность рабочей станции" },
  { id: "minimal",   name: "Гиперминимал",     desc: "Максимум воздуха и чистая типографика" },
  { id: "cybergrid", name: "Киберсетка",       desc: "Инженерная сетка и четкие 3px контуры" }
];

const THEME_SWATCHES = {
  t01: "#ffffff", t02: "#0d1016", t03: "#18163e", t04: "#dcc6fa",
  t05: "#e4e1d5", t06: "#21172b", t07: "#15273e", t08: "#1f252d",
  t09: "#102d47", t10: "#251c45", t11: "#fcee0a", t12: "#d4af37",
  t13: "#b9c3d1"
};

const CATALOG_ITEMS = [
  { id: "c01", code: "SGW-01", name: "STORM ARCHIVATOR",        cat: "Утилиты",    plat: "Windows / Rust",  rus: true,  ra: false, gpu3d: false, rust: true,  score: "99,8%", metric: "1 420 МБ/с", art: "mono" },
  { id: "c02", code: "SGW-02", name: "STORM GAMES WORLD",       cat: "Порталы",    plat: "Web / Next 16",   rus: true,  ra: true,  gpu3d: true,  rust: false, score: "99,6%", metric: "1 482 игр",  art: "orb" },
  { id: "c03", code: "SGW-03", name: "STORM PS4 PKG SENDER",    cat: "Консоли",    plat: "Win / Android",   rus: true,  ra: false, gpu3d: false, rust: true,  score: "99,5%", metric: "112,4 МБ/с", art: "prism" },
  { id: "c04", code: "SGW-04", name: "STORM UGOOS AM9 PRO",     cat: "Прошивки",   plat: "Android TV 14",   rus: true,  ra: false, gpu3d: true,  rust: false, score: "99,9%", metric: "4K 120 Гц",  art: "wave" },
  { id: "c05", code: "SGW-05", name: "STORM HYPER EMULATOR",    cat: "Эмуляторы",  plat: "Rust / WebGPU",   rus: true,  ra: true,  gpu3d: true,  rust: true,  score: "100,0%",metric: "0,42 мс",    art: "grid" },
  { id: "c06", code: "SGW-06", name: "STORM TRANSLATE AGENT",   cat: "Локализация",plat: "Q25 Omega",       rus: true,  ra: true,  gpu3d: false, rust: true,  score: "100,0%",metric: "3 940 правил",art: "arc" },
  { id: "c07", code: "SGW-07", name: "STORM ASUS RT-87U",       cat: "Сети / VPN", plat: "Embedded Linux",  rus: true,  ra: false, gpu3d: false, rust: false, score: "99,4%", metric: "0 утечек",   art: "shield" },
  { id: "c08", code: "SGW-08", name: "STORM CHRONICLES ATTIC",  cat: "Игры",       plat: "PC / Console",    rus: true,  ra: true,  gpu3d: true,  rust: false, score: "99,7%", metric: "60,0 FPS",   art: "orb" },
  { id: "c09", code: "SGW-09", name: "STORM AUDIO STUDIO",      cat: "Медиа",      plat: "Rust / WASM",     rus: true,  ra: false, gpu3d: true,  rust: true,  score: "99,5%", metric: "24-бит 96 кГц", art: "wave" }
];

const isWebBrowser = typeof window !== "undefined" && !window.__TAURI__ && !(window.chrome && window.chrome.webview) && !window.electronAPI && !window.__STORM_DESKTOP__;

const OPTIONAL_FEATURES = {
  bigPicture:      { optInOnly: true, defaultEnabled: false },
  ecoShader:       { optInOnly: true, defaultEnabled: false },
  webAudioSfx:     { optInOnly: true, defaultEnabled: false },
  decorative3dPbr: { optInOnly: true, defaultEnabled: false },
  win11Snap:       { optInOnly: true, defaultEnabled: !isWebBrowser, desktopOnly: true }
};

const HYP = {
  viewMode: "flagship",     // flagship | compact | minimal | cybergrid
  uiScale: 1.0,
  isWebBrowser: isWebBrowser,
  optIn: {
    bigPicture: false,
    ecoShader: false,
    sound: false,
    decorative3dPbr: false,
    win11Snap: !isWebBrowser
  },
  lowPower: false,
  soundOn: false,
  shaderMode: "aurora",     // aurora | studio | grid
  glassDepth: 2,
  model3d: "crystal",       // crystal | katana | cube
  mat3d: "titanium",        // titanium | gold | neon
  cmdOpen: false,
  cmdQuery: "",
  cmdSel: 0,
  bigPicture: false,
  bpIdx: 0,
  hotkeysOpen: false,
  catFiltersOpen: true,
  catSearch: "",
  catChipRus: false,
  catChipRa: false,
  catChip3d: false,
  catChipRust: false,
  catFacet: "Все",
  droppedFiles: ["storm_release_2026.pkg (42,8 МБ)"],
  pinnedModules: [
    { id: "m1", ico: "cpu",     title: "Ядро 3D / WebGPU", sub: "60,0 FPS | 0 утечек" },
    { id: "m2", ico: "shield",  title: "Защита Kill Switch", sub: "AES-256 + DPAPI" },
    { id: "m3", ico: "cloud",   title: "Синхронизация SGW", sub: "Brotli | 12,4 мс" }
  ],
  secKillSwitch: true,
  secPqc: true,
  secDlp: true,
  secTelemetry: false,
  secBandLimit: 120
};

/* FIXED ANIMATED ROLLING ODOMETER (Always crisp visible formatted Russian digits!) */
function renderOdometer(strVal, suffix = "") {
  const chars = String(strVal).split("");
  const html = chars.map(ch => {
    if (ch >= "0" && ch <= "9") {
      const d = Number(ch);
      return `<span class="odo-digit-slot"><span class="odo-reel" style="transform:translateY(-${d * 10}%);">${[0,1,2,3,4,5,6,7,8,9].map(n => `<span>${n}</span>`).join("")}</span></span>`;
    }
    return `<span class="odo-sep">${ch === " " ? "&nbsp;" : ch}</span>`;
  }).join("");
  return `<span class="odo-wrap" aria-label="${strVal}${suffix}">${html}${suffix ? `<span style="font-size:0.54em;margin-left:5px;font-weight:700;">${suffix}</span>` : ""}</span>`;
}

function renderCoverArt(kind, code) {
  const map = {
    mono: `<polygon points="62,36 106,22 142,38 98,52" fill="var(--t-accent)" opacity="0.92"/><polygon points="62,36 98,52 98,104 62,88" fill="var(--t-fg)" opacity="0.82"/><polygon points="98,52 142,38 142,90 98,104" fill="var(--t-accent)" opacity="0.52"/>`,
    orb:  `<circle cx="105" cy="64" r="36" fill="var(--t-accent)" opacity="0.22" stroke="var(--t-fg)" stroke-width="1.8"/><circle cx="105" cy="64" r="22" fill="none" stroke="var(--t-accent)" stroke-width="3"/><circle cx="105" cy="64" r="8" fill="var(--t-fg)"/>`,
    prism:`<polygon points="105,20 148,96 62,96" fill="var(--t-accent)" opacity="0.24" stroke="var(--t-fg)" stroke-width="2"/><line x1="52" y1="74" x2="158" y2="74" stroke="var(--t-accent)" stroke-width="2.5"/>`,
    wave: `<path d="M18 76 Q62 24 105 64 T192 52" fill="none" stroke="var(--t-accent)" stroke-width="3.2"/><path d="M18 92 Q62 48 105 82 T192 70" fill="none" stroke="var(--t-fg)" stroke-width="1.4"/>`,
    grid: `<rect x="44" y="24" width="122" height="78" fill="none" stroke="var(--t-fg)" stroke-width="1.5"/><line x1="105" y1="24" x2="105" y2="102" stroke="var(--t-border-hi)" stroke-width="1"/><line x1="44" y1="63" x2="166" y2="63" stroke="var(--t-border-hi)" stroke-width="1"/><rect x="86" y="46" width="38" height="34" fill="var(--t-accent)" opacity="0.85"/>`,
    arc:  `<path d="M36 96 A68 68 0 0 1 174 96" fill="none" stroke="var(--t-accent)" stroke-width="3.5"/><path d="M58 96 A46 46 0 0 1 152 96" fill="none" stroke="var(--t-fg)" stroke-width="1.6"/><circle cx="105" cy="96" r="6" fill="var(--t-accent)"/>`,
    shield:`<path d="M105 22 L144 38 V66 C144 88 126 102 105 110 C84 102 66 88 66 66 V38 Z" fill="var(--t-accent)" opacity="0.24" stroke="var(--t-fg)" stroke-width="2"/><path d="M90 66 L101 77 L122 54" fill="none" stroke="var(--t-accent)" stroke-width="3.2" stroke-linecap="round"/>`
  };
  return `<svg width="100%" height="100%" viewBox="0 0 210 126" preserveAspectRatio="xMidYMid meet" aria-hidden="true">${map[kind] || map.orb}<text x="12" y="18" font-size="9.5" font-weight="700" fill="var(--t-fg)">${code}</text></svg>`;
}

function getFilteredCatalog() {
  const q = HYP.catSearch.trim().toLowerCase();
  return CATALOG_ITEMS.filter(it => {
    if (HYP.catFacet !== "Все" && it.cat !== HYP.catFacet) return false;
    if (HYP.catChipRus && !it.rus) return false;
    if (HYP.catChipRa && !it.ra) return false;
    if (HYP.catChip3d && !it.gpu3d) return false;
    if (HYP.catChipRust && !it.rust) return false;
    if (q && !(it.name.toLowerCase().includes(q) || it.cat.toLowerCase().includes(q) || it.plat.toLowerCase().includes(q))) return false;
    return true;
  });
}

function renderActiveWorkspace() {
  const nav = state.activeNav;
  const th = currentTheme();
  const acc = currentAccent();
  const vm = VIEW_MODES.find(v => v.id === HYP.viewMode) || VIEW_MODES[0];

  /* =======================================================================
     TAB 1: ГЛАВНАЯ (Aligned Hero Action Grid + 3-Zone 3D PBR Stage + Odometer + Law 71 DnD)
     ======================================================================= */
  if (nav === "main") {
    return `
      <section class="hyp-hero-grid">
        <div class="hyp-glass" style="display:flex;flex-direction:column;justify-content:space-between;gap:16px;">
          <div style="display:flex;flex-direction:column;gap:10px;">
            <span class="hyp-kicker"><span>STORM PRISM</span><span>|</span><span>ЭКОСИСТЕМА&nbsp;PRISM</span><span>|</span><span>${vm.name}</span></span>
            <h1 class="hyp-display">Живой объем. Тишина. Скорость 60 FPS.</h1>
            <p class="hyp-lead">Единый стандарт 2026 года (Liquid Glass, студийное 3D, чистый воздух, микроиндексы) и технологии stormgamesworld.ru: 2-слойный шейдер с защитой ЦП, Умный поиск Ctrl+K, режим Big Picture, масштаб UI, одометр и звук Web Audio.</p>
          </div>
          <!-- STRICTLY ALIGNED EQUAL-COLUMN HERO ACTION GRID (ZERO RAGGED EDGES!) -->
          <div class="hyp-hero-actions" id="hypHeroActions">
            <button data-hyp="openCmd" class="ui-btn ui-btn-primary hyp-act-primary">${iconSvg("search", 15, true)}<span>Умный поиск</span><span class="hyp-kbd">Ctrl+K</span></button>
            <button data-nav="proj" class="ui-btn">${iconSvg("folder", 15)}<span>Открыть каталог</span></button>
            <button data-hyp="toggleBP" class="ui-btn">${iconSvg("play", 15)}<span>Big Picture</span></button>
            <button data-hyp="toggleSound" class="ui-btn">${iconSvg("spark", 15)}<span>${HYP.soundOn ? "Звук UI: ВКЛ" : "Звук UI: ВЫКЛ"}</span></button>
            <button data-hyp="resetAll" class="ui-btn ui-btn-reset">${iconSvg("settings", 15)}<span>Сбросить</span></button>
          </div>
        </div>

        <!-- STRUCTURED 3-ZONE 3D PBR STAGE (Header + Pure Canvas + 2 Separate Equal 3-Col Rails!) -->
        <div class="hyp-3d-box" id="hypHero3DStage">
          <div class="hyp-3d-head">
            <span class="hyp-chip">PBR 3D | Вращайте мышью</span>
            <span class="hyp-chip" id="hypFpsBadge">60,0 FPS</span>
          </div>
          <div class="hyp-3d-viewport" id="hypHero3DViewport">
            <canvas id="hypHero3DCanvas" class="hyp-3d-canvas"></canvas>
          </div>
          <div class="hyp-3d-dock">
            <div class="hyp-3d-rail-row">
              <span class="hyp-3d-rail-lbl">Модель</span>
              <div class="hyp-seg-rail hyp-seg-3" id="hypModelRail">
                ${[
                  { id: "crystal", lbl: "Кристалл" },
                  { id: "katana",  lbl: "Катана" },
                  { id: "cube",    lbl: "Капсула" }
                ].map(m => `<button data-hyp-model="${m.id}" class="hyp-tb-btn ${HYP.model3d === m.id ? "active" : ""}">${m.lbl}</button>`).join("")}
              </div>
            </div>
            <div class="hyp-3d-rail-row">
              <span class="hyp-3d-rail-lbl">Материал</span>
              <div class="hyp-seg-rail hyp-seg-3" id="hypMatRail">
                ${[
                  { id: "titanium", lbl: "Титан" },
                  { id: "gold",     lbl: "Золото" },
                  { id: "neon",     lbl: "Неон" }
                ].map(mt => `<button data-hyp-mat="${mt.id}" class="hyp-tb-btn ${HYP.mat3d === mt.id ? "active" : ""}">${mt.lbl}</button>`).join("")}
              </div>
            </div>
          </div>
        </div>
      </section>

      <!-- ROLLING ODOMETER TELEMETRY STRIP (ZERO BLANK DIGITS!) -->
      <section class="hyp-kpi-grid">
        <div class="hyp-glass hyp-kpi-card">
          <span class="hyp-kicker">01 | КАТАЛОГ SGW</span>
          ${renderOdometer("1 482", "проектов")}
          <span style="font-size:12px;">Все 13 тем и 5 структур синхронны</span>
        </div>
        <div class="hyp-glass hyp-kpi-card">
          <span class="hyp-kicker">02 | СКОРОСТЬ КАНАЛА</span>
          ${renderOdometer("128,4", "МБ/с")}
          <span style="font-size:12px;">Brotli + Web Workers без фризов</span>
        </div>
        <div class="hyp-glass hyp-kpi-card">
          <span class="hyp-kicker">03 | ДОСТУПНОСТЬ SLA</span>
          ${renderOdometer("99,98", "%")}
          <span style="font-size:12px;">Отклик узла 12,4 мс</span>
        </div>
        <div class="hyp-glass hyp-kpi-card">
          <span class="hyp-kicker">04 | ПАМЯТЬ ПРОЦЕССА</span>
          ${renderOdometer("18,2", "МБ")}
          <span style="font-size:12px;">${HYP.lowPower ? "Эко-шейдер активен" : "2-слойный шейдер 60 FPS"}</span>
        </div>
      </section>

      <!-- LAW 71 LIVE DRAG-AND-DROP + PINNED REORDERABLE MODULES -->
      <section class="hyp-dnd-grid">
        <div class="hyp-glass" style="display:flex;flex-direction:column;gap:10px;">
          <div class="ui-single-between" style="flex-wrap:wrap;gap:6px;">
            <strong style="font-size:14px;">Закон 71: Живой Drag-and-Drop</strong>
            <span class="hyp-chip">Файлы ОС + карточки</span>
          </div>
          <div id="hypDropZone" class="hyp-dropzone" tabindex="0" role="button" aria-label="Зона перетаскивания файлов">
            ${iconSvg("cloud", 28, false)}
            <strong style="font-size:13px;">Перетащите сюда файл или карточку справа</strong>
            <span style="font-size:12px;">Также работает клик для выбора файла без обхода</span>
            <input id="hypFileInput" type="file" multiple style="display:none;"/>
          </div>
          <div style="display:flex;flex-direction:column;gap:4px;font-size:12px;">
            <strong>Принято в очереди (${HYP.droppedFiles.length}):</strong>
            ${HYP.droppedFiles.slice(-2).map(f => `<div class="hyp-chip" style="justify-content:space-between;width:100%;"><span>${f}</span><span>SHA-256 OK</span></div>`).join("")}
          </div>
        </div>

        <div class="hyp-glass" style="display:flex;flex-direction:column;gap:12px;">
          <div class="ui-single-between" style="flex-wrap:wrap;gap:6px;">
            <strong style="font-size:14px;">Закрепленные модули экосистемы</strong>
            <span style="font-size:12px;">Перетащите модуль влево или кликните</span>
          </div>
          <div class="hyp-pin-list">
            ${HYP.pinnedModules.map(m => `
              <div class="hyp-pin-tile" draggable="true" data-drag-mod="${m.title}" data-toast="Модуль активен: ${m.title}">
                <div style="display:flex;align-items:center;gap:8px;">
                  ${iconSvg(m.ico, 22, false)}
                  <strong style="font-size:12.5px;">${m.title}</strong>
                </div>
                <span style="font-size:11.5px;">${m.sub}</span>
              </div>
            `).join("")}
          </div>
          <div class="ui-prog"><span style="width:92%;"></span></div>
          <div class="ui-single-between" style="flex-wrap:wrap;gap:8px;font-size:12px;">
            <span><strong>Статус движка:</strong> ${th.name} | ${acc.name}</span>
            <button data-nav="flow" class="ui-btn" style="height:28px;padding:0 10px;font-size:11.5px;">Настроить шейдер</button>
          </div>
        </div>
      </section>
    `;
  }

  /* =======================================================================
     TAB 2: КАТАЛОГ SGW 2026 (Fixed stormgamesworld.ru - ZERO sticky overlap, Aligned Filter Grids!)
     ======================================================================= */
  if (nav === "proj") {
    const items = getFilteredCatalog();
    const facets = ["Все", "Утилиты", "Порталы", "Консоли", "Прошивки", "Эмуляторы", "Локализация", "Сети / VPN", "Игры", "Медиа"];
    return `
      <section class="hyp-cat-layout ${HYP.catFiltersOpen ? "" : "filters-closed"}">
        ${HYP.catFiltersOpen ? `
          <aside class="hyp-glass hyp-filter-panel" aria-label="Фильтры каталога">
            <div class="ui-single-between">
              <strong style="font-size:14px;">Фильтры SGW</strong>
              <button data-hyp="toggleCatFilters" class="hyp-tb-btn" style="height:26px;padding:0 8px;">Скрыть</button>
            </div>
            <div style="display:flex;flex-direction:column;gap:6px;">
              <span class="hyp-kicker">КАТЕГОРИЯ</span>
              <div class="hyp-facet-list">
                ${facets.map(fc => `
                  <button data-cat-facet="${fc}" class="hyp-tb-btn ${HYP.catFacet === fc ? "active" : ""}" style="justify-content:flex-start;width:100%;">${fc}</button>
                `).join("")}
              </div>
            </div>
            <div style="border-top:1px solid var(--t-border);padding-top:10px;display:flex;flex-direction:column;gap:8px;">
              <span class="hyp-kicker">ПАРАМЕТРЫ</span>
              <label class="ui-single-line" style="cursor:pointer;"><input type="checkbox" data-cat-chk="rus" class="ui-check" ${HYP.catChipRus ? "checked" : ""}/><span>Русский язык</span></label>
              <label class="ui-single-line" style="cursor:pointer;"><input type="checkbox" data-cat-chk="ra" class="ui-check" ${HYP.catChipRa ? "checked" : ""}/><span>RetroAchievements</span></label>
              <label class="ui-single-line" style="cursor:pointer;"><input type="checkbox" data-cat-chk="gpu3d" class="ui-check" ${HYP.catChip3d ? "checked" : ""}/><span>3D / WebGPU</span></label>
              <label class="ui-single-line" style="cursor:pointer;"><input type="checkbox" data-cat-chk="rust" class="ui-check" ${HYP.catChipRust ? "checked" : ""}/><span>Rust Native</span></label>
            </div>
          </aside>
        ` : ""}

        <div style="min-width:0;display:flex;flex-direction:column;">
          <!-- CLEAN ALIGNED CATALOG TOOLBAR + WORKING ODOMETER -->
          <div class="hyp-glass hyp-cat-toolbar">
            <div class="hyp-cat-top-row">
              <div class="hyp-cat-search-cell" style="display:flex;gap:8px;min-width:0;">
                ${!HYP.catFiltersOpen ? `<button data-hyp="toggleCatFilters" class="hyp-tb-btn" style="height:34px;">Фильтры</button>` : ""}
                <input id="hypCatSearch" type="search" value="${HYP.catSearch.replace(/"/g, "&quot;")}" placeholder="Поиск проектов, платформ, движков..." style="flex:1 1 auto;min-width:0;height:34px;padding:0 10px;border-radius:5px;border:1px solid var(--t-border-hi);background:var(--t-input-bg);color:var(--t-fg);font-family:inherit;font-size:12.5px;font-weight:600;"/>
              </div>
              <div class="hyp-chip" style="height:34px;"><span>Найдено:</span> ${renderOdometer(String(items.length))} <span>из ${CATALOG_ITEMS.length}</span></div>
              <button data-hyp="randomCat" class="ui-btn ui-btn-primary" style="height:34px;">Случайный</button>
              <button data-hyp="resetCat" class="ui-btn ui-btn-reset" style="height:34px;">Сбросить</button>
            </div>
            <div class="hyp-seg-rail hyp-seg-4">
              <button data-cat-chip="rus" class="hyp-tb-btn ${HYP.catChipRus ? "active" : ""}">RUS</button>
              <button data-cat-chip="ra" class="hyp-tb-btn ${HYP.catChipRa ? "active" : ""}">Достижения RA</button>
              <button data-cat-chip="gpu3d" class="hyp-tb-btn ${HYP.catChip3d ? "active" : ""}">3D / WebGPU</button>
              <button data-cat-chip="rust" class="hyp-tb-btn ${HYP.catChipRust ? "active" : ""}">Rust Native</button>
            </div>
          </div>

          <div class="hyp-cat-cards">
            ${items.length === 0 ? `
              <div class="hyp-glass" style="grid-column:1 / -1;text-align:center;padding:28px;">
                <strong>Ничего не найдено по текущим фильтрам</strong>
                <div style="margin-top:10px;"><button data-hyp="resetCat" class="ui-btn ui-btn-reset">Сбросить фильтры</button></div>
              </div>
            ` : items.map(it => `
              <article class="hyp-cat-card">
                <div class="hyp-cat-cover">${renderCoverArt(it.art, it.code)}</div>
                <div class="ui-single-between" style="gap:6px;">
                  <strong style="font-size:13.5px;">${it.name}</strong>
                  <span class="hyp-chip">${it.score}</span>
                </div>
                <div style="font-size:12px;">${it.cat} | ${it.plat}</div>
                <div class="ui-single-between" style="margin-top:auto;padding-top:8px;border-top:1px solid var(--t-border);">
                  <strong class="ui-tabular" style="font-size:12.5px;">${it.metric}</strong>
                  <button data-toast="Открыт проект: ${it.name}" class="ui-btn ui-btn-primary" style="height:28px;padding:0 10px;font-size:11.5px;">Открыть</button>
                </div>
              </article>
            `).join("")}
          </div>
        </div>
      </section>
    `;
  }

  /* =======================================================================
     TAB 3: ПОТОКИ И СЛОИ (2-Layer Shader + Liquid Glass Depth + Scale + View Mode)
     ======================================================================= */
  if (nav === "flow") {
    return `
      <section class="hyp-glass" style="display:flex;flex-direction:column;gap:16px;">
        <div class="ui-single-between" style="flex-wrap:wrap;gap:10px;">
          <div>
            <span class="hyp-kicker">ДВИЖОК АТМОСФЕРЫ | DATA-STORM-SHADER + LIQUID GLASS</span>
            <h2 style="margin:4px 0 0;font-size:21px;font-weight:700;">Управление слоями света, стекла и ЦП</h2>
          </div>
          <div class="hyp-eq-2" style="max-width:340px;">
            <button data-hyp="toggleLowPower" class="ui-btn ${HYP.lowPower ? "ui-btn-primary" : ""}">${HYP.lowPower ? "Эко: ВКЛ" : "Эко: ВЫКЛ"}</button>
            <button data-hyp="resetAll" class="ui-btn ui-btn-reset">Сбросить</button>
          </div>
        </div>

        <div class="hyp-grid-3">
          <div class="hyp-glass" style="display:flex;flex-direction:column;gap:10px;">
            <strong style="font-size:14px;">Слой 1: Фоновый шейдер</strong>
            <div class="hyp-seg-rail hyp-seg-3">
              <button data-hyp-shader="aurora" class="hyp-tb-btn ${HYP.shaderMode === "aurora" ? "active" : ""}">Сияние</button>
              <button data-hyp-shader="studio" class="hyp-tb-btn ${HYP.shaderMode === "studio" ? "active" : ""}">Студия</button>
              <button data-hyp-shader="grid" class="hyp-tb-btn ${HYP.shaderMode === "grid" ? "active" : ""}">Сетка</button>
            </div>
            <span style="font-size:12px;">Автоматически берет цвета из активной темы (${th.name}).</span>
          </div>

          <div class="hyp-glass" style="display:flex;flex-direction:column;gap:10px;">
            <strong style="font-size:14px;">Слой 2: Глубина Liquid Glass (${HYP.glassDepth})</strong>
            <input id="hypGlassSlider" type="range" min="1" max="3" step="1" value="${HYP.glassDepth}" style="width:100%;accent-color:var(--t-accent);cursor:pointer;"/>
            <span style="font-size:12px;">Меняет оптическое размытие, блик кромки и глубину теней.</span>
          </div>

          <div class="hyp-glass" style="display:flex;flex-direction:column;gap:10px;">
            <strong style="font-size:14px;">Слой 3: Масштаб и аудио</strong>
            <div class="hyp-seg-rail hyp-seg-4">
              <button data-hyp="scaleDown" class="hyp-tb-btn">Меньше</button>
              <button data-hyp="scaleReset" class="hyp-tb-btn">${Math.round(HYP.uiScale * 100)}%</button>
              <button data-hyp="scaleUp" class="hyp-tb-btn">Больше</button>
              <button data-hyp="toggleSound" class="hyp-tb-btn ${HYP.soundOn ? "active" : ""}">${HYP.soundOn ? "Звук: ВКЛ" : "Звук"}</button>
            </div>
            <span style="font-size:12px;">Масштаб работает без ломки верстки и горизонтального скролла.</span>
          </div>
        </div>
      </section>
    `;
  }

  /* =======================================================================
     TAB 4: АНАЛИТИКА (Live Spline Chart + Law 72 Strict Gridlined Table - Zero Mid-Word Break!)
     ======================================================================= */
  if (nav === "stats") {
    return `
      <section class="hyp-glass" style="display:flex;flex-direction:column;gap:14px;">
        <div class="ui-single-between" style="flex-wrap:wrap;gap:8px;">
          <div>
            <span class="hyp-kicker">ТЕЛЕМЕТРИЯ В РЕАЛЬНОМ ВРЕМЕНИ</span>
            <h2 style="margin:4px 0 0;font-size:21px;font-weight:700;">Производительность узлов и таблица Law 72</h2>
          </div>
          <span class="hyp-chip ui-tabular">Пик: 142,8 МБ/с | Задержка: 11,2 мс</span>
        </div>
        <canvas id="hypChartCanvas" style="width:100%;height:170px;border-radius:6px;border:1px solid var(--t-border-hi);background:var(--t-bg2);display:block;"></canvas>

        <div class="hyp-table-wrap">
          <table class="hyp-table ui-tabular">
            <thead>
              <tr>
                <th style="width:30%;">Модуль STORM</th>
                <th class="hyp-col-mob-hide" style="width:24%;">Движок / Стек</th>
                <th style="width:18%;">Память ОЗУ</th>
                <th class="hyp-col-mob-hide" style="width:14%;">Отклик</th>
                <th style="width:14%;">Статус</th>
              </tr>
            </thead>
            <tbody>
              <tr><td class="col-title"><strong>ARCHIVATOR</strong></td><td class="hyp-col-mob-hide">Rust + AVX2</td><td>18,2 МБ</td><td class="hyp-col-mob-hide">0,38 мс</td><td>PASS 100%</td></tr>
              <tr><td class="col-title"><strong>GAMES WORLD</strong></td><td class="hyp-col-mob-hide">Next 16 + Three</td><td>44,6 МБ</td><td class="hyp-col-mob-hide">12,4 мс</td><td>PASS 100%</td></tr>
              <tr><td class="col-title"><strong>PS4 PKG</strong></td><td class="hyp-col-mob-hide">Rust + OpenOrbis</td><td>21,4 МБ</td><td class="hyp-col-mob-hide">0,85 мс</td><td>PASS 100%</td></tr>
              <tr><td class="col-title"><strong>TRANSLATE</strong></td><td class="hyp-col-mob-hide">Q25 Omega</td><td>26,0 МБ</td><td class="hyp-col-mob-hide">1,12 мс</td><td>PASS 100%</td></tr>
            </tbody>
          </table>
        </div>
      </section>
    `;
  }

  /* =======================================================================
     TAB 5: БЕЗОПАСНОСТЬ (Law 72 1-to-1 Controls + Zero-Leak Telemetry)
     ======================================================================= */
  if (nav === "shield") {
    return `
      <section class="hyp-glass" style="display:flex;flex-direction:column;gap:14px;">
        <div class="ui-single-between" style="flex-wrap:wrap;gap:8px;">
          <div>
            <span class="hyp-kicker">КОНТУР БЕЗОПАСНОСТИ | TEAM 31 + TEAM 36 + TEAM 37</span>
            <h2 style="margin:4px 0 0;font-size:21px;font-weight:700;">Защита данных, Kill Switch и SHA-256</h2>
          </div>
          <button data-toast="Проверка целостности SHA-256 пройдена: 0 отклонений" class="ui-btn ui-btn-primary">Проверить SHA-256</button>
        </div>

        <div class="hyp-dnd-grid">
          <div class="hyp-glass" style="display:flex;flex-direction:column;gap:12px;">
            <strong style="font-size:14px;">Переключатели контура (Закон 72)</strong>
            <div class="ui-single-between" style="gap:10px;"><span>Kill Switch (блокировка утечек DNS / IPv6)</span><input type="checkbox" data-sec="kill" class="ui-switch" ${HYP.secKillSwitch ? "checked" : ""}/></div>
            <div class="ui-single-between" style="gap:10px;"><span>Постквантовое шифрование PQC</span><input type="checkbox" data-sec="pqc" class="ui-switch" ${HYP.secPqc ? "checked" : ""}/></div>
            <div class="ui-single-between" style="gap:10px;"><span>Корпоративная защита от утечек DLP</span><input type="checkbox" data-sec="dlp" class="ui-check" ${HYP.secDlp ? "checked" : ""}/></div>
            <div class="ui-single-between" style="gap:10px;"><span>Внешняя телеметрия (отключена)</span><input type="checkbox" data-sec="tel" class="ui-check" ${HYP.secTelemetry ? "checked" : ""}/></div>
          </div>

          <div class="hyp-glass" style="display:flex;flex-direction:column;justify-content:space-between;gap:12px;">
            <div style="display:flex;flex-direction:column;gap:8px;">
              <strong style="font-size:14px;">Лимит канала шифрования: ${HYP.secBandLimit} МБ/с</strong>
              <input id="hypBandSlider" type="range" min="20" max="250" step="10" value="${HYP.secBandLimit}" style="width:100%;accent-color:var(--t-accent);cursor:pointer;"/>
              <div class="ui-prog"><span style="width:${Math.round((HYP.secBandLimit / 250) * 100)}%;"></span></div>
            </div>
            <div class="hyp-eq-2">
              <button data-toast="Политики безопасности применены" class="ui-btn ui-btn-primary">Применить</button>
              <button data-hyp="resetSec" class="ui-btn ui-btn-reset">Сбросить</button>
            </div>
          </div>
        </div>
      </section>
    `;
  }

  /* =======================================================================
     TAB 6: КОНФИГУРАЦИЯ (Aligned Grids for 4 Views, 13 Themes w/ Swatches, 5 Structures, 5 Icon Packs + 12-Icon Matrix!)
     ======================================================================= */
  return `
    <section class="hyp-glass" style="display:flex;flex-direction:column;gap:16px;">
      <div class="ui-single-between" style="flex-wrap:wrap;gap:8px;">
        <div>
          <span class="hyp-kicker">ЕДИНЫЙ ПРОФИЛЬ ОФОРМЛЕНИЯ STORM PRISM</span>
          <h2 style="margin:4px 0 0;font-size:20px;font-weight:700;line-height:1.25;">13&nbsp;тем | 13&nbsp;акцентов | 5&nbsp;структур | 5&nbsp;иконок | 4&nbsp;вида</h2>
        </div>
        <button data-hyp="resetAll" class="ui-btn ui-btn-reset hyp-cfg-head-btn">Сбросить к стандарту</button>
      </div>

      <div style="display:flex;flex-direction:column;gap:8px;">
        <strong style="font-size:13px;">4 вида макета (активный: ${vm.name})</strong>
        <div class="hyp-grid-4">
          ${VIEW_MODES.map(v => `<button data-hyp-view="${v.id}" title="${v.desc}" class="hyp-tb-btn ${HYP.viewMode === v.id ? "active" : ""}">${v.name}</button>`).join("")}
        </div>
      </div>

      <div style="display:flex;flex-direction:column;gap:8px;">
        <strong style="font-size:13px;">13 тем STORM (активная: ${th.name})</strong>
        <div class="hyp-grid-themes">
          ${THEMES.map((t, i) => `
            <button data-th="${i}" class="hyp-tb-btn ${state.themeIdx === i ? "active" : ""}">
              <span class="hyp-swatch" style="background:${THEME_SWATCHES[t.id] || "#ffffff"};"></span>
              <span>${t.name}</span>
            </button>
          `).join("")}
        </div>
      </div>

      <div style="display:flex;flex-direction:column;gap:8px;">
        <strong style="font-size:13px;">5 структур навигации</strong>
        <div class="hyp-grid-5">
          ${STRUCTURES.map(s => `<button data-struct="${s.id}" class="hyp-tb-btn ${state.structId === s.id ? "active" : ""}">${s.name}</button>`).join("")}
        </div>
      </div>

      <div style="display:flex;flex-direction:column;gap:8px;">
        <strong style="font-size:13px;">5 комплектов иконок и единая выровненная сетка</strong>
        <div class="hyp-grid-5">
          ${ICON_PACKS.map(p => `<button data-ipack="${p.id}" class="hyp-tb-btn ${state.iconPack === p.id ? "active" : ""}">${p.name}</button>`).join("")}
        </div>
        <div class="hyp-icon-spec-grid">
          ${ICON_CATALOG.map(ic => `
            <div class="hyp-icon-spec-tile">
              ${iconSvg(ic.key, 26, false)}
              <span>${ic.label}</span>
            </div>
          `).join("")}
        </div>
      </div>
    </section>
  `;
}

function renderHyperionOverlays() {
  const cmdAll = [
    ...NAV_DEFS.map(n => ({ group: "Раздел", label: n.label, act: "nav:" + n.key })),
    ...VIEW_MODES.map(v => ({ group: "Вид макета", label: v.name, act: "view:" + v.id })),
    ...THEMES.map((t, i) => ({ group: "Тема STORM", label: t.name, act: "th:" + i })),
    { group: "Режим", label: "Big Picture (10-футовый ТВ/геймпад)", act: "bp" },
    { group: "Режим", label: "Переключить Эко-режим шейдера (Low-Power)", act: "eco" },
    { group: "Режим", label: "Переключить тактильный звук UI", act: "snd" },
    { group: "Окно",  label: "Свернуть меню в режим Только иконки", act: "io" }
  ];
  const q = HYP.cmdQuery.trim().toLowerCase();
  const matches = q ? cmdAll.filter(x => x.label.toLowerCase().includes(q) || x.group.toLowerCase().includes(q)) : cmdAll.slice(0, 10);

  return `
    <!-- CTRL+K SMART SEARCH OVERLAY -->
    <div id="hypCmdOverlay" class="hyp-overlay ${HYP.cmdOpen ? "open" : ""}" role="dialog" aria-label="Умный поиск Ctrl+K">
      <div class="hyp-cmd-box">
        <div class="win-titlebar" style="cursor:default;">
          <span class="win-title-text">Умный поиск STORM (Ctrl+K)</span>
          <button data-hyp="closeCmd" class="sys-win-btn sys-close" title="Закрыть (Esc)" aria-label="Закрыть поиск">
            <svg width="12" height="12" viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round"><path d="M3.5 3.5l9 9M12.5 3.5l-9 9"/></svg>
          </button>
        </div>
        <div style="padding:10px 12px;border-bottom:1px solid var(--t-border);">
          <input id="hypCmdInput" type="search" value="${HYP.cmdQuery.replace(/"/g, "&quot;")}" placeholder="Введите раздел, тему (Dream, City, Cyberpunk 2077, Warhammer 40K)..." style="width:100%;height:34px;padding:0 10px;border-radius:5px;border:1.5px solid var(--t-accent);background:var(--t-input-bg);color:var(--t-fg);font-family:inherit;font-size:13px;font-weight:600;"/>
        </div>
        <div class="hyp-cmd-list">
          ${matches.length === 0 ? `<div style="padding:16px;text-align:center;font-size:12.5px;">Совпадений не найдено</div>` : matches.map((m, i) => `
            <button data-cmd-exec="${m.act}" class="hyp-cmd-item ${i === HYP.cmdSel ? "selected" : ""}">
              <span>${m.label}</span>
              <span class="hyp-kbd">${m.group}</span>
            </button>
          `).join("")}
        </div>
      </div>
    </div>

    <!-- HOTKEYS MAP (?) OVERLAY -->
    <div id="hypHotkeysOverlay" class="hyp-overlay ${HYP.hotkeysOpen ? "open" : ""}" role="dialog" aria-label="Горячие клавиши">
      <div class="hyp-cmd-box" style="width:min(460px, 100%);">
        <div class="win-titlebar" style="cursor:default;">
          <span class="win-title-text">Карта горячих клавиш (?)</span>
          <button data-hyp="closeHotkeys" class="sys-win-btn sys-close" title="Закрыть (Esc)" aria-label="Закрыть карту клавиш">
            <svg width="12" height="12" viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round"><path d="M3.5 3.5l9 9M12.5 3.5l-9 9"/></svg>
          </button>
        </div>
        <div style="padding:14px;display:flex;flex-direction:column;gap:9px;font-size:12.5px;">
          <div class="ui-single-between"><span>Умный поиск по экосистеме</span><span class="hyp-kbd">Ctrl + K</span></div>
          <div class="ui-single-between"><span>Режим Big Picture (10-футовый ТВ)</span><span class="hyp-kbd">Alt + B</span></div>
          <div class="ui-single-between"><span>Переключение 5 структур навигации</span><span class="hyp-kbd">Alt + 1..5</span></div>
          <div class="ui-single-between"><span>Закрыть верхний слой / восстановить окно</span><span class="hyp-kbd">Esc</span></div>
          <div class="ui-single-between"><span>Развернуть / восстановить окно</span><span class="hyp-kbd">2x Клик по шапке</span></div>
        </div>
      </div>
    </div>

    <!-- BIG PICTURE 10-FOOT CONSOLE / GAMEPAD OVERLAY -->
    <div id="hypBPOverlay" class="hyp-overlay ${HYP.bigPicture ? "open" : ""}" role="dialog" aria-label="Режим Big Picture">
      <div class="hyp-bp-box">
        <div class="ui-single-between" style="flex-wrap:wrap;gap:10px;">
          <div>
            <span class="hyp-kicker">STORM BIG PICTURE | 10-FOOT CONSOLE OS</span>
            <h2 style="margin:4px 0 0;font-size:24px;font-weight:700;">Управление с пульта, геймпада и стрелок</h2>
          </div>
          <div class="hyp-eq-2" style="max-width:340px;">
            <span class="hyp-chip">Стрелки | Enter</span>
            <button data-hyp="closeBP" class="ui-btn ui-btn-reset">Выйти (Esc)</button>
          </div>
        </div>
        <div class="hyp-bp-grid">
          ${CATALOG_ITEMS.slice(0, 6).map((it, i) => `
            <button data-bp-open="${i}" class="hyp-bp-tile ${HYP.bpIdx === i ? "focused" : ""}">
              <div class="hyp-cat-cover" style="width:100%;">${renderCoverArt(it.art, it.code)}</div>
              <strong style="font-size:15px;">${it.name}</strong>
              <span style="font-size:12.5px;">${it.cat} | ${it.metric}</span>
            </button>
          `).join("")}
        </div>
      </div>
    </div>
  `;
}

const SNAP_ZONES = {
  "2_left":     { left: "0%",   top: "0%",  width: "50%",  height: "100%", label: "Левая половина (50%)", comp: { left: "51%", top: "0%", width: "49%", height: "100%" } },
  "2_right":    { left: "50%",  top: "0%",  width: "50%",  height: "100%", label: "Правая половина (50%)", comp: { left: "0%", top: "0%", width: "49%", height: "100%" } },
  "asym_left":  { left: "0%",   top: "0%",  width: "66%",  height: "100%", label: "Основная 2/3 (66%)", comp: { left: "67%", top: "0%", width: "33%", height: "100%" } },
  "asym_right": { left: "66%",  top: "0%",  width: "34%",  height: "100%", label: "Боковая 1/3 (34%)", comp: { left: "0%", top: "0%", width: "65%", height: "100%" } },
  "3_left":     { left: "0%",   top: "0%",  width: "33.3%",height: "100%", label: "Левая треть (33%)", comp: { left: "34.3%", top: "0%", width: "65.7%", height: "100%" } },
  "3_mid":      { left: "33.3%",top: "0%",  width: "33.4%",height: "100%", label: "Центральная треть (33%)", comp: { left: "0%", top: "0%", width: "32.3%", height: "100%" } },
  "3_right":    { left: "66.7%",top: "0%",  width: "33.3%",height: "100%", label: "Правая треть (33%)", comp: { left: "0%", top: "0%", width: "65.7%", height: "100%" } },
  "q_tr":       { left: "50%",  top: "0%",  width: "50%",  height: "50%",  label: "Правый верх (25%)", comp: { left: "0%", top: "0%", width: "49%", height: "100%" } },
  "q_br":       { left: "50%",  top: "50%", width: "50%",  height: "50%",  label: "Правый низ (25%)", comp: { left: "0%", top: "0%", width: "49%", height: "100%" } },
  "q_tl":       { left: "0%",   top: "0%",  width: "50%",  height: "50%",  label: "Левый верх (25%)", comp: { left: "51%", top: "0%", width: "49%", height: "100%" } },
  "q_bl":       { left: "0%",   top: "50%", width: "50%",  height: "50%",  label: "Левый низ (25%)", comp: { left: "51%", top: "0%", width: "49%", height: "100%" } },
  "c50_left":   { left: "0%",   top: "0%",  width: "25%",  height: "100%", label: "Левая колонка (25%)", comp: { left: "26%", top: "0%", width: "74%", height: "100%" } },
  "c50_mid":    { left: "25%",  top: "0%",  width: "50%",  height: "100%", label: "Широкий центр (50%)", comp: { left: "76%", top: "0%", width: "24%", height: "100%" } },
  "c50_right":  { left: "75%",  top: "0%",  width: "25%",  height: "100%", label: "Правая колонка (25%)", comp: { left: "0%", top: "0%", width: "74%", height: "100%" } }
};

function renderSnapFlyoutHtml() {
  if (isWebBrowser && !HYP.optIn.win11Snap) return "";
  return `
    <div id="snapFlyout" class="snap-flyout ${state.snapOpen ? "open" : ""}" role="menu" aria-label="Windows 11 Snap Layouts">
      <div class="ui-single-between">
        <span style="font-size:11.5px;font-weight:700;">Windows 11 Snap Layouts</span>
        <button data-snap="reset" class="ui-btn ui-btn-reset" style="height:22px;padding:0 7px;font-size:10.5px;">Сбросить</button>
      </div>
      <div class="snap-grid-6">
        <!-- 1. 50 | 50 -->
        <div class="snap-template" style="grid-template-columns:1fr 1fr;">
          <button data-snap="2_left" class="snap-zone" title="Левая половина 50%"></button>
          <button data-snap="2_right" class="snap-zone" title="Правая половина 50%"></button>
        </div>
        <!-- 2. 66 | 34 -->
        <div class="snap-template" style="grid-template-columns:2fr 1fr;">
          <button data-snap="asym_left" class="snap-zone" title="Левая 2/3"></button>
          <button data-snap="asym_right" class="snap-zone" title="Правая 1/3"></button>
        </div>
        <!-- 3. 33 | 33 | 33 -->
        <div class="snap-template" style="grid-template-columns:1fr 1fr 1fr;">
          <button data-snap="3_left" class="snap-zone" title="Левая треть"></button>
          <button data-snap="3_mid" class="snap-zone" title="Центральная треть"></button>
          <button data-snap="3_right" class="snap-zone" title="Правая треть"></button>
        </div>
        <!-- 4. 50 | 25+25 -->
        <div class="snap-template" style="grid-template-columns:1fr 1fr;grid-template-rows:1fr 1fr;">
          <button data-snap="2_left" class="snap-zone" style="grid-row:span 2;" title="Левая половина"></button>
          <button data-snap="q_tr" class="snap-zone" title="Правый верх"></button>
          <button data-snap="q_br" class="snap-zone" title="Правый низ"></button>
        </div>
        <!-- 5. 4 Quarters -->
        <div class="snap-template" style="grid-template-columns:1fr 1fr;grid-template-rows:1fr 1fr;">
          <button data-snap="q_tl" class="snap-zone" title="Левый верх"></button>
          <button data-snap="q_tr" class="snap-zone" title="Правый верх"></button>
          <button data-snap="q_bl" class="snap-zone" title="Левый низ"></button>
          <button data-snap="q_br" class="snap-zone" title="Правый низ"></button>
        </div>
        <!-- 6. 25 | 50 | 25 -->
        <div class="snap-template" style="grid-template-columns:1fr 2fr 1fr;">
          <button data-snap="c50_left" class="snap-zone" title="Левая 25%"></button>
          <button data-snap="c50_mid" class="snap-zone" title="Центр 50%"></button>
          <button data-snap="c50_right" class="snap-zone" title="Правая 25%"></button>
        </div>
      </div>
    </div>
  `;
}

/* =========================================================================
   5 UNIVERSAL NAVIGATION STRUCTURES RENDERER
   ========================================================================= */

/* =========================================================================
   WEB AUDIO MICRO-SFX SYNTHESIZER (Upgraded stormArcadeAtmosphere - opt-in!)
   ========================================================================= */
let hypAudioCtx = null;
function playUiTone(kind = "click") {
  if (!HYP.soundOn) return;
  try {
    if (!hypAudioCtx) hypAudioCtx = new (window.AudioContext || window.webkitAudioContext)();
    if (hypAudioCtx.state === "suspended") hypAudioCtx.resume();
    const osc = hypAudioCtx.createOscillator();
    const gain = hypAudioCtx.createGain();
    osc.connect(gain); gain.connect(hypAudioCtx.destination);
    const now = hypAudioCtx.currentTime;
    osc.type = "sine";
    if (kind === "open") {
      osc.frequency.setValueAtTime(520, now);
      osc.frequency.exponentialRampToValueAtTime(780, now + 0.08);
    } else {
      osc.frequency.setValueAtTime(640, now);
      osc.frequency.exponentialRampToValueAtTime(420, now + 0.045);
    }
    gain.gain.setValueAtTime(0.035, now);
    gain.gain.exponentialRampToValueAtTime(0.0001, now + 0.09);
    osc.start(now); osc.stop(now + 0.095);
  } catch (err) { if (typeof console !== "undefined" && console.debug) console.debug("[StormHyperion]", err); }
}

/* =========================================================================
   LIVE ENGINE MANAGER (2-Layer Shader + Hero 3D PBR + Analytics Chart + DnD)
   ========================================================================= */
let hypCleanups = [];
function stopHypEngines() {
  hypCleanups.forEach(fn => { try { fn(); } catch (err) { if (typeof console !== "undefined" && console.debug) console.debug("[StormHyperion]", err); } });
  hypCleanups = [];
}

function initCanvas2D(canvas) {
  const r = canvas.getBoundingClientRect();
  const w = Math.max(160, Math.round(r.width || canvas.parentElement.clientWidth || 640));
  const h = Math.max(120, Math.round(r.height || canvas.parentElement.clientHeight || 360));
  const dpr = Math.min(window.devicePixelRatio || 1, 1.5);
  canvas.width = Math.round(w * dpr);
  canvas.height = Math.round(h * dpr);
  const ctx = canvas.getContext("2d");
  ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
  return { ctx, w, h };
}

function startHypEngines() {
  stopHypEngines();

  const on = (el, ev, fn, opts) => {
    if (!el) return;
    el.addEventListener(ev, fn, opts);
    hypCleanups.push(() => el.removeEventListener(ev, fn, opts));
  };

  /* -----------------------------------------------------------------------
     1. 2-LAYER ADAPTIVE BACKGROUND SHADER (opt-in on Web; data-storm-shader + data-low-power-pref)
     ----------------------------------------------------------------------- */
  const shCanvas = document.getElementById("hypShaderCanvas");
  if (shCanvas && (!isWebBrowser || HYP.optIn.ecoShader)) {
    let dim = initCanvas2D(shCanvas);
    on(window, "resize", () => { dim = initCanvas2D(shCanvas); });
    const dark = currentTheme().mode === "dark";
    const thId = currentTheme().id;
    const accHex = currentAccent().hex;

    // Theme-aware shader color harmony (distinct palettes for DAY, DREAM, CITY, CYBERPUNK 2077, WARHAMMER 40K!)
    let c1 = accHex, c2 = "#06b6d4", c3 = "#a855f7";
    if (thId === "t01") { c1 = "#38bdf8"; c2 = "#2563eb"; c3 = "#fde047"; }
    else if (thId === "t04") { c1 = "#a855f7"; c2 = "#ec4899"; c3 = "#60a5fa"; }
    else if (thId === "t11") { c1 = "#fcee0a"; c2 = "#ff003c"; c3 = "#00f0ff"; }
    else if (thId === "t12") { c1 = "#d4af37"; c2 = "#b91c1c"; c3 = "#2e7d4f"; }
    else if (thId === "t13") { c1 = "#475569"; c2 = "#0284c7"; c3 = "#f59e0b"; }
    else if (HYP.shaderMode === "studio") { c1 = accHex; c2 = dark ? "#38bdf8" : "#60a5fa"; c3 = dark ? "#64748b" : "#94a3b8"; }

    const particles = Array.from({ length: 24 }, (_, i) => ({
      x: (i * 73) % 100 / 100,
      y: (i * 41) % 100 / 100,
      r: 2 + (i % 4) * 1.6,
      vx: ((i % 2 ? 1 : -1) * (0.00018 + (i % 5) * 0.00007)),
      vy: (-0.00015 - (i % 3) * 0.00008)
    }));

    let t = 0, raf = 0;
    const renderShaderFrame = () => {
      const { ctx, w, h } = dim;
      ctx.clearRect(0, 0, w, h);

      // Layer 1: Soft flowing atmospheric mesh orbs (quieted in minimal mode)
      if (HYP.viewMode !== "minimal") {
        const cols = [c1, c2, c3];
        cols.forEach((col, i) => {
          const bx = w * (0.18 + i * 0.32) + Math.sin(t + i * 2.1) * 52;
          const by = h * (0.24 + (i % 2) * 0.44) + Math.cos(t * 0.85 + i * 1.4) * 38;
          const rad = Math.max(w, h) * 0.42;
          const g = ctx.createRadialGradient(bx, by, 10, bx, by, rad);
          g.addColorStop(0, col); g.addColorStop(1, "transparent");
          ctx.globalAlpha = dark ? 0.16 : (thId === "t04" ? 0.22 : 0.12);
          ctx.fillStyle = g;
          ctx.beginPath(); ctx.arc(bx, by, rad, 0, Math.PI * 2); ctx.fill();
        });
      }

      if (HYP.shaderMode === "grid" || HYP.viewMode === "cybergrid") {
        ctx.globalAlpha = dark ? 0.10 : 0.08;
        ctx.strokeStyle = dark ? "#ffffff" : "#000000";
        ctx.lineWidth = 1;
        for (let x = 0; x < w; x += 44) { ctx.beginPath(); ctx.moveTo(x + 0.5, 0); ctx.lineTo(x + 0.5, h); ctx.stroke(); }
        for (let y = 0; y < h; y += 44) { ctx.beginPath(); ctx.moveTo(0, y + 0.5); ctx.lineTo(w, y + 0.5); ctx.stroke(); }
      }

      // Layer 2: Floating subtle bokeh particles (disabled in Eco Low-Power or Minimal mode!)
      if (!HYP.lowPower && HYP.viewMode !== "minimal") {
        ctx.globalAlpha = dark ? 0.32 : 0.24;
        particles.forEach((p, idx) => {
          p.x = (p.x + p.vx + 1) % 1;
          p.y = (p.y + p.vy + 1) % 1;
          ctx.fillStyle = idx % 2 === 0 ? c1 : c2;
          ctx.beginPath(); ctx.arc(p.x * w, p.y * h, p.r, 0, Math.PI * 2); ctx.fill();
        });
      }
      ctx.globalAlpha = 1;
    };

    const tick = () => {
      t += 0.012;
      renderShaderFrame();
      if (!HYP.lowPower) raf = requestAnimationFrame(tick);
    };
    renderShaderFrame();
    if (!HYP.lowPower) raf = requestAnimationFrame(tick);
    hypCleanups.push(() => { if (raf) cancelAnimationFrame(raf); });
  }

  /* -----------------------------------------------------------------------
     2. HERO REAL-TIME 3D PBR SCULPTURE ENGINE (opt-in on Web; Crystal / Katana / QuietCube)
     ----------------------------------------------------------------------- */
  const c3d = document.getElementById("hypHero3DCanvas");
  if (c3d && (!isWebBrowser || HYP.optIn.decorative3dPbr)) {
    let dim = initCanvas2D(c3d);
    on(window, "resize", () => { dim = initCanvas2D(c3d); });

    const matPal = {
      titanium: { base: [194, 208, 226], spec: [255, 255, 255], rim: [56, 189, 248] },
      gold:     { base: [216, 178, 58],  spec: [255, 246, 200], rim: [249, 115, 22] },
      neon:     { base: [56, 189, 248],  spec: [255, 255, 255], rim: [236, 72, 153] }
    }[HYP.mat3d] || { base: [194, 208, 226], spec: [255, 255, 255], rim: [56, 189, 248] };

    const verts = [], tris = [];
    const addBox = (x0,y0,z0,x1,y1,z1,tint=1) => {
      const o = verts.length;
      verts.push([x0,y0,z0],[x1,y0,z0],[x1,y1,z0],[x0,y1,z0],[x0,y0,z1],[x1,y0,z1],[x1,y1,z1],[x0,y1,z1]);
      [[0,1,2,3],[5,4,7,6],[4,0,3,7],[1,5,6,2],[3,2,6,7],[4,5,1,0]].forEach(q => {
        tris.push([o+q[0],o+q[1],o+q[2],tint],[o+q[0],o+q[2],o+q[3],tint]);
      });
    };

    if (HYP.model3d === "katana") {
      for (let i = 0; i < 7; i++) {
        const x0 = -0.3 + i * 0.28, x1 = x0 + 0.285;
        const y0 = 0.015 * i * i, y1 = 0.015 * (i + 1) * (i + 1);
        const hh = 0.10 * (1 - i * 0.055);
        addBox(x0, y0 - hh, -0.024, x1, y1 + hh, 0.024, 1.05);
      }
      addBox(-0.40, -0.22, -0.18, -0.30, 0.22, 0.18, 1.32);
      addBox(-1.26, -0.09, -0.06, -0.40, 0.09, 0.06, 0.56);
    } else if (HYP.model3d === "cube") {
      addBox(-0.95,-0.85,-0.85, 0.95,-0.74,0.85, 0.72);
      addBox(-0.95, 0.74,-0.85, 0.95, 0.85,0.85, 0.86);
      addBox(-0.95,-0.74,-0.85,-0.82, 0.74,0.85, 0.95);
      addBox( 0.82,-0.74,-0.85, 0.95, 0.74,0.85, 0.95);
      addBox(-0.82,-0.74,-0.85, 0.82, 0.74,-0.74, 0.82);
      addBox(-0.48,-0.18,-0.40, 0.48,-0.08, 0.14, 1.25);
    } else {
      const phi = (1 + Math.sqrt(5)) / 2, rr = 0.82;
      [[-1,phi,0],[1,phi,0],[-1,-phi,0],[1,-phi,0],[0,-1,phi],[0,1,phi],[0,-1,-phi],[0,1,-phi],[phi,0,-1],[phi,0,1],[-phi,0,-1],[-phi,0,1]]
        .forEach(v => { const l = Math.hypot(...v); verts.push([v[0]/l*rr, v[1]/l*rr, v[2]/l*rr]); });
      [[0,11,5],[0,5,1],[0,1,7],[0,7,10],[0,10,11],[1,5,9],[5,11,4],[11,10,2],[10,7,6],[7,1,8],
       [3,9,4],[3,4,2],[3,2,6],[3,6,8],[3,8,9],[4,9,5],[2,4,11],[6,2,10],[8,6,7],[9,8,1]]
        .forEach(t3 => tris.push([t3[0], t3[1], t3[2], 1.1]));
      for (let s = 0; s < 10; s++) {
        const a = s * Math.PI * 2 / 10;
        addBox(Math.cos(a)*1.32 - 0.07, -0.05, Math.sin(a)*1.32 - 0.07, Math.cos(a)*1.32 + 0.07, 0.05, Math.sin(a)*1.32 + 0.07, 1.28);
      }
    }

    let rx = -0.22, ry = 0.52, trx = rx, tryy = ry, dragging = false, lx = 0, ly = 0;
    const stage = document.getElementById("hypHero3DViewport") || document.getElementById("hypHero3DStage");
    on(stage, "pointerdown", (e) => { if (e.target.closest("button")) return; dragging = true; lx = e.clientX; ly = e.clientY; });
    on(window, "pointermove", (e) => {
      if (!dragging) return;
      tryy += (e.clientX - lx) * 0.011;
      trx += (e.clientY - ly) * 0.009;
      lx = e.clientX; ly = e.clientY;
    });
    on(window, "pointerup", () => { dragging = false; });

    const fpsBadge = document.getElementById("hypFpsBadge");
    let raf3d = 0, lastT = performance.now(), frames = 0;
    const draw3d = (now) => {
      frames++;
      if (now - lastT > 500 && fpsBadge) {
        fpsBadge.textContent = HYP.lowPower ? "Эко-пауза" : fmt((frames * 1000) / (now - lastT), 1) + " FPS";
        frames = 0; lastT = now;
      }
      if (!dragging && !HYP.lowPower) tryy += 0.0075;
      rx += (trx - rx) * 0.09;
      ry += (tryy - ry) * 0.09;

      const { ctx, w, h } = dim;
      const cx = w * 0.5, cy = h * 0.5, sc = Math.min(w, h) * 0.34;
      ctx.clearRect(0, 0, w, h);

      const halo = ctx.createRadialGradient(cx, cy, 8, cx, cy, Math.max(w, h) * 0.52);
      halo.addColorStop(0, "rgba(" + matPal.rim.join(",") + ", 0.22)");
      halo.addColorStop(1, "transparent");
      ctx.fillStyle = halo; ctx.fillRect(0, 0, w, h);

      const cxr = Math.cos(rx), sxr = Math.sin(rx), cyr = Math.cos(ry), syr = Math.sin(ry);
      const tv = verts.map(v => {
        const x1 = v[0]*cyr - v[2]*syr, z1 = v[0]*syr + v[2]*cyr;
        const y2 = v[1]*cxr - z1*sxr, z2 = v[1]*sxr + z1*cxr;
        const p = 4.6 / (4.6 + z2);
        return [cx + x1*sc*p, cy - y2*sc*p, z2, x1, y2, z2];
      });
      const L = [0.45, 0.72, -0.52];
      const dl = tris.map(([a,b,d,tint]) => {
        const va = tv[a], vb = tv[b], vd = tv[d];
        const ux = vb[3]-va[3], uy = vb[4]-va[4], uz = vb[5]-va[5];
        const vx = vd[3]-va[3], vy = vd[4]-va[4], vz = vd[5]-va[5];
        let nx = uy*vz-uz*vy, ny = uz*vx-ux*vz, nz = ux*vy-uy*vx;
        const nl = Math.hypot(nx,ny,nz) || 1; nx/=nl; ny/=nl; nz/=nl;
        const diff = Math.max(0.18, Math.abs(nx*L[0]+ny*L[1]+nz*L[2]));
        const spec = Math.pow(Math.max(0, Math.abs(nz*0.8+ny*0.45)), 12) * 0.72;
        const fres = Math.pow(1 - Math.min(1, Math.abs(nz)), 2.4) * 0.48;
        return { va, vb, vd, diff, spec, fres, tint, z: (va[2]+vb[2]+vd[2])/3 };
      }).sort((a,b) => b.z - a.z);

      for (const f of dl) {
        const r = Math.min(255, Math.round(matPal.base[0]*f.diff*f.tint + matPal.spec[0]*f.spec + matPal.rim[0]*f.fres));
        const g = Math.min(255, Math.round(matPal.base[1]*f.diff*f.tint + matPal.spec[1]*f.spec + matPal.rim[1]*f.fres));
        const b = Math.min(255, Math.round(matPal.base[2]*f.diff*f.tint + matPal.spec[2]*f.spec + matPal.rim[2]*f.fres));
        ctx.fillStyle = "rgb(" + r + "," + g + "," + b + ")";
        ctx.beginPath(); ctx.moveTo(f.va[0], f.va[1]); ctx.lineTo(f.vb[0], f.vb[1]); ctx.lineTo(f.vd[0], f.vd[1]); ctx.closePath(); ctx.fill();
      }
      raf3d = requestAnimationFrame(draw3d);
    };
    raf3d = requestAnimationFrame(draw3d);
    hypCleanups.push(() => { if (raf3d) cancelAnimationFrame(raf3d); });
  }

  /* -----------------------------------------------------------------------
     3. ANALYTICS LIVE SPLINE CHART (Tab 4)
     ----------------------------------------------------------------------- */
  const chCanvas = document.getElementById("hypChartCanvas");
  if (chCanvas) {
    const dim = initCanvas2D(chCanvas);
    const { ctx, w, h } = dim;
    const dark = currentTheme().mode === "dark";
    const acc = currentAccent().hex;
    ctx.strokeStyle = dark ? "rgba(255,255,255,0.12)" : "rgba(0,0,0,0.12)";
    for (let i = 1; i < 4; i++) {
      const y = (h / 4) * i;
      ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(w, y); ctx.stroke();
    }
    const pts = [42, 68, 61, 88, 94, 82, 118, 128, 122, 142];
    const stepX = (w - 40) / (pts.length - 1);
    ctx.beginPath();
    pts.forEach((v, i) => {
      const x = 20 + i * stepX, y = h - 20 - (v / 160) * (h - 40);
      if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
    });
    ctx.strokeStyle = acc; ctx.lineWidth = 3; ctx.stroke();
    ctx.lineTo(w - 20, h - 10); ctx.lineTo(20, h - 10); ctx.closePath();
    ctx.fillStyle = "rgba(" + currentAccent().rgb + ", 0.18)"; ctx.fill();
    pts.forEach((v, i) => {
      const x = 20 + i * stepX, y = h - 20 - (v / 160) * (h - 40);
      ctx.fillStyle = acc; ctx.beginPath(); ctx.arc(x, y, 4.2, 0, Math.PI * 2); ctx.fill();
    });
  }

  /* -----------------------------------------------------------------------
     4. LAW 71 LIVE DRAG-AND-DROP (OS files + workspace cards!)
     ----------------------------------------------------------------------- */
  const dz = document.getElementById("hypDropZone");
  const fi = document.getElementById("hypFileInput");
  if (dz) {
    on(dz, "click", () => { if (fi) fi.click(); });
    on(dz, "dragover", (e) => { e.preventDefault(); dz.classList.add("is-over"); });
    on(dz, "dragleave", () => { dz.classList.remove("is-over"); });
    on(dz, "drop", (e) => {
      e.preventDefault(); dz.classList.remove("is-over");
      const modName = e.dataTransfer && e.dataTransfer.getData("text/storm-mod");
      if (modName) {
        HYP.droppedFiles.push("Модуль: " + modName);
        playUiTone("open");
        renderAll();
        showToast("Добавлен модуль: " + modName);
        return;
      }
      const files = e.dataTransfer && e.dataTransfer.files;
      if (files && files.length) {
        Array.from(files).forEach(f => HYP.droppedFiles.push(f.name + " (" + fmt(f.size / 1024, 1) + " КБ)"));
        playUiTone("open");
        renderAll();
        showToast("Загружено файлов: " + files.length);
      }
    });
    if (fi) {
      on(fi, "change", () => {
        if (fi.files && fi.files.length) {
          Array.from(fi.files).forEach(f => HYP.droppedFiles.push(f.name + " (" + fmt(f.size / 1024, 1) + " КБ)"));
          playUiTone("open");
          renderAll();
          showToast("Выбрано файлов: " + fi.files.length);
        }
      });
    }
  }
  document.querySelectorAll("[data-drag-mod]").forEach(el => {
    on(el, "dragstart", (e) => {
      if (e.dataTransfer) e.dataTransfer.setData("text/storm-mod", el.dataset.dragMod);
    });
  });
}

function wireHyperionEvents() {
  document.querySelectorAll("[data-hyp]").forEach(b => b.onclick = () => {
    const k = b.dataset.hyp;
    playUiTone("click");
    if (k === "openCmd") { HYP.cmdOpen = true; HYP.cmdQuery = ""; HYP.cmdSel = 0; renderAll(); setTimeout(() => { const inp = document.getElementById("hypCmdInput"); if (inp) inp.focus(); }, 20); return; }
    if (k === "closeCmd") { HYP.cmdOpen = false; renderAll(); return; }
    if (k === "toggleBP") { HYP.bigPicture = !HYP.bigPicture; renderAll(); return; }
    if (k === "closeBP") { HYP.bigPicture = false; renderAll(); return; }
    if (k === "openHotkeys") { HYP.hotkeysOpen = !HYP.hotkeysOpen; renderAll(); return; }
    if (k === "closeHotkeys") { HYP.hotkeysOpen = false; renderAll(); return; }
    if (k === "toggleLowPower") { HYP.lowPower = !HYP.lowPower; renderAll(); showToast(HYP.lowPower ? "Эко-режим: шейдер на паузе" : "Шейдер 60 FPS активен"); return; }
    if (k === "toggleSound") { HYP.soundOn = !HYP.soundOn; if (HYP.soundOn) playUiTone("open"); renderAll(); showToast(HYP.soundOn ? "Звук UI включен" : "Звук UI выключен"); return; }
    if (k === "scaleDown") { HYP.uiScale = Math.max(0.85, Number((HYP.uiScale - 0.05).toFixed(2))); renderAll(); return; }
    if (k === "scaleUp") { HYP.uiScale = Math.min(1.20, Number((HYP.uiScale + 0.05).toFixed(2))); renderAll(); return; }
    if (k === "scaleReset") { HYP.uiScale = 1.0; renderAll(); return; }
    if (k === "toggleCatFilters") { HYP.catFiltersOpen = !HYP.catFiltersOpen; renderAll(); return; }
    if (k === "randomCat") {
      const list = getFilteredCatalog();
      const pick = list[Math.floor(Math.random() * list.length)] || CATALOG_ITEMS[0];
      showToast("Случайный выбор: " + pick.name);
      return;
    }
    if (k === "resetCat") {
      HYP.catSearch = ""; HYP.catFacet = "Все"; HYP.catChipRus = false; HYP.catChipRa = false; HYP.catChip3d = false; HYP.catChipRust = false;
      renderAll(); showToast("Фильтры каталога сброшены"); return;
    }
    if (k === "resetSec") {
      HYP.secKillSwitch = true; HYP.secPqc = true; HYP.secDlp = true; HYP.secTelemetry = false; HYP.secBandLimit = 120;
      renderAll(); showToast("Параметры безопасности сброшены"); return;
    }
    if (k === "resetAll") {
      HYP.viewMode = "flagship"; HYP.uiScale = 1.0; HYP.lowPower = false; HYP.shaderMode = "aurora"; HYP.glassDepth = 2; HYP.model3d = "crystal"; HYP.mat3d = "titanium";
      state.themeIdx = 2; state.accentIdx = 0; state.structId = "s2"; state.iconPack = "studio_3d"; state.iconOnly = false;
      renderAll(); showToast("Профиль STORM PRISM сброшен"); return;
    }
  });

  document.querySelectorAll("[data-hyp-view]").forEach(b => b.onclick = () => {
    HYP.viewMode = b.dataset.hypView;
    if (HYP.viewMode === "cybergrid") HYP.shaderMode = "grid";
    playUiTone("click"); renderAll();
  });
  document.querySelectorAll("[data-hyp-model]").forEach(b => b.onclick = () => { HYP.model3d = b.dataset.hypModel; playUiTone("click"); renderAll(); });
  document.querySelectorAll("[data-hyp-mat]").forEach(b => b.onclick = () => { HYP.mat3d = b.dataset.hypMat; playUiTone("click"); renderAll(); });
  document.querySelectorAll("[data-hyp-shader]").forEach(b => b.onclick = () => { HYP.shaderMode = b.dataset.hypShader; playUiTone("click"); renderAll(); });
  const gls = document.getElementById("hypGlassSlider");
  if (gls) gls.oninput = () => { HYP.glassDepth = Number(gls.value); renderAll(); };
  const bnd = document.getElementById("hypBandSlider");
  if (bnd) bnd.oninput = () => { HYP.secBandLimit = Number(bnd.value); renderAll(); };

  document.querySelectorAll("[data-cat-facet]").forEach(b => b.onclick = () => { HYP.catFacet = b.dataset.catFacet; playUiTone("click"); renderAll(); });
  document.querySelectorAll("[data-cat-chip]").forEach(b => b.onclick = () => {
    const c = b.dataset.catChip;
    if (c === "rus") HYP.catChipRus = !HYP.catChipRus;
    if (c === "ra") HYP.catChipRa = !HYP.catChipRa;
    if (c === "gpu3d") HYP.catChip3d = !HYP.catChip3d;
    if (c === "rust") HYP.catChipRust = !HYP.catChipRust;
    playUiTone("click"); renderAll();
  });
  document.querySelectorAll("[data-cat-chk]").forEach(ch => ch.onchange = () => {
    const c = ch.dataset.catChk;
    if (c === "rus") HYP.catChipRus = ch.checked;
    if (c === "ra") HYP.catChipRa = ch.checked;
    if (c === "gpu3d") HYP.catChip3d = ch.checked;
    if (c === "rust") HYP.catChipRust = ch.checked;
    renderAll();
  });
  const catIn = document.getElementById("hypCatSearch");
  if (catIn) catIn.oninput = () => {
    HYP.catSearch = catIn.value;
    const pos = catIn.selectionStart || HYP.catSearch.length;
    renderAll();
    const el = document.getElementById("hypCatSearch");
    if (el) { el.focus(); el.setSelectionRange(pos, pos); }
  };

  document.querySelectorAll("[data-sec]").forEach(ch => ch.onchange = () => {
    const k = ch.dataset.sec;
    if (k === "kill") HYP.secKillSwitch = ch.checked;
    if (k === "pqc") HYP.secPqc = ch.checked;
    if (k === "dlp") HYP.secDlp = ch.checked;
    if (k === "tel") HYP.secTelemetry = ch.checked;
    playUiTone("click");
  });

  const cmdIn = document.getElementById("hypCmdInput");
  if (cmdIn) cmdIn.oninput = () => {
    HYP.cmdQuery = cmdIn.value; HYP.cmdSel = 0;
    const pos = cmdIn.selectionStart || HYP.cmdQuery.length;
    renderAll();
    const el = document.getElementById("hypCmdInput");
    if (el) { el.focus(); el.setSelectionRange(pos, pos); }
  };
  document.querySelectorAll("[data-cmd-exec]").forEach(b => b.onclick = () => {
    const act = b.dataset.cmdExec;
    HYP.cmdOpen = false; playUiTone("open");
    if (act.startsWith("nav:")) state.activeNav = act.slice(4);
    else if (act.startsWith("view:")) HYP.viewMode = act.slice(5);
    else if (act.startsWith("th:")) state.themeIdx = Number(act.slice(3));
    else if (act === "bp") HYP.bigPicture = true;
    else if (act === "eco") HYP.lowPower = !HYP.lowPower;
    else if (act === "snd") HYP.soundOn = !HYP.soundOn;
    else if (act === "io") state.iconOnly = !state.iconOnly;
    renderAll();
  });
  document.querySelectorAll("[data-bp-open]").forEach(b => b.onclick = () => {
    HYP.bpIdx = Number(b.dataset.bpOpen);
    HYP.bigPicture = false;
    state.activeNav = "proj";
    playUiTone("open");
    renderAll();
    showToast("Big Picture -> " + CATALOG_ITEMS[HYP.bpIdx].name);
  });

  const cmdOv = document.getElementById("hypCmdOverlay");
  if (cmdOv) cmdOv.onclick = (e) => { if (e.target === cmdOv) { HYP.cmdOpen = false; renderAll(); } };
  const hkOv = document.getElementById("hypHotkeysOverlay");
  if (hkOv) hkOv.onclick = (e) => { if (e.target === hkOv) { HYP.hotkeysOpen = false; renderAll(); } };
  const bpOv = document.getElementById("hypBPOverlay");
  if (bpOv) bpOv.onclick = (e) => { if (e.target === bpOv) { HYP.bigPicture = false; renderAll(); } };
}


/* ============================================================================
   LAW 77 (G-FULL-HOTKEYS-AND-F11-FULLSCREEN): Full Keyboard Hotkeys + F11 Fullscreen Toggle/Restore
   Works identically on Russian & English keyboard layouts (e.code + e.key) with typing-input guard.
   ============================================================================ */
const HOTKEY_CATALOG = [
  { keys: "F11", action: "toggleFullscreen", label_ru: "Полный экран (открыть / вернуть обратно)" },
  { keys: "Esc", action: "escape", label_ru: "Закрыть верхний слой / выйти из полного экрана" },
  { keys: "Ctrl + K", action: "openCmd", label_ru: "Умный поиск и палитра команд" },
  { keys: "Ctrl + F", action: "focusSearch", label_ru: "Фокус на поиск в разделе" },
  { keys: "Ctrl + ,", action: "openSettings", label_ru: "Открыть настройки" },
  { keys: "Ctrl + B", action: "toggleSidebar", label_ru: "Свернуть / развернуть боковую панель" },
  { keys: "F1 / ?", action: "openHotkeys", label_ru: "Справка и карта горячих клавиш" },
  { keys: "F5 / Ctrl + R", action: "refresh", label_ru: "Обновить данные" },
  { keys: "Ctrl + S", action: "save", label_ru: "Сохранить изменения" },
  { keys: "Ctrl + Z / Y", action: "undoRedo", label_ru: "Отменить / повторить" },
  { keys: "Ctrl + + / - / 0", action: "uiScale", label_ru: "Масштаб интерфейса (+/- / 100%)" },
  { keys: "Ctrl + 1..6", action: "switchTab", label_ru: "Переключение основных вкладок" },
  { keys: "Alt + 1..5", action: "switchStruct", label_ru: "Переключение 5 структур навигации" }
];

const _fsSnapshot = { active: false, prevWinMode: "normal", prevSnapRect: null };

function isTypingTarget(target) {
  if (!target || typeof target !== "object") return false;
  const tag = String(target.tagName || "").toUpperCase();
  if (tag === "INPUT" || tag === "TEXTAREA" || tag === "SELECT") return true;
  if (target.isContentEditable) return true;
  return false;
}

function matchKeyOrCode(e, keyLower, code) {
  const k = String(e.key || "").toLowerCase();
  return k === keyLower || (code && e.code === code);
}

function isFullscreen() {
  if (typeof document === "undefined") return _fsSnapshot.active;
  return Boolean(document.fullscreenElement || document.documentElement.dataset.stormFullscreen === "1" || _fsSnapshot.active);
}

function setFullscreenDomState(active) {
  _fsSnapshot.active = Boolean(active);
  if (typeof document !== "undefined") {
    document.documentElement.dataset.stormFullscreen = _fsSnapshot.active ? "1" : "0";
    if (document.body) document.body.classList.toggle("storm-fullscreen", _fsSnapshot.active);
    try {
      document.dispatchEvent(new CustomEvent("storm:fullscreenchange", { detail: { fullscreen: _fsSnapshot.active } }));
    } catch (err) { if (typeof console !== "undefined" && console.debug) console.debug("[StormHyperion]", err); }
  }
  return _fsSnapshot.active;
}

function toggleFullscreen(forceState, hooks) {
  const targetState = typeof forceState === "boolean" ? forceState : !isFullscreen();
  const h = hooks || {};
  if (targetState && !_fsSnapshot.active && typeof h.captureState === "function") {
    const snap = h.captureState();
    _fsSnapshot.prevWinMode = snap && snap.winMode ? snap.winMode : "normal";
    _fsSnapshot.prevSnapRect = snap && snap.snapRect ? snap.snapRect : null;
  }
  // 1. Native desktop WebView2 / tao / wry IPC bridge when available (mutually exclusive with browser DOM Fullscreen API)
  let usedNativeIpc = false;
  if (typeof window !== "undefined") {
    try {
      if (window.ipc && typeof window.ipc.postMessage === "function") {
        window.ipc.postMessage(JSON.stringify({ cmd: "toggle_fullscreen", fullscreen: targetState }));
        usedNativeIpc = true;
      } else if (window.chrome && window.chrome.webview && typeof window.chrome.webview.postMessage === "function") {
        window.chrome.webview.postMessage({ cmd: "toggle_fullscreen", fullscreen: targetState });
        usedNativeIpc = true;
      }
    } catch (err) { if (typeof console !== "undefined" && console.debug) console.debug("[StormHyperion]", err); }
  }
  // 2. Browser Fullscreen API only when NOT bridged to native desktop IPC
  if (!usedNativeIpc && typeof document !== "undefined") {
    try {
      if (targetState && !document.fullscreenElement && document.documentElement && typeof document.documentElement.requestFullscreen === "function") {
        const p = document.documentElement.requestFullscreen();
        if (p && typeof p.catch === "function") p.catch((err) => { if (typeof console !== "undefined" && console.debug) console.debug("[StormHyperion:fs]", err); });
      } else if (!targetState && document.fullscreenElement && typeof document.exitFullscreen === "function") {
        const p = document.exitFullscreen();
        if (p && typeof p.catch === "function") p.catch((err) => { if (typeof console !== "undefined" && console.debug) console.debug("[StormHyperion:fs]", err); });
      }
    } catch (err) { if (typeof console !== "undefined" && console.debug) console.debug("[StormHyperion]", err); }
  }
  setFullscreenDomState(targetState);
  if (!targetState && typeof h.restoreState === "function") {
    h.restoreState({ winMode: _fsSnapshot.prevWinMode, snapRect: _fsSnapshot.prevSnapRect });
  } else if (targetState && typeof h.onEnter === "function") {
    h.onEnter();
  }
  return _fsSnapshot.active;
}

function exitFullscreen(hooks) {
  if (!isFullscreen()) return false;
  toggleFullscreen(false, hooks);
  return true;
}

function bindStormHotkeys(handlers) {
  if (typeof document === "undefined") return () => {};
  const h = handlers || {};
  const listener = (e) => {
    const ctrl = e.ctrlKey || e.metaKey;
    const typing = isTypingTarget(e.target);

    if (e.key === "F11" || e.code === "F11") {
      e.preventDefault();
      if (typeof h.onToggleFullscreen === "function") h.onToggleFullscreen();
      else toggleFullscreen(undefined, h.fullscreenHooks);
      return;
    }
    if (e.key === "Escape") {
      if (e._stormEscHandled) return;
      if (typeof StormModalStack !== "undefined" && StormModalStack && StormModalStack.peek()) {
        e.preventDefault();
        e.stopPropagation();
        if (typeof e.stopImmediatePropagation === "function") e.stopImmediatePropagation();
        e._stormEscHandled = true;
        StormModalStack.popTop();
        return;
      }
      e.preventDefault();
      if (typeof h.onEscape === "function") h.onEscape();
      else exitFullscreen(h.fullscreenHooks);
      return;
    }
    if (e.key === "F1" || e.code === "F1") {
      e.preventDefault();
      if (typeof h.onHelp === "function") h.onHelp();
      return;
    }
    if ((e.key === "F5" || e.code === "F5") || (ctrl && !e.altKey && matchKeyOrCode(e, "r", "KeyR"))) {
      if (typeof h.onRefresh === "function") { e.preventDefault(); h.onRefresh(); }
      return;
    }
    if (ctrl && !e.altKey && matchKeyOrCode(e, "k", "KeyK")) {
      if (typeof h.onCommandPalette === "function") { e.preventDefault(); h.onCommandPalette(); }
      return;
    }
    if (ctrl && !e.altKey && matchKeyOrCode(e, "f", "KeyF")) {
      if (typeof h.onSearch === "function") { e.preventDefault(); h.onSearch(); }
      return;
    }
    if (ctrl && !e.altKey && (e.key === "," || e.code === "Comma")) {
      if (typeof h.onSettings === "function") { e.preventDefault(); h.onSettings(); }
      return;
    }
    if (ctrl && !e.altKey && matchKeyOrCode(e, "b", "KeyB")) {
      if (typeof h.onToggleSidebar === "function") { e.preventDefault(); h.onToggleSidebar(); }
      return;
    }
    if (ctrl && !e.altKey && matchKeyOrCode(e, "s", "KeyS")) {
      if (typeof h.onSave === "function") { e.preventDefault(); h.onSave(); }
      return;
    }
    if (ctrl && !e.altKey && (!typing || h.allowUndoInInputs === true) && !e.shiftKey && matchKeyOrCode(e, "z", "KeyZ")) {
      if (typeof h.onUndo === "function") { e.preventDefault(); h.onUndo(); }
      return;
    }
    if (ctrl && !e.altKey && (!typing || h.allowUndoInInputs === true) && (matchKeyOrCode(e, "y", "KeyY") || (e.shiftKey && matchKeyOrCode(e, "z", "KeyZ")))) {
      if (typeof h.onRedo === "function") { e.preventDefault(); h.onRedo(); }
      return;
    }
    if (ctrl && !e.altKey && (e.key === "+" || e.key === "=" || e.code === "Equal" || e.code === "NumpadAdd")) {
      if (typeof h.onScaleUp === "function") { e.preventDefault(); h.onScaleUp(); }
      return;
    }
    if (ctrl && !e.altKey && (e.key === "-" || e.code === "Minus" || e.code === "NumpadSubtract")) {
      if (typeof h.onScaleDown === "function") { e.preventDefault(); h.onScaleDown(); }
      return;
    }
    if (ctrl && !e.altKey && (e.key === "0" || e.code === "Digit0" || e.code === "Numpad0")) {
      if (typeof h.onScaleReset === "function") { e.preventDefault(); h.onScaleReset(); }
      return;
    }
    if (ctrl && !e.altKey && !e.shiftKey && e.code && /^Digit[1-9]$/.test(e.code)) {
      if (typeof h.onSwitchTab === "function") { e.preventDefault(); h.onSwitchTab(Number(e.code.slice(5)) - 1); }
      return;
    }
    if (e.altKey && !ctrl && e.code && /^Digit[1-5]$/.test(e.code)) {
      if (typeof h.onSwitchStructure === "function") { e.preventDefault(); h.onSwitchStructure("s" + e.code.slice(5)); }
      return;
    }
    if (e.altKey && !ctrl && e.key === "Enter") {
      if (typeof h.onAltEnterFullscreen === "function") { e.preventDefault(); h.onAltEnterFullscreen(); }
      return;
    }
    if (!typing && !ctrl && !e.altKey) {
      if (e.key === "?" && typeof h.onHelp === "function") { e.preventDefault(); h.onHelp(); return; }
      if (e.key === "/" && typeof h.onSearch === "function") { e.preventDefault(); h.onSearch(); return; }
    }
  };
  const fsHandler = () => {
    const active = Boolean(document.fullscreenElement);
    const wasActive = _fsSnapshot.active;
    setFullscreenDomState(active);
    if (!active && wasActive && h.fullscreenHooks && typeof h.fullscreenHooks.restoreState === "function") {
      h.fullscreenHooks.restoreState({ winMode: _fsSnapshot.prevWinMode, snapRect: _fsSnapshot.prevSnapRect });
    }
  };
  document.addEventListener("keydown", listener);
  document.addEventListener("fullscreenchange", fsHandler);
  return () => {
    document.removeEventListener("keydown", listener);
    document.removeEventListener("fullscreenchange", fsHandler);
  };
}


/* =========================================================================
   STUDIO TACTILE / PRECISION CONTROLS MODULE v2.0 (Law 76 Part E)
   Gate: G-STUDIO-TACTILE-PRECISION-CONTROLS
   - createRotaryKnob(container, opts)      [Machined 3D SVG + illuminated ticks + dual-layer arc]
   - createSpectrumAnalyzer(container, opts) [13-band OLED optical + peak-hold + reflection]
   - createStepSequencer(container, opts)   [16-step tactile silicone pads + musical note labels]
   - createPulseSynthEngine(opts)           [Web Audio subtractive DSP + waveshaper + compressor]
   - initSplitResizer(splitterEl, leftEl, containerEl, opts)
   - initBlockResizer(handleEl, opts)       [Flexible X/Y block sizing via CSS custom property]
   Silent-background safe: AudioContext created strictly on user gesture.
   Zero empty catch blocks (DEF-028).
   ========================================================================= */
const StudioTactile = (function () {
  const NOTE_NAMES = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"];
  let _knobSeq = 0;

  const ST_PRESETS = {
    pulse08: {
      id: "pulse08",
      name: "PRISM PULSE",
      bpm: 124,
      waveform: "sawtooth",
      cutoff: 68,
      decay: 44,
      resonance: 32,
      drive: 24,
      steps: [1, 0, 1, 0, 0, 1, 0, 1, 1, 0, 1, 0, 0, 1, 0, 1],
      notes: [55, 55, 67, 55, 62, 58, 55, 65, 55, 67, 70, 62, 55, 60, 65, 67]
    },
    cyber: {
      id: "cyber",
      name: "Кибер-бас",
      bpm: 132,
      waveform: "square",
      cutoff: 54,
      decay: 36,
      resonance: 52,
      drive: 58,
      steps: [1, 1, 0, 1, 1, 0, 1, 0, 1, 1, 0, 1, 0, 1, 1, 0],
      notes: [43, 43, 55, 46, 43, 43, 50, 48, 43, 43, 55, 53, 46, 48, 50, 43]
    },
    sub: {
      id: "sub",
      name: "Глубокий саб",
      bpm: 112,
      waveform: "triangle",
      cutoff: 38,
      decay: 72,
      resonance: 24,
      drive: 34,
      steps: [1, 0, 0, 0, 1, 0, 1, 0, 1, 0, 0, 1, 0, 0, 1, 0],
      notes: [36, 36, 43, 36, 41, 36, 48, 43, 36, 36, 39, 43, 41, 36, 46, 39]
    },
    arp: {
      id: "arp",
      name: "Кристалл-арп",
      bpm: 138,
      waveform: "sine",
      cutoff: 82,
      decay: 56,
      resonance: 40,
      drive: 16,
      steps: [1, 0, 1, 1, 1, 0, 1, 0, 1, 1, 0, 1, 1, 0, 1, 1],
      notes: [60, 64, 67, 71, 72, 67, 71, 64, 60, 67, 72, 76, 74, 71, 67, 64]
    }
  };

  function clamp(v, min, max) {
    return Math.min(max, Math.max(min, v));
  }

  function midiToHz(midi) {
    return 440 * Math.pow(2, (midi - 69) / 12);
  }

  function midiToNote(midi) {
    const m = Math.round(Number(midi) || 60);
    return NOTE_NAMES[((m % 12) + 12) % 12] + String(Math.floor(m / 12) - 1);
  }

  function polarToCartesian(cx, cy, r, angleDeg) {
    const rad = ((angleDeg - 90) * Math.PI) / 180;
    return { x: cx + r * Math.cos(rad), y: cy + r * Math.sin(rad) };
  }

  function describeArc(cx, cy, r, startDeg, endDeg) {
    if (Math.abs(endDeg - startDeg) < 0.01) return "";
    const start = polarToCartesian(cx, cy, r, endDeg);
    const end = polarToCartesian(cx, cy, r, startDeg);
    const largeArc = endDeg - startDeg <= 180 ? "0" : "1";
    return `M ${start.x.toFixed(2)} ${start.y.toFixed(2)} A ${r} ${r} 0 ${largeArc} 0 ${end.x.toFixed(2)} ${end.y.toFixed(2)}`;
  }

  function logWarn(scope, err) {
    if (typeof console !== "undefined" && typeof console.warn === "function") {
      console.warn("[StormStudioTactile:" + scope + "]", err);
    }
  }

  function createRotaryKnob(container, opts) {
    if (!container) return null;
    _knobSeq += 1;
    const uid = "stKnob" + String(_knobSeq);
    const cfg = Object.assign({
      label: "PARAM",
      min: 0,
      max: 100,
      step: 1,
      value: 50,
      defaultValue: 50,
      format: (v) => String(Math.round(v)) + "%",
      onChange: null
    }, opts || {});

    let value = clamp(Number(cfg.value), cfg.min, cfg.max);
    const svgNS = "http://www.w3.org/2000/svg";

    const root = document.createElement("div");
    root.className = "st-knob";
    root.setAttribute("role", "slider");
    root.setAttribute("tabindex", "0");
    root.setAttribute("aria-label", cfg.label);
    root.setAttribute("aria-valuemin", String(cfg.min));
    root.setAttribute("aria-valuemax", String(cfg.max));

    const svg = document.createElementNS(svgNS, "svg");
    svg.setAttribute("viewBox", "0 0 96 96");
    svg.setAttribute("class", "st-knob-svg");
    svg.setAttribute("aria-hidden", "true");

    // Per-instance defs for 3D machined metallic cap gradient (zero ID collisions!)
    const defs = document.createElementNS(svgNS, "defs");
    const capGrad = document.createElementNS(svgNS, "radialGradient");
    capGrad.setAttribute("id", uid + "_cap");
    capGrad.setAttribute("cx", "42%");
    capGrad.setAttribute("cy", "22%");
    capGrad.setAttribute("r", "80%");
    const stop1 = document.createElementNS(svgNS, "stop");
    stop1.setAttribute("offset", "0%");
    stop1.setAttribute("stop-color", "var(--st-knob-cap-a)");
    const stop2 = document.createElementNS(svgNS, "stop");
    stop2.setAttribute("offset", "58%");
    stop2.setAttribute("stop-color", "var(--st-knob-cap-b)");
    const stop3 = document.createElementNS(svgNS, "stop");
    stop3.setAttribute("offset", "100%");
    stop3.setAttribute("stop-color", "var(--st-knob-cap-c)");
    capGrad.appendChild(stop1);
    capGrad.appendChild(stop2);
    capGrad.appendChild(stop3);

    const arcGrad = document.createElementNS(svgNS, "linearGradient");
    arcGrad.setAttribute("id", uid + "_arc");
    arcGrad.setAttribute("x1", "0%");
    arcGrad.setAttribute("y1", "100%");
    arcGrad.setAttribute("x2", "100%");
    arcGrad.setAttribute("y2", "0%");
    const ag1 = document.createElementNS(svgNS, "stop");
    ag1.setAttribute("offset", "0%");
    ag1.setAttribute("stop-color", "var(--t-accent)");
    const ag2 = document.createElementNS(svgNS, "stop");
    ag2.setAttribute("offset", "100%");
    ag2.setAttribute("stop-color", "#7dd3fc");
    arcGrad.appendChild(ag1);
    arcGrad.appendChild(ag2);

    const glowFilt = document.createElementNS(svgNS, "filter");
    glowFilt.setAttribute("id", uid + "_glow");
    glowFilt.setAttribute("x", "-35%");
    glowFilt.setAttribute("y", "-35%");
    glowFilt.setAttribute("width", "170%");
    glowFilt.setAttribute("height", "170%");
    const blur = document.createElementNS(svgNS, "feGaussianBlur");
    blur.setAttribute("stdDeviation", "2.2");
    blur.setAttribute("result", "b");
    const merge = document.createElementNS(svgNS, "feMerge");
    const mn1 = document.createElementNS(svgNS, "feMergeNode");
    mn1.setAttribute("in", "b");
    const mn2 = document.createElementNS(svgNS, "feMergeNode");
    mn2.setAttribute("in", "SourceGraphic");
    merge.appendChild(mn1);
    merge.appendChild(mn2);
    glowFilt.appendChild(blur);
    glowFilt.appendChild(merge);

    defs.appendChild(capGrad);
    defs.appendChild(arcGrad);
    defs.appendChild(glowFilt);
    svg.appendChild(defs);

    const shadow = document.createElementNS(svgNS, "ellipse");
    shadow.setAttribute("cx", "48");
    shadow.setAttribute("cy", "52");
    shadow.setAttribute("rx", "25");
    shadow.setAttribute("ry", "23.5");
    shadow.setAttribute("fill", "rgba(0,0,0,0.34)");

    // 29 ultra-fine precision radial ticks
    const tickGroup = document.createElementNS(svgNS, "g");
    const ticks = [];
    const tickCount = 29;
    for (let i = 0; i < tickCount; i += 1) {
      const ang = -135 + (i / (tickCount - 1)) * 270;
      const major = i % 7 === 0;
      const p1 = polarToCartesian(48, 48, 40.5, ang);
      const p2 = polarToCartesian(48, 48, major ? 45.8 : 43.8, ang);
      const ln = document.createElementNS(svgNS, "line");
      ln.setAttribute("x1", p1.x.toFixed(2));
      ln.setAttribute("y1", p1.y.toFixed(2));
      ln.setAttribute("x2", p2.x.toFixed(2));
      ln.setAttribute("y2", p2.y.toFixed(2));
      ln.setAttribute("stroke", "var(--st-knob-tick)");
      ln.setAttribute("stroke-width", major ? "1.35" : "0.95");
      ln.setAttribute("stroke-linecap", "round");
      tickGroup.appendChild(ln);
      ticks.push({ el: ln, ang });
    }

    const track = document.createElementNS(svgNS, "path");
    track.setAttribute("d", describeArc(48, 48, 34, -135, 135));
    track.setAttribute("fill", "none");
    track.setAttribute("stroke", "var(--st-knob-track)");
    track.setAttribute("stroke-width", "3.0");
    track.setAttribute("stroke-linecap", "round");

    const arcGlow = document.createElementNS(svgNS, "path");
    arcGlow.setAttribute("fill", "none");
    arcGlow.setAttribute("stroke", `url(#${uid}_arc)`);
    arcGlow.setAttribute("stroke-opacity", "0.34");
    arcGlow.setAttribute("stroke-width", "6.2");
    arcGlow.setAttribute("stroke-linecap", "round");

    const arc = document.createElementNS(svgNS, "path");
    arc.setAttribute("fill", "none");
    arc.setAttribute("stroke", `url(#${uid}_arc)`);
    arc.setAttribute("stroke-width", "2.9");
    arc.setAttribute("stroke-linecap", "round");
    arc.setAttribute("filter", `url(#${uid}_glow)`);

    const cap = document.createElementNS(svgNS, "circle");
    cap.setAttribute("cx", "48");
    cap.setAttribute("cy", "48");
    cap.setAttribute("r", "25");
    cap.setAttribute("fill", `url(#${uid}_cap)`);
    cap.setAttribute("stroke", "var(--st-knob-ring)");
    cap.setAttribute("stroke-width", "1.2");

    const groove = document.createElementNS(svgNS, "circle");
    groove.setAttribute("cx", "48");
    groove.setAttribute("cy", "48");
    groove.setAttribute("r", "21");
    groove.setAttribute("fill", "none");
    groove.setAttribute("stroke", "rgba(255,255,255,0.06)");
    groove.setAttribute("stroke-width", "0.9");

    const specArc = document.createElementNS(svgNS, "path");
    specArc.setAttribute("d", describeArc(48, 48, 24, -72, 40));
    specArc.setAttribute("fill", "none");
    specArc.setAttribute("stroke", "rgba(255,255,255,0.22)");
    specArc.setAttribute("stroke-width", "1.0");
    specArc.setAttribute("stroke-linecap", "round");

    const needleGlow = document.createElementNS(svgNS, "line");
    needleGlow.setAttribute("x1", "48");
    needleGlow.setAttribute("y1", "39");
    needleGlow.setAttribute("x2", "48");
    needleGlow.setAttribute("y2", "25.5");
    needleGlow.setAttribute("stroke", "var(--t-accent)");
    needleGlow.setAttribute("stroke-width", "3.0");
    needleGlow.setAttribute("stroke-opacity", "0.28");
    needleGlow.setAttribute("stroke-linecap", "round");

    const needle = document.createElementNS(svgNS, "line");
    needle.setAttribute("x1", "48");
    needle.setAttribute("y1", "40");
    needle.setAttribute("x2", "48");
    needle.setAttribute("y2", "25.5");
    needle.setAttribute("stroke", "var(--st-knob-needle)");
    needle.setAttribute("stroke-width", "1.85");
    needle.setAttribute("stroke-linecap", "round");

    const hub = document.createElementNS(svgNS, "circle");
    hub.setAttribute("cx", "48");
    hub.setAttribute("cy", "48");
    hub.setAttribute("r", "2.0");
    hub.setAttribute("fill", "var(--t-accent)");

    svg.appendChild(shadow);
    svg.appendChild(tickGroup);
    svg.appendChild(track);
    svg.appendChild(arcGlow);
    svg.appendChild(arc);
    svg.appendChild(cap);
    svg.appendChild(groove);
    svg.appendChild(specArc);
    svg.appendChild(needleGlow);
    svg.appendChild(needle);
    svg.appendChild(hub);

    const meta = document.createElement("div");
    meta.className = "st-knob-meta";
    const lbl = document.createElement("span");
    lbl.className = "st-knob-label";
    lbl.textContent = cfg.label;
    const valEl = document.createElement("span");
    valEl.className = "st-knob-value";
    meta.appendChild(lbl);
    meta.appendChild(valEl);

    root.appendChild(svg);
    root.appendChild(meta);
    container.appendChild(root);

    function paint() {
      const ratio = (value - cfg.min) / (cfg.max - cfg.min || 1);
      const angle = -135 + ratio * 270;
      const d = describeArc(48, 48, 34, -135, angle);
      arc.setAttribute("d", d);
      arcGlow.setAttribute("d", d);
      const op = ratio > 0.005 ? "1" : "0";
      arc.style.opacity = op;
      arcGlow.style.opacity = ratio > 0.005 ? "0.42" : "0";
      needle.setAttribute("transform", `rotate(${angle.toFixed(2)} 48 48)`);
      needleGlow.setAttribute("transform", `rotate(${angle.toFixed(2)} 48 48)`);
      for (let i = 0; i < ticks.length; i += 1) {
        const lit = ticks[i].ang <= angle + 1.5;
        ticks[i].el.setAttribute("stroke", lit ? "var(--t-accent)" : "var(--st-knob-tick)");
        ticks[i].el.style.opacity = lit ? "1" : "0.75";
      }
      const formatted = cfg.format(value);
      valEl.textContent = formatted;
      root.setAttribute("aria-valuenow", String(Math.round(value)));
      root.setAttribute("aria-valuetext", formatted);
    }

    function setValue(nextVal, emit) {
      const snapped = Math.round(clamp(Number(nextVal), cfg.min, cfg.max) / cfg.step) * cfg.step;
      const bounded = clamp(snapped, cfg.min, cfg.max);
      if (bounded === value && emit !== "force") return value;
      value = bounded;
      paint();
      if (emit && typeof cfg.onChange === "function") {
        cfg.onChange(value);
      }
      return value;
    }

    let dragging = false;
    let startY = 0;
    let startVal = value;

    const onPointerDown = (e) => {
      if (e.button !== 0 && e.pointerType === "mouse") return;
      dragging = true;
      startY = e.clientY;
      startVal = value;
      root.classList.add("is-dragging");
      root.focus();
      if (typeof root.setPointerCapture === "function") {
        try { root.setPointerCapture(e.pointerId); } catch (err) { logWarn("pointerCapture", err); }
      }
      e.preventDefault();
    };
    const onPointerMove = (e) => {
      if (!dragging) return;
      const dy = startY - e.clientY;
      const scale = e.shiftKey ? 420 : 150;
      setValue(startVal + (dy / scale) * (cfg.max - cfg.min), true);
    };
    const onPointerUp = (e) => {
      if (!dragging) return;
      dragging = false;
      root.classList.remove("is-dragging");
      if (typeof root.releasePointerCapture === "function") {
        try { root.releasePointerCapture(e.pointerId); } catch (err) { logWarn("releaseCapture", err); }
      }
    };
    const onWheel = (e) => {
      e.preventDefault();
      setValue(value + (e.deltaY < 0 ? 1 : -1) * cfg.step * (e.shiftKey ? 1 : 2), true);
    };
    const onKeyDown = (e) => {
      if (e.key === "ArrowUp" || e.key === "ArrowRight") { e.preventDefault(); setValue(value + cfg.step * (e.shiftKey ? 5 : 1), true); }
      else if (e.key === "ArrowDown" || e.key === "ArrowLeft") { e.preventDefault(); setValue(value - cfg.step * (e.shiftKey ? 5 : 1), true); }
      else if (e.key === "PageUp") { e.preventDefault(); setValue(value + (cfg.max - cfg.min) * 0.1, true); }
      else if (e.key === "PageDown") { e.preventDefault(); setValue(value - (cfg.max - cfg.min) * 0.1, true); }
      else if (e.key === "Home") { e.preventDefault(); setValue(cfg.min, true); }
      else if (e.key === "End") { e.preventDefault(); setValue(cfg.max, true); }
    };
    const onDblClick = () => setValue(cfg.defaultValue, true);

    root.addEventListener("pointerdown", onPointerDown);
    root.addEventListener("pointermove", onPointerMove);
    root.addEventListener("pointerup", onPointerUp);
    root.addEventListener("pointercancel", onPointerUp);
    root.addEventListener("wheel", onWheel, { passive: false });
    root.addEventListener("keydown", onKeyDown);
    root.addEventListener("dblclick", onDblClick);

    paint();

    return {
      el: root,
      getValue: () => value,
      setValue: (v, emit = false) => setValue(v, emit),
      destroy: () => {
        root.removeEventListener("pointerdown", onPointerDown);
        root.removeEventListener("pointermove", onPointerMove);
        root.removeEventListener("pointerup", onPointerUp);
        root.removeEventListener("pointercancel", onPointerUp);
        root.removeEventListener("wheel", onWheel);
        root.removeEventListener("keydown", onKeyDown);
        root.removeEventListener("dblclick", onDblClick);
        root.remove();
      }
    };
  }

  function createSpectrumAnalyzer(container, opts) {
    if (!container) return null;
    const cfg = Object.assign({
      bands: 14,
      getAnalyser: null,
      getProfile: null,
      getReflection: null,
      hostEl: null
    }, opts || {});

    const canvas = document.createElement("canvas");
    canvas.className = "st-analyzer-canvas";
    canvas.setAttribute("role", "img");
    canvas.setAttribute("aria-label", "Спектроанализатор аудиосигнала");
    container.appendChild(canvas);

    const ctx = canvas.getContext("2d");
    const smoothed = new Float32Array(cfg.bands);
    const peaks = new Float32Array(cfg.bands);
    for (let i = 0; i < cfg.bands; i += 1) {
      const initV = 0.28 + 0.50 * Math.abs(Math.sin(i * 0.85 + 0.45));
      smoothed[i] = initV;
      peaks[i] = Math.min(0.96, initV + 0.12);
    }

    let width = 320;
    let height = 110;
    let rafId = null;
    let running = false;
    let phase = 0;
    let freqBuf = null;
    const reducedMotion = typeof window !== "undefined" &&
      typeof window.matchMedia === "function" &&
      window.matchMedia("(prefers-reduced-motion: reduce)").matches;

    function resize() {
      const rect = container.getBoundingClientRect();
      const dpr = Math.min(window.devicePixelRatio || 1, 2);
      width = Math.max(120, Math.floor(rect.width - 20));
      height = Math.max(58, Math.floor(rect.height - 16));
      canvas.width = Math.floor(width * dpr);
      canvas.height = Math.floor(height * dpr);
      canvas.style.width = width + "px";
      canvas.style.height = height + "px";
      if (ctx) ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
      drawFrame(0);
    }

    function readAccent() {
      const target = cfg.hostEl || container.closest(".app-win") || document.documentElement;
      const styles = getComputedStyle(target);
      const rgb = (styles.getPropertyValue("--t-accent-rgb") || "37, 99, 235").trim();
      const hex = (styles.getPropertyValue("--t-accent") || "#2563eb").trim();
      const isLight = target.matches && (
        target.matches('[data-theme="t01"]') ||
        target.matches('[data-theme="t04"]') ||
        target.matches('[data-theme="t05"]') ||
        target.matches('[data-theme="t13"]')
      );
      return { rgb, hex, isLight };
    }

    function drawRoundRect(x, y, w, h, r) {
      const rad = Math.min(r, w / 2, h / 2);
      ctx.beginPath();
      ctx.moveTo(x + rad, y);
      ctx.lineTo(x + w - rad, y);
      ctx.quadraticCurveTo(x + w, y, x + w, y + rad);
      ctx.lineTo(x + w, y + h - rad);
      ctx.quadraticCurveTo(x + w, y + h, x + w - rad, y + h);
      ctx.lineTo(x + rad, y + h);
      ctx.quadraticCurveTo(x, y + h, x, y + h - rad);
      ctx.lineTo(x, y + rad);
      ctx.quadraticCurveTo(x, y, x + rad, y);
      ctx.closePath();
    }

    function drawFrame(dt) {
      if (!ctx) return;
      phase += dt * 0.0028;
      ctx.clearRect(0, 0, width, height);

      const accent = readAccent();
      const analyser = typeof cfg.getAnalyser === "function" ? cfg.getAnalyser() : null;
      const profile = typeof cfg.getProfile === "function" ? cfg.getProfile() : { cutoff: 68, decay: 44, drive: 24, playing: false };
      const cutoffNorm = clamp((profile.cutoff || 68) / 100, 0.12, 1);
      const decayNorm = clamp((profile.decay || 44) / 100, 0.12, 1);

      if (analyser && profile.playing) {
        if (!freqBuf || freqBuf.length !== analyser.frequencyBinCount) {
          freqBuf = new Uint8Array(analyser.frequencyBinCount);
        }
        analyser.getByteFrequencyData(freqBuf);
        const binSpan = Math.max(1, Math.floor((freqBuf.length * 0.65) / cfg.bands));
        for (let i = 0; i < cfg.bands; i += 1) {
          let sum = 0;
          const start = i * binSpan;
          for (let j = 0; j < binSpan; j += 1) {
            sum += freqBuf[Math.min(freqBuf.length - 1, start + j)] || 0;
          }
          const raw = clamp(sum / (binSpan * 255), 0.08, 1);
          smoothed[i] += (raw - smoothed[i]) * 0.44;
          peaks[i] = smoothed[i] >= peaks[i] ? smoothed[i] : Math.max(smoothed[i], peaks[i] - dt * 0.00028);
        }
      } else {
        for (let i = 0; i < cfg.bands; i += 1) {
          const xNorm = i / Math.max(1, cfg.bands - 1);
          const filterMask = xNorm <= cutoffNorm + 0.18 ? 1 : Math.max(0.28, 1 - (xNorm - cutoffNorm) * 1.35);
          const baseShape = 0.28 + 0.56 * Math.abs(Math.sin(i * 0.90 + 0.52));
          const motion = reducedMotion ? 1 : (0.76 + 0.24 * Math.sin(phase * (1.2 + (i % 4) * 0.28) + i * 0.85));
          const target = clamp(baseShape * motion * filterMask * (0.74 + decayNorm * 0.34), 0.18, 0.90);
          smoothed[i] += (target - smoothed[i]) * (reducedMotion ? 1 : 0.16);
          if (smoothed[i] >= peaks[i]) peaks[i] = smoothed[i];
          else peaks[i] = Math.max(smoothed[i], peaks[i] - (reducedMotion ? 0 : dt * 0.0002));
        }
      }

      const reflH = 10;
      const plotH = Math.max(36, height - reflH - 2);
      const baseLineY = plotH + 1;

      const availW = Math.max(80, width - 8);
      const slotW = availW / cfg.bands;
      const barW = Math.max(6, Math.min(24, Math.floor(slotW * 0.56)));
      const gap = Math.max(6, Math.floor((availW - barW * cfg.bands) / Math.max(1, cfg.bands - 1)));
      const totalW = barW * cfg.bands + gap * (cfg.bands - 1);
      const offsetX = Math.floor((width - totalW) / 2);

      // Soft ambient horizon glow beneath equalizer bars
      ctx.strokeStyle = `rgba(${accent.rgb}, ${accent.isLight ? 0.25 : 0.34})`;
      ctx.lineWidth = 1;
      ctx.beginPath();
      ctx.moveTo(Math.max(4, offsetX - 6), baseLineY + 0.5);
      ctx.lineTo(Math.min(width - 4, offsetX + totalW + 6), baseLineY + 0.5);
      ctx.stroke();

      for (let i = 0; i < cfg.bands; i += 1) {
        const val = smoothed[i];
        const barH = Math.max(10, Math.round(val * (plotH - 6)));
        const x = offsetX + i * (barW + gap);
        const y = baseLineY - barH;

        const grad = ctx.createLinearGradient(x, y, x, baseLineY);
        if (accent.isLight) {
          grad.addColorStop(0, accent.hex);
          grad.addColorStop(0.28, `rgba(${accent.rgb}, 0.92)`);
          grad.addColorStop(1, `rgba(${accent.rgb}, 0.26)`);
        } else {
          grad.addColorStop(0, "rgba(186, 230, 253, 0.98)");
          grad.addColorStop(0.18, `rgba(${accent.rgb}, 0.98)`);
          grad.addColorStop(0.72, `rgba(${accent.rgb}, 0.68)`);
          grad.addColorStop(1, `rgba(${accent.rgb}, 0.14)`);
        }

        ctx.save();
        ctx.shadowColor = `rgba(${accent.rgb}, ${accent.isLight ? 0.26 : 0.68})`;
        ctx.shadowBlur = accent.isLight ? 6 : 16;
        ctx.fillStyle = grad;
        drawRoundRect(x, y, barW, barH, 3);
        ctx.fill();
        ctx.restore();

        // Delicate glossy floor reflection (live-toggleable)
        const showRefl = typeof cfg.getReflection === 'function' ? Boolean(cfg.getReflection()) : true;
        if (showRefl) {
        const rH = Math.min(reflH, Math.round(barH * 0.20));
        const rGrad = ctx.createLinearGradient(x, baseLineY + 2, x, baseLineY + 2 + rH);
        rGrad.addColorStop(0, `rgba(${accent.rgb}, ${accent.isLight ? 0.16 : 0.26})`);
        rGrad.addColorStop(1, `rgba(${accent.rgb}, 0)`);
        ctx.fillStyle = rGrad;
        ctx.fillRect(x, baseLineY + 2, barW, rH);
        }
      }
    }

    let lastTs = 0;
    function tick(ts) {
      if (!running) return;
      if (document.hidden) {
        lastTs = ts;
        rafId = requestAnimationFrame(tick);
        return;
      }
      const dt = lastTs ? Math.min(48, ts - lastTs) : 16;
      lastTs = ts;
      drawFrame(dt);
      rafId = requestAnimationFrame(tick);
    }

    function start() {
      if (running) return;
      running = true;
      lastTs = 0;
      if (reducedMotion) drawFrame(0);
      else rafId = requestAnimationFrame(tick);
    }

    function stop() {
      running = false;
      if (rafId !== null) {
        cancelAnimationFrame(rafId);
        rafId = null;
      }
    }

    const onVisibility = () => {
      if (!document.hidden && running && !reducedMotion && rafId === null) {
        rafId = requestAnimationFrame(tick);
      }
    };
    document.addEventListener("visibilitychange", onVisibility);

    let ro = null;
    if (typeof ResizeObserver !== "undefined") {
      ro = new ResizeObserver(() => resize());
      ro.observe(container);
    }

    resize();
    start();

    return {
      canvas,
      resize,
      start,
      stop,
      redraw: () => drawFrame(0),
      destroy: () => {
        stop();
        document.removeEventListener("visibilitychange", onVisibility);
        if (ro) ro.disconnect();
        canvas.remove();
      }
    };
  }

  function createStepSequencer(container, opts) {
    if (!container) return null;
    const cfg = Object.assign({
      steps: 16,
      initial: [1, 0, 1, 0, 0, 1, 0, 1, 1, 0, 1, 0, 0, 1, 0, 1],
      notes: ST_PRESETS.pulse08.notes.slice(),
      onChange: null
    }, opts || {});

    let pattern = Array.from({ length: cfg.steps }, (_, i) => (cfg.initial[i] ? 1 : 0));
    let notes = Array.from({ length: cfg.steps }, (_, i) => cfg.notes[i % cfg.notes.length]);
    let playhead = -1;
    let painting = false;
    let paintValue = 1;

    const grid = document.createElement("div");
    grid.className = "st-pad-grid";
    grid.setAttribute("role", "group");
    grid.setAttribute("aria-label", "Пэды степ-секвенсора");

    const buttons = [];
    const noteEls = [];

    function syncButton(i) {
      const btn = buttons[i];
      if (!btn) return;
      const active = Boolean(pattern[i]);
      btn.classList.toggle("is-active", active);
      btn.classList.toggle("is-playhead", i === playhead);
      btn.setAttribute("aria-pressed", active ? "true" : "false");
    }

    function emitChange() {
      if (typeof cfg.onChange === "function") cfg.onChange(pattern.slice());
    }

    for (let i = 0; i < cfg.steps; i += 1) {
      const btn = document.createElement("button");
      btn.type = "button";
      btn.className = "st-pad";
      btn.dataset.step = String(i);
      const labelNum = String(i + 1).padStart(2, "0");
      btn.setAttribute("aria-label", "Шаг " + labelNum + " " + midiToNote(notes[i]));

      const top = document.createElement("span");
      top.className = "st-pad-top";
      const led = document.createElement("span");
      led.className = "st-pad-led";
      led.setAttribute("aria-hidden", "true");
      top.appendChild(led);

      const bot = document.createElement("span");
      bot.className = "st-pad-bot";
      const idx = document.createElement("span");
      idx.className = "st-pad-idx";
      idx.textContent = labelNum;
      const noteEl = document.createElement("span");
      noteEl.className = "st-pad-note";
      noteEl.textContent = midiToNote(notes[i]);
      bot.appendChild(idx);
      bot.appendChild(noteEl);

      btn.appendChild(top);
      btn.appendChild(bot);

      btn.addEventListener("pointerdown", (e) => {
        if (e.button !== 0 && e.pointerType === "mouse") return;
        paintValue = pattern[i] ? 0 : 1;
        painting = e.shiftKey;
        pattern[i] = paintValue;
        syncButton(i);
        emitChange();
      });
      btn.addEventListener("pointerenter", () => {
        if (!painting) return;
        if (pattern[i] !== paintValue) {
          pattern[i] = paintValue;
          syncButton(i);
          emitChange();
        }
      });
      btn.addEventListener("keydown", (e) => {
        if (e.key === "Enter" || e.key === " ") {
          e.preventDefault();
          pattern[i] = pattern[i] ? 0 : 1;
          syncButton(i);
          emitChange();
        }
      });

      buttons.push(btn);
      noteEls.push(noteEl);
      grid.appendChild(btn);
      syncButton(i);
    }

    const stopPaint = () => { painting = false; };
    window.addEventListener("pointerup", stopPaint);
    container.appendChild(grid);

    return {
      el: grid,
      getSteps: () => pattern.slice(),
      setSteps: (arr, emit = false) => {
        pattern = Array.from({ length: cfg.steps }, (_, i) => (arr && arr[i] ? 1 : 0));
        for (let i = 0; i < cfg.steps; i += 1) syncButton(i);
        if (emit) emitChange();
      },
      setNotes: (notesArr) => {
        if (!Array.isArray(notesArr) || notesArr.length === 0) return;
        notes = Array.from({ length: cfg.steps }, (_, i) => notesArr[i % notesArr.length]);
        for (let i = 0; i < cfg.steps; i += 1) {
          const n = midiToNote(notes[i]);
          noteEls[i].textContent = n;
          buttons[i].setAttribute("aria-label", "Шаг " + String(i + 1).padStart(2, "0") + " " + n);
        }
      },
      setPlayhead: (idx) => {
        const prev = playhead;
        playhead = idx;
        if (prev >= 0 && prev < cfg.steps) syncButton(prev);
        if (playhead >= 0 && playhead < cfg.steps) syncButton(playhead);
      },
      setColumns: (mode) => {
        if (mode === "4" || mode === "8") grid.setAttribute("data-cols", mode);
        else grid.removeAttribute("data-cols");
      },
      clear: () => {
        pattern = Array(cfg.steps).fill(0);
        for (let i = 0; i < cfg.steps; i += 1) syncButton(i);
        emitChange();
      },
      randomize: () => {
        pattern = Array.from({ length: cfg.steps }, (_, i) => (i % 4 === 0 ? 1 : (Math.random() > 0.56 ? 1 : 0)));
        for (let i = 0; i < cfg.steps; i += 1) syncButton(i);
        emitChange();
      },
      destroy: () => {
        window.removeEventListener("pointerup", stopPaint);
        grid.remove();
      }
    };
  }

  function makeDriveCurve(amount) {
    const k = clamp(amount, 0, 100) * 1.4;
    const samples = 256;
    const curve = new Float32Array(samples);
    const deg = Math.PI / 180;
    for (let i = 0; i < samples; i += 1) {
      const x = (i * 2) / samples - 1;
      curve[i] = k < 1 ? x : ((3 + k) * x * 20 * deg) / (Math.PI + k * Math.abs(x));
    }
    return curve;
  }

  function createPulseSynthEngine(opts) {
    const cfg = opts || {};
    const synthState = {
      bpm: 124,
      waveform: "sawtooth",
      cutoff: 68,
      decay: 44,
      resonance: 32,
      drive: 24,
      steps: ST_PRESETS.pulse08.steps.slice(),
      notes: ST_PRESETS.pulse08.notes.slice(),
      playing: false
    };

    let audioCtx = null;
    let masterGain = null;
    let shaper = null;
    let compressor = null;
    let analyser = null;
    let timerId = null;
    let currentStep = 0;
    let nextNoteTime = 0;

    function ensureContext() {
      if (audioCtx) {
        if (audioCtx.state === "suspended" && typeof audioCtx.resume === "function") {
          audioCtx.resume().catch((err) => logWarn("resume", err));
        }
        return true;
      }
      const AC = typeof window !== "undefined" && (window.AudioContext || window.webkitAudioContext);
      if (!AC) return false;
      try {
        audioCtx = new AC();
        shaper = audioCtx.createWaveShaper();
        shaper.curve = makeDriveCurve(synthState.drive);
        shaper.oversample = "2x";

        compressor = audioCtx.createDynamicsCompressor();
        compressor.threshold.value = -16;
        compressor.knee.value = 18;
        compressor.ratio.value = 6;

        masterGain = audioCtx.createGain();
        masterGain.gain.value = 0.28;

        analyser = audioCtx.createAnalyser();
        analyser.fftSize = 256;
        analyser.smoothingTimeConstant = 0.72;

        shaper.connect(compressor);
        compressor.connect(masterGain);
        masterGain.connect(analyser);
        analyser.connect(audioCtx.destination);
        return true;
      } catch (err) {
        logWarn("AudioContext", err);
        audioCtx = null;
        return false;
      }
    }

    function scheduleVoice(midi, when) {
      if (!audioCtx || !shaper) return;
      const osc = audioCtx.createOscillator();
      const sub = audioCtx.createOscillator();
      const filter = audioCtx.createBiquadFilter();
      const env = audioCtx.createGain();

      const freq = midiToHz(midi);
      osc.type = synthState.waveform;
      osc.frequency.setValueAtTime(freq, when);

      sub.type = "triangle";
      sub.frequency.setValueAtTime(freq * 0.5, when);

      const cutoffHz = 120 + Math.pow(clamp(synthState.cutoff, 0, 100) / 100, 1.9) * 9200;
      const qVal = 0.6 + (clamp(synthState.resonance, 0, 100) / 100) * 13.4;
      const decaySec = 0.06 + (clamp(synthState.decay, 0, 100) / 100) * 0.69;

      filter.type = "lowpass";
      filter.Q.setValueAtTime(qVal, when);
      filter.frequency.setValueAtTime(Math.min(16000, cutoffHz * 1.45), when);
      filter.frequency.exponentialRampToValueAtTime(Math.max(85, cutoffHz * 0.35), when + decaySec);

      env.gain.setValueAtTime(0.0001, when);
      env.gain.linearRampToValueAtTime(0.56, when + 0.008);
      env.gain.exponentialRampToValueAtTime(0.0001, when + decaySec);

      osc.connect(filter);
      sub.connect(filter);
      filter.connect(env);
      env.connect(shaper);

      osc.start(when);
      sub.start(when);
      const stopAt = when + decaySec + 0.04;
      osc.stop(stopAt);
      sub.stop(stopAt);
    }

    function schedulerTick() {
      if (!synthState.playing || !audioCtx) return;
      const lookahead = 0.1;
      const secondsPerStep = 60.0 / clamp(synthState.bpm, 60, 200) / 4;
      while (nextNoteTime < audioCtx.currentTime + lookahead) {
        const stepIdx = currentStep % synthState.steps.length;
        if (synthState.steps[stepIdx]) {
          scheduleVoice(synthState.notes[stepIdx % synthState.notes.length], nextNoteTime);
        }
        const delayMs = Math.max(0, (nextNoteTime - audioCtx.currentTime) * 1000);
        if (typeof cfg.onStep === "function") {
          setTimeout(() => {
            if (synthState.playing) cfg.onStep(stepIdx);
          }, delayMs);
        }
        nextNoteTime += secondsPerStep;
        currentStep = (stepIdx + 1) % synthState.steps.length;
      }
    }

    function start() {
      if (synthState.playing) return true;
      if (!ensureContext()) return false;
      synthState.playing = true;
      currentStep = 0;
      nextNoteTime = audioCtx.currentTime + 0.04;
      timerId = setInterval(schedulerTick, 25);
      schedulerTick();
      return true;
    }

    function stop() {
      synthState.playing = false;
      if (timerId !== null) {
        clearInterval(timerId);
        timerId = null;
      }
      if (typeof cfg.onStep === "function") cfg.onStep(-1);
    }

    function setParam(key, val) {
      if (key in synthState) {
        synthState[key] = val;
        if (key === "drive" && shaper) shaper.curve = makeDriveCurve(val);
      }
    }

    return {
      start,
      stop,
      isPlaying: () => synthState.playing,
      setParam,
      setParams: (obj) => { Object.keys(obj || {}).forEach((k) => setParam(k, obj[k])); },
      setSteps: (arr) => { synthState.steps = Array.isArray(arr) ? arr.slice() : synthState.steps; },
      setPreset: (presetId) => {
        const p = ST_PRESETS[presetId];
        if (!p) return null;
        synthState.bpm = p.bpm;
        synthState.waveform = p.waveform;
        synthState.cutoff = p.cutoff;
        synthState.decay = p.decay;
        synthState.resonance = p.resonance;
        synthState.drive = p.drive;
        synthState.steps = p.steps.slice();
        synthState.notes = p.notes.slice();
        if (shaper) shaper.curve = makeDriveCurve(p.drive);
        return p;
      },
      getAnalyser: () => analyser,
      triggerPreviewNote: (midi = 55) => {
        if (!ensureContext()) return;
        scheduleVoice(midi, audioCtx.currentTime + 0.01);
      },
      destroy: () => {
        stop();
        if (audioCtx && typeof audioCtx.close === "function") {
          audioCtx.close().catch((err) => logWarn("close", err));
        }
        audioCtx = null;
      }
    };
  }

  function initBlockResizer(handleEl, opts) {
    if (!handleEl) return () => {};
    const cfg = Object.assign({
      axis: "y",
      hostEl: document.documentElement,
      cssVar: "--st-analyzer-h",
      min: 80,
      max: 240,
      defaultValue: 132,
      invert: false,
      step: 8,
      unit: "px",
      onResize: null
    }, opts || {});

    let dragging = false;
    let startPos = 0;
    let startVal = cfg.defaultValue;

    function readCurrent() {
      const raw = getComputedStyle(cfg.hostEl).getPropertyValue(cfg.cssVar);
      const parsed = parseFloat(raw);
      return Number.isFinite(parsed) ? parsed : cfg.defaultValue;
    }

    function apply(val) {
      const next = Math.round(clamp(val, cfg.min, cfg.max));
      cfg.hostEl.style.setProperty(cfg.cssVar, next + cfg.unit);
      handleEl.setAttribute("data-dim", next + " " + cfg.unit);
      handleEl.setAttribute("aria-valuenow", String(next));
      if (typeof cfg.onResize === "function") cfg.onResize(next);
      return next;
    }

    handleEl.setAttribute("aria-valuemin", String(cfg.min));
    handleEl.setAttribute("aria-valuemax", String(cfg.max));
    handleEl.setAttribute("aria-valuenow", String(Math.round(readCurrent())));
    handleEl.setAttribute("data-dim", Math.round(readCurrent()) + " " + cfg.unit);

    const onDown = (e) => {
      dragging = true;
      startPos = cfg.axis === "x" ? e.clientX : e.clientY;
      startVal = readCurrent();
      handleEl.classList.add("is-dragging");
      if (typeof handleEl.setPointerCapture === "function") {
        try { handleEl.setPointerCapture(e.pointerId); } catch (err) { logWarn("resizeCapture", err); }
      }
      e.preventDefault();
    };
    const onMove = (e) => {
      if (!dragging) return;
      const curPos = cfg.axis === "x" ? e.clientX : e.clientY;
      const delta = (curPos - startPos) * (cfg.invert ? -1 : 1);
      apply(startVal + delta);
    };
    const onUp = (e) => {
      if (!dragging) return;
      dragging = false;
      handleEl.classList.remove("is-dragging");
      if (typeof handleEl.releasePointerCapture === "function") {
        try { handleEl.releasePointerCapture(e.pointerId); } catch (err) { logWarn("resizeRelease", err); }
      }
    };
    const onKey = (e) => {
      const dec = cfg.axis === "x" ? "ArrowLeft" : "ArrowUp";
      const inc = cfg.axis === "x" ? "ArrowRight" : "ArrowDown";
      const dir = cfg.invert ? -1 : 1;
      if (e.key === inc) { e.preventDefault(); apply(readCurrent() + cfg.step * dir); }
      else if (e.key === dec) { e.preventDefault(); apply(readCurrent() - cfg.step * dir); }
    };
    const onDblClick = () => apply(cfg.defaultValue);

    handleEl.addEventListener("pointerdown", onDown);
    handleEl.addEventListener("pointermove", onMove);
    handleEl.addEventListener("pointerup", onUp);
    handleEl.addEventListener("pointercancel", onUp);
    handleEl.addEventListener("keydown", onKey);
    handleEl.addEventListener("dblclick", onDblClick);

    return () => {
      handleEl.removeEventListener("pointerdown", onDown);
      handleEl.removeEventListener("pointermove", onMove);
      handleEl.removeEventListener("pointerup", onUp);
      handleEl.removeEventListener("pointercancel", onUp);
      handleEl.removeEventListener("keydown", onKey);
      handleEl.removeEventListener("dblclick", onDblClick);
    };
  }

  function initSplitResizer(splitterEl, leftEl, containerEl, opts) {
    if (!splitterEl || !leftEl || !containerEl) return () => {};
    const cfg = Object.assign({ minPx: 280, maxRatio: 0.62, hostEl: containerEl.closest(".app-win") || leftEl, cssVar: "--st-left-w" }, opts || {});
    const total = containerEl.getBoundingClientRect().width || 1200;
    return initBlockResizer(splitterEl, {
      axis: "x",
      hostEl: cfg.hostEl,
      cssVar: cfg.cssVar,
      min: cfg.minPx,
      max: Math.max(cfg.minPx, Math.floor(total * cfg.maxRatio)),
      defaultValue: 410,
      step: 16,
      onResize: cfg.onResize
    });
  }


  function bindStylizedRange(inputEl) {
    if (!inputEl) return () => {};
    const sync = () => {
      const min = Number(inputEl.min || 0);
      const max = Number(inputEl.max || 100);
      const val = Number(inputEl.value || min);
      const pct = clamp(((val - min) / (max - min || 1)) * 100, 0, 100);
      inputEl.style.setProperty("--st-pct", pct.toFixed(1) + "%");
    };
    inputEl.addEventListener("input", sync);
    inputEl.addEventListener("change", sync);
    sync();
    return sync;
  }

  function createLevelMeter(container, opts) {
    if (!container) return null;
    const cfg = Object.assign({ segments: 12 }, opts || {});
    const wrap = document.createElement("div");
    wrap.className = "st-meter";
    wrap.setAttribute("role", "meter");
    wrap.setAttribute("aria-label", "Индикатор уровня сигнала");
    wrap.setAttribute("aria-valuemin", "0");
    wrap.setAttribute("aria-valuemax", "100");
    const segs = [];
    for (let i = 0; i < cfg.segments; i += 1) {
      const s = document.createElement("span");
      s.className = "st-meter-seg";
      if (i >= cfg.segments - 2) s.classList.add("is-peak");
      else if (i >= cfg.segments - 5) s.classList.add("is-mid");
      wrap.appendChild(s);
      segs.push(s);
    }
    container.appendChild(wrap);
    function setLevel(norm) {
      const v = clamp(Number(norm) || 0, 0, 1);
      const lit = Math.round(v * cfg.segments);
      for (let i = 0; i < segs.length; i += 1) {
        segs[i].classList.toggle("is-on", i < lit);
      }
      wrap.setAttribute("aria-valuenow", String(Math.round(v * 100)));
    }
    setLevel(0.68);
    return { el: wrap, setLevel, destroy: () => wrap.remove() };
  }

  return {
    PRESETS: ST_PRESETS,
    midiToNote,
    createRotaryKnob,
    createSpectrumAnalyzer,
    createStepSequencer,
    createPulseSynthEngine,
    initBlockResizer,
    initSplitResizer,
    bindStylizedRange,
    createLevelMeter
  };
})();

  if (StudioTactile && StudioTactile.PRESETS && !Object.getOwnPropertyDescriptor(StudioTactile.PRESETS, 'monolith')) {
    Object.defineProperty(StudioTactile.PRESETS, 'monolith', { value: StudioTactile.PRESETS.pulse08, enumerable: false, configurable: true });
  }
/* =========================================================================
   STORM MONOLITH (4.0.0, Law 82 / G-UNIVERSAL-THEMED-CONTEXT-MENUS / DEF-034)
   Universal 13-theme right-click context menu engine: flat multicolor SVGs,
   zero OS emojis (DEF-025), viewport clamping, Arrow/Home/End/Enter/Esc nav.
   ========================================================================= */
const StormContextMenu = (function () {
  const ICONS = {
    copy: '<svg viewBox="0 0 24 24" fill="none" stroke="#38bdf8" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><rect x="9" y="9" width="13" height="13" rx="2"/><path d="M5 15H4a2 2 0 0 1-2-2V4a2 2 0 0 1 2-2h9a2 2 0 0 1 2 2v1"/></svg>',
    paste: '<svg viewBox="0 0 24 24" fill="none" stroke="#34d399" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M16 4h2a2 2 0 0 1 2 2v14a2 2 0 0 1-2 2H6a2 2 0 0 1-2-2V6a2 2 0 0 1 2-2h2"/><rect x="8" y="2" width="8" height="4" rx="1"/></svg>',
    cut: '<svg viewBox="0 0 24 24" fill="none" stroke="#f59e0b" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><circle cx="6" cy="6" r="3"/><circle cx="6" cy="18" r="3"/><line x1="20" y1="4" x2="8.12" y2="15.88"/><line x1="14.47" y1="14.48" x2="20" y2="20"/><line x1="8.12" y1="8.12" x2="12" y2="12"/></svg>',
    selectAll: '<svg viewBox="0 0 24 24" fill="none" stroke="#a78bfa" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><rect x="3" y="3" width="18" height="18" rx="2"/><path d="M8 12h8M12 8v8"/></svg>',
    refresh: '<svg viewBox="0 0 24 24" fill="none" stroke="#38bdf8" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M21 12a9 9 0 1 1-2.64-6.36L21 8"/><path d="M21 3v5h-5"/></svg>',
    reset: '<svg viewBox="0 0 24 24" fill="none" stroke="#fb923c" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M3 12a9 9 0 1 0 3-6.7L3 8"/><path d="M3 3v5h5"/></svg>',
    theme: '<svg viewBox="0 0 24 24" fill="none" stroke="#c084fc" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><circle cx="13.5" cy="6.5" r=".8" fill="#c084fc"/><circle cx="17.5" cy="10.5" r=".8" fill="#38bdf8"/><circle cx="8.5" cy="7.5" r=".8" fill="#f59e0b"/><circle cx="6.5" cy="12.5" r=".8" fill="#34d399"/><path d="M12 2a10 10 0 0 0 0 20c1.1 0 2-.9 2-2v-.5c0-.6.4-1 1-1h2a5 5 0 0 0 0-10H12"/></svg>',
    settings: '<svg viewBox="0 0 24 24" fill="none" stroke="#60a5fa" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><circle cx="12" cy="12" r="3"/><path d="M19.4 15a1.65 1.65 0 0 0 .33 1.82l.06.06a2 2 0 1 1-2.83 2.83l-.06-.06a1.65 1.65 0 0 0-1.82-.33 1.65 1.65 0 0 0-1 1.51V21a2 2 0 1 1-4 0v-.09a1.65 1.65 0 0 0-1-1.51 1.65 1.65 0 0 0-1.82.33l-.06.06a2 2 0 1 1-2.83-2.83l.06-.06a1.65 1.65 0 0 0 .33-1.82 1.65 1.65 0 0 0-1.51-1H3a2 2 0 1 1 0-4h.09a1.65 1.65 0 0 0 1.51-1 1.65 1.65 0 0 0-.33-1.82l-.06-.06a2 2 0 1 1 2.83-2.83l.06.06a1.65 1.65 0 0 0 1.82.33H9a1.65 1.65 0 0 0 1-1.51V3a2 2 0 1 1 4 0v.09a1.65 1.65 0 0 0 1 1.51 1.65 1.65 0 0 0 1.82-.33l.06-.06a2 2 0 1 1 2.83 2.83l-.06.06a1.65 1.65 0 0 0-.33 1.82V9c.26.6.77 1 1.51 1H21a2 2 0 1 1 0 4h-.09c-.74 0-1.25.4-1.51 1z"/></svg>',
    hotkeys: '<svg viewBox="0 0 24 24" fill="none" stroke="#818cf8" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><rect x="2" y="4" width="20" height="16" rx="2"/><path d="M6 8h.01M10 8h.01M14 8h.01M18 8h.01M8 12h.01M12 12h.01M16 12h.01M7 16h10"/></svg>',
    fullscreen: '<svg viewBox="0 0 24 24" fill="none" stroke="#22d3ee" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M8 3H5a2 2 0 0 0-2 2v3M21 8V5a2 2 0 0 0-2-2h-3M3 16v3a2 2 0 0 0 2 2h3M16 21h3a2 2 0 0 0 2-2v-3"/></svg>',
    layout: '<svg viewBox="0 0 24 24" fill="none" stroke="#34d399" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><rect x="3" y="3" width="18" height="18" rx="2"/><line x1="9" y1="3" x2="9" y2="21"/><line x1="9" y1="12" x2="21" y2="12"/></svg>',
    play: '<svg viewBox="0 0 24 24" fill="none" stroke="#4ade80" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><polygon points="6 4 20 12 6 20 6 4"/></svg>',
    table: '<svg viewBox="0 0 24 24" fill="none" stroke="#60a5fa" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><rect x="3" y="3" width="18" height="18" rx="2"/><line x1="3" y1="9" x2="21" y2="9"/><line x1="3" y1="15" x2="21" y2="15"/><line x1="9" y1="9" x2="9" y2="21"/></svg>',
    info: '<svg viewBox="0 0 24 24" fill="none" stroke="#93c5fd" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><circle cx="12" cy="12" r="10"/><line x1="12" y1="16" x2="12" y2="12"/><line x1="12" y1="8" x2="12.01" y2="8"/></svg>',
    close: '<svg viewBox="0 0 24 24" fill="none" stroke="#f87171" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><line x1="18" y1="6" x2="6" y2="18"/><line x1="6" y1="6" x2="18" y2="18"/></svg>',
    trash: '<svg viewBox="0 0 24 24" fill="none" stroke="#ef4444" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><polyline points="3 6 5 6 21 6"/><path d="M19 6l-1 14a2 2 0 0 1-2 2H8a2 2 0 0 1-2-2L5 6"/><path d="M10 11v6M14 11v6"/></svg>'
  };

  function safeCopy(text) {
    try {
      if (navigator.clipboard && navigator.clipboard.writeText) {
        navigator.clipboard.writeText(String(text || "")).catch((err) => {
          console.warn("[StormContextMenu:copy]", err);
        });
      }
    } catch (err) {
      console.warn("[StormContextMenu:copy]", err);
    }
  }

  function defaultItemsForTarget(target) {
    const el = target && target.nodeType === 1 ? target : null;
    if (el && el.closest("input, textarea, [contenteditable='true']")) {
      const inp = el.closest("input, textarea, [contenteditable='true']");
      return {
        header: "Поле ввода",
        items: [
          { label: "Копировать текст", icon: "copy", kbd: "Ctrl+C", action: () => safeCopy(inp.value || inp.textContent || "") },
          { label: "Выделить все", icon: "selectAll", kbd: "Ctrl+A", action: () => { if (typeof inp.select === "function") inp.select(); } },
          { sep: true },
          { label: "Очистить поле", icon: "trash", danger: true, disabled: Boolean(inp.readOnly || inp.disabled), action: () => { if ("value" in inp) { inp.value = ""; inp.dispatchEvent(new Event("input", { bubbles: true })); } } }
        ]
      };
    }
    if (el && el.closest("table, thead, tbody, tr, td, th")) {
      const row = el.closest("tr");
      const cell = el.closest("td, th");
      return {
        header: "Таблица",
        items: [
          { label: "Копировать ячейку", icon: "copy", action: () => safeCopy(cell ? cell.innerText.trim() : "") },
          { label: "Копировать строку", icon: "table", action: () => safeCopy(row ? row.innerText.replace(/\s+/g, " ").trim() : "") },
          { sep: true },
          { label: "Обновить вид", icon: "refresh", kbd: "F5", action: () => window.location.reload() }
        ]
      };
    }
    if (el && el.closest(".st-toggle-card, .hv-switch-card, .hyp-switch-card, .settings-panel, .st-drawer")) {
      const txt = (el.closest(".st-toggle-card, .hv-switch-card, .hyp-switch-card") || el).textContent || "";
      return {
        header: "Настройки",
        items: [
          { label: "Копировать название", icon: "copy", action: () => safeCopy(txt.trim()) },
          { label: "Сбросить фокус", icon: "close", kbd: "Esc", action: () => { if (document.activeElement && document.activeElement.blur) document.activeElement.blur(); } }
        ]
      };
    }
    const sel = String(window.getSelection ? window.getSelection() : "").trim();
    return {
      header: "STORM PRISM",
      items: [
        { label: "Копировать выделение", icon: "copy", kbd: "Ctrl+C", disabled: !sel, action: () => safeCopy(sel) },
        { label: "Полный экран", icon: "fullscreen", kbd: "F11", action: () => { if (typeof toggleFullscreen === "function") toggleFullscreen(); } },
        { sep: true },
        { label: "Обновить интерфейс", icon: "refresh", kbd: "F5", action: () => window.location.reload() }
      ]
    };
  }

  function createContextMenu(opts) {
    const cfg = opts || {};
    const hostEl = cfg.hostEl || document.querySelector(".app-win") || document.body;
    let menuEl = hostEl.querySelector(":scope > .storm-ctx-menu");
    if (!menuEl) {
      menuEl = document.createElement("div");
      menuEl.className = "storm-ctx-menu";
      menuEl.setAttribute("role", "menu");
      menuEl.setAttribute("aria-label", "Контекстное меню");
      menuEl.hidden = true;
      hostEl.appendChild(menuEl);
    }
    let lastTriggerEl = null;

    function isOpen() {
      return !menuEl.hidden;
    }

    function getButtons() {
      return Array.from(menuEl.querySelectorAll("button.storm-ctx-item:not(:disabled)"));
    }

    function close() {
      if (menuEl.hidden) return;
      menuEl.hidden = true;
      StormSafeHtml.setSafeHtml(menuEl, "");
      if (typeof cfg.onClose === "function") cfg.onClose();
      if (lastTriggerEl && typeof lastTriggerEl.focus === "function" && lastTriggerEl.isConnected) {
        try {
          lastTriggerEl.focus({ preventScroll: true });
        } catch (err) {
          console.warn("[StormContextMenu:focus]", err);
        }
      }
      lastTriggerEl = null;
    }

    function openAt(x, y, spec) {
      const payload = spec && Array.isArray(spec.items) ? spec : defaultItemsForTarget(null);
      StormSafeHtml.setSafeHtml(menuEl, "");
      if (payload.header) {
        const hd = document.createElement("div");
        hd.className = "storm-ctx-header";
        hd.textContent = String(payload.header);
        menuEl.appendChild(hd);
      }
      for (const it of payload.items) {
        if (!it) continue;
        if (it.sep) {
          const sp = document.createElement("div");
          sp.className = "storm-ctx-sep";
          sp.setAttribute("role", "separator");
          menuEl.appendChild(sp);
          continue;
        }
        const btn = document.createElement("button");
        btn.type = "button";
        btn.className = "storm-ctx-item" + (it.danger ? " is-danger" : "");
        btn.setAttribute("role", "menuitem");
        if (it.disabled) btn.disabled = true;
        const ico = document.createElement("span");
        ico.className = "storm-ctx-ico";
        StormSafeHtml.setSafeHtml(ico, ICONS[it.icon] || ICONS.info);
        const lbl = document.createElement("span");
        lbl.className = "storm-ctx-lbl";
        lbl.textContent = String(it.label || "");
        btn.appendChild(ico);
        btn.appendChild(lbl);
        if (it.kbd) {
          const kbd = document.createElement("span");
          kbd.className = "storm-ctx-kbd";
          kbd.textContent = String(it.kbd);
          btn.appendChild(kbd);
        }
        btn.addEventListener("click", (ev) => {
          ev.stopPropagation();
          close();
          if (typeof it.action === "function") {
            try {
              it.action();
            } catch (err) {
              console.warn("[StormContextMenu:action]", err);
            }
          }
        });
        menuEl.appendChild(btn);
      }
      menuEl.hidden = false;
      menuEl.style.left = "0px";
      menuEl.style.top = "0px";
      const r = menuEl.getBoundingClientRect();
      const vw = window.innerWidth;
      const vh = window.innerHeight;
      const clampedX = Math.max(8, Math.min(Math.round(x), Math.max(8, Math.round(vw - r.width - 8))));
      const clampedY = Math.max(8, Math.min(Math.round(y), Math.max(8, Math.round(vh - r.height - 8))));
      menuEl.style.left = clampedX + "px";
      menuEl.style.top = clampedY + "px";
      if (typeof cfg.onOpen === "function") cfg.onOpen(payload);
    }

    function handleContextMenu(e) {
      lastTriggerEl = document.activeElement;
      const resolved = typeof cfg.resolve === "function" ? cfg.resolve(e.target, e) : null;
      const spec = resolved && Array.isArray(resolved.items) && resolved.items.length ? resolved : defaultItemsForTarget(e.target);
      e.preventDefault();
      e.stopPropagation();
      const ptX = (e.clientX || e.clientY) ? e.clientX : Math.round(window.innerWidth * 0.25);
      const ptY = (e.clientX || e.clientY) ? e.clientY : Math.round(window.innerHeight * 0.25);
      openAt(ptX, ptY, spec);
    }

    function handleKeyDown(e) {
      if (menuEl.hidden) return;
      if (e.key === "Escape") {
        e.preventDefault();
        e.stopPropagation();
        close();
        return;
      }
      const btns = getButtons();
      if (!btns.length) return;
      const idx = btns.indexOf(document.activeElement);
      if (e.key === "ArrowDown") {
        e.preventDefault();
        btns[(idx + 1 + btns.length) % btns.length].focus();
      } else if (e.key === "ArrowUp") {
        e.preventDefault();
        btns[(idx - 1 + btns.length) % btns.length].focus();
      } else if (e.key === "Home") {
        e.preventDefault();
        btns[0].focus();
      } else if (e.key === "End") {
        e.preventDefault();
        btns[btns.length - 1].focus();
      } else if (e.key === "Enter" || e.key === " ") {
        if (idx >= 0) {
          e.preventDefault();
          btns[idx].click();
        }
      }
    }

    function handleOutsidePointer(e) {
      if (!menuEl.hidden && !menuEl.contains(e.target)) close();
    }

    const listenTarget = cfg.listenTarget || hostEl;
    listenTarget.addEventListener("contextmenu", handleContextMenu);
    document.addEventListener("mousedown", handleOutsidePointer, true);
    document.addEventListener("keydown", handleKeyDown, true);
    window.addEventListener("resize", close);
    window.addEventListener("blur", close);
    window.addEventListener("scroll", close, true);

    return {
      element: menuEl,
      isOpen,
      openAt,
      close,
      destroy: () => {
        listenTarget.removeEventListener("contextmenu", handleContextMenu);
        document.removeEventListener("mousedown", handleOutsidePointer, true);
        document.removeEventListener("keydown", handleKeyDown, true);
        window.removeEventListener("resize", close);
        window.removeEventListener("blur", close);
        window.removeEventListener("scroll", close, true);
      }
    };
  }

  return {
    ICONS,
    defaultItemsForTarget,
    createContextMenu,
    bindUniversalContextMenus: createContextMenu
  };
})();

/* =========================================================================
   Law 83 (G-PLATFORM-ICONS-LANGUAGE-FLAGS-AND-MONOLITH-BADGE / DEF-035)
   SSOT offline vector registries:
   - StormPlatformIcons: >= 28 authentic hardware/platform SVGs (0 placeholders)
   - StormLanguageFlags: real inline SVG flags for all 16 STORM languages + auto
   Zero <linearGradient>, zero external URLs, zero OS flag emojis.
   ========================================================================= */
const StormPlatformIcons = (function () {
  const ICONS = {
    switch: `<rect x="2" y="5.5" width="5.2" height="13" rx="2.6" fill="#0ea5e9"/><rect x="16.8" y="5.5" width="5.2" height="13" rx="2.6" fill="#ef4444"/><rect x="6.9" y="5.5" width="10.2" height="13" rx="1" fill="#0f172a" stroke="#334155" stroke-width="0.9"/><rect x="8.3" y="7" width="7.4" height="10" rx="0.6" fill="#1e293b"/><rect x="9.3" y="8" width="5.4" height="3.2" rx="0.4" fill="#38bdf8" fill-opacity="0.42"/><circle cx="4.6" cy="9.4" r="1.25" fill="#0f172a"/><circle cx="4.6" cy="14" r="0.65" fill="#e0f2fe"/><circle cx="19.4" cy="13.8" r="1.25" fill="#0f172a"/><circle cx="19.4" cy="9.2" r="0.65" fill="#fee2e2"/><circle cx="18.3" cy="10.4" r="0.55" fill="#fee2e2"/><circle cx="20.5" cy="10.4" r="0.55" fill="#fee2e2"/>`,
    switch2: `<rect x="1.2" y="4.8" width="4.8" height="14.4" rx="2.3" fill="#1e293b" stroke="#06b6d4" stroke-width="1.15"/><rect x="18" y="4.8" width="4.8" height="14.4" rx="2.3" fill="#1e293b" stroke="#f97316" stroke-width="1.15"/><rect x="5.9" y="4.8" width="12.2" height="14.4" rx="1.2" fill="#090d16" stroke="#475569" stroke-width="0.9"/><rect x="7.2" y="6.1" width="9.6" height="11.8" rx="0.7" fill="#111827"/><circle cx="3.6" cy="9.2" r="1.15" fill="#06b6d4"/><rect x="2.9" y="13" width="1.4" height="1.4" rx="0.3" fill="#67e8f9"/><circle cx="20.4" cy="14.2" r="1.15" fill="#f97316"/><circle cx="20.4" cy="8.8" r="0.65" fill="#fdba74"/><path d="M10.1 9.6c0-1.1.9-1.8 2-1.8 1.2 0 2 .7 2 1.7 0 .8-.5 1.4-1.4 2.1l-1.4 1.1h2.9v1.3H9.7v-1.1l2.1-1.8c.5-.4.8-.8.8-1.3 0-.4-.3-.7-.7-.7-.4 0-.7.3-.7.8h-1.1Z" fill="#f8fafc"/>`,
    "3ds": `<rect x="4" y="2.2" width="16" height="9.4" rx="1.8" fill="#1d4ed8" stroke="#1e3a8a" stroke-width="0.8"/><rect x="6" y="3.8" width="12" height="6.2" rx="0.7" fill="#0f172a"/><rect x="6.7" y="4.4" width="10.6" height="2.4" rx="0.4" fill="#38bdf8" fill-opacity="0.48"/><rect x="3.5" y="11.2" width="17" height="1.6" rx="0.7" fill="#1e3a8a"/><rect x="4.6" y="12.6" width="14.8" height="9.2" rx="1.8" fill="#2563eb" stroke="#1e3a8a" stroke-width="0.8"/><rect x="8.3" y="14" width="7.4" height="6.2" rx="0.6" fill="#0f172a"/><circle cx="6.4" cy="15.4" r="1.15" fill="#cbd5e1"/><path d="M6.4 17.7v2.4M5.2 18.9h2.4" stroke="#e2e8f0" stroke-width="1" stroke-linecap="round"/><circle cx="17.6" cy="14.8" r="0.6" fill="#f8fafc"/><circle cx="17.6" cy="17.2" r="0.6" fill="#f8fafc"/><circle cx="16.4" cy="16" r="0.6" fill="#f8fafc"/><circle cx="18.8" cy="16" r="0.6" fill="#f8fafc"/>`,
    ds: `<rect x="5" y="2.4" width="14" height="8.8" rx="1.4" fill="#64748b" stroke="#334155" stroke-width="0.8"/><rect x="7.4" y="3.9" width="9.2" height="5.8" rx="0.5" fill="#0f172a"/><rect x="4.2" y="11" width="15.6" height="1.6" rx="0.6" fill="#475569"/><rect x="5" y="12.4" width="14" height="9.2" rx="1.4" fill="#94a3b8" stroke="#475569" stroke-width="0.8"/><rect x="7.4" y="14.1" width="9.2" height="5.8" rx="0.5" fill="#0f172a"/><path d="M6.1 15.8v2.2M5 16.9h2.2" stroke="#1e293b" stroke-width="1"/><circle cx="17.8" cy="15.8" r="0.55" fill="#1e293b"/><circle cx="17.8" cy="18" r="0.55" fill="#1e293b"/>`,
    wiiu: `<rect x="1.8" y="6" width="20.4" height="12" rx="3.4" fill="#f8fafc" stroke="#334155" stroke-width="0.9"/><rect x="6.6" y="7.8" width="10.8" height="8.4" rx="0.8" fill="#0f172a"/><rect x="7.6" y="8.8" width="8.8" height="3.2" rx="0.4" fill="#0284c7" fill-opacity="0.55"/><circle cx="4.2" cy="9.6" r="1.15" fill="#1e293b"/><path d="M4.2 12.2v2.4M3 13.4h2.4" stroke="#334155" stroke-width="1.1"/><circle cx="19.8" cy="9.6" r="1.15" fill="#1e293b"/><circle cx="19.8" cy="12.8" r="0.55" fill="#334155"/><circle cx="19.8" cy="15.2" r="0.55" fill="#334155"/><circle cx="18.6" cy="14" r="0.55" fill="#334155"/><circle cx="21" cy="14" r="0.55" fill="#334155"/>`,
    wii: `<path d="M8.5 2.5h7.8L18 21.5H7L8.5 2.5Z" fill="#f8fafc" stroke="#475569" stroke-width="1"/><rect x="13.8" y="4.5" width="1.1" height="11.5" rx="0.55" fill="#38bdf8"/><circle cx="10.4" cy="5.5" r="0.8" fill="#22c55e"/><circle cx="10.4" cy="8" r="0.7" fill="#64748b"/><rect x="5.5" y="19.8" width="13.5" height="2" rx="0.7" fill="#94a3b8"/>`,
    gc: `<polygon points="12,3 20.5,7.8 20.5,16.5 12,21.2 3.5,16.5 3.5,7.8" fill="#4f46e5" stroke="#312e81" stroke-width="0.9"/><polygon points="12,3 20.5,7.8 12,12.5 3.5,7.8" fill="#818cf8"/><polygon points="12,12.5 20.5,7.8 20.5,16.5 12,21.2" fill="#3730a3"/><polygon points="12,6.2 16.5,8.7 12,11.2 7.5,8.7" fill="#1e1b4b"/><rect x="10.7" y="13.8" width="2.6" height="4.8" rx="0.5" fill="#c7d2fe"/>`,
    n64: `<path d="M3.5 9.2c0-2.5 2.2-4.2 5-4.2h7c2.8 0 5 1.7 5 4.2l1.2 7.5c.2 1.7-1.1 3.1-2.6 2.8l-2.4-2.2-1.8 1.5c-1.3 1.1-4.5 1.1-5.8 0l-1.8-1.5-2.4 2.2c-1.5.3-2.8-1.1-2.6-2.8l1.2-7.5Z" fill="#64748b" stroke="#1e293b" stroke-width="0.9"/><circle cx="12" cy="12" r="2.2" fill="#e2e8f0"/><path d="M7.2 8.2v3.4M5.5 9.9h3.4" stroke="#0f172a" stroke-width="1.2"/><circle cx="16.2" cy="9.2" r="0.9" fill="#2563eb"/><circle cx="18" cy="10.6" r="0.9" fill="#10b981"/><circle cx="17.2" cy="7.5" r="0.7" fill="#facc15"/><circle cx="15" cy="11.4" r="0.7" fill="#facc15"/>`,
    snes: `<rect x="2" y="6.8" width="20" height="10.4" rx="5.2" fill="#cbd5e1" stroke="#475569" stroke-width="0.9"/><path d="M6.8 9.8v4.4M4.6 12h4.4" stroke="#1e293b" stroke-width="1.6" stroke-linecap="round"/><circle cx="17.2" cy="10.1" r="1" fill="#2563eb"/><circle cx="19.1" cy="12" r="1" fill="#ef4444"/><circle cx="17.2" cy="13.9" r="1" fill="#facc15"/><circle cx="15.3" cy="12" r="1" fill="#22c55e"/><rect x="10.2" y="11.3" width="1.6" height="1.4" rx="0.5" fill="#475569"/><rect x="12.4" y="11.3" width="1.6" height="1.4" rx="0.5" fill="#475569"/>`,
    nes: `<rect x="2" y="7" width="20" height="10" rx="1.6" fill="#cbd5e1" stroke="#334155" stroke-width="0.9"/><rect x="3.5" y="8.4" width="17" height="7.2" rx="0.6" fill="#1e293b"/><path d="M6.8 10v4M4.8 12h4" stroke="#e2e8f0" stroke-width="1.5" stroke-linecap="round"/><rect x="10.3" y="12.8" width="3.4" height="1.3" rx="0.4" fill="#64748b"/><circle cx="16.2" cy="13" r="1.2" fill="#ef4444"/><circle cx="18.8" cy="11.6" r="1.2" fill="#ef4444"/>`,
    gb: `<rect x="5.2" y="2.2" width="13.6" height="19.6" rx="2" fill="#e2e8f0" stroke="#475569" stroke-width="0.9"/><rect x="7" y="4" width="10" height="7.8" rx="0.8" fill="#334155"/><rect x="8.1" y="5" width="7.8" height="5.8" rx="0.3" fill="#84cc16"/><path d="M8.5 14v3.4M6.8 15.7h3.4" stroke="#0f172a" stroke-width="1.3"/><circle cx="16.3" cy="14.9" r="1.05" fill="#be123c"/><circle cx="14.1" cy="16.5" r="1.05" fill="#be123c"/>`,
    gba: `<rect x="1.8" y="6.8" width="20.4" height="10.4" rx="3.8" fill="#6366f1" stroke="#312e81" stroke-width="0.9"/><rect x="6.8" y="8.4" width="10.4" height="7.2" rx="0.6" fill="#0f172a"/><rect x="7.7" y="9.2" width="8.6" height="5.6" rx="0.3" fill="#38bdf8" fill-opacity="0.55"/><path d="M4.3 10.6v3.2M2.7 12.2h3.2" stroke="#e2e8f0" stroke-width="1.25"/><circle cx="19.2" cy="11" r="0.95" fill="#e2e8f0"/><circle cx="20.6" cy="12.8" r="0.95" fill="#e2e8f0"/>`,
    ps5: `<path d="M7.2 2.4c1.3 1 2.2 2.4 2.3 4.5v13.5H7.2V2.4Z" fill="#f8fafc" stroke="#475569" stroke-width="0.7"/><path d="M16.8 2.4c-1.3 1-2.2 2.4-2.3 4.5v13.5h2.3V2.4Z" fill="#f8fafc" stroke="#475569" stroke-width="0.7"/><rect x="9.6" y="4.2" width="4.8" height="16.2" rx="0.6" fill="#0f172a"/><rect x="9.3" y="5.8" width="0.7" height="10.4" rx="0.35" fill="#38bdf8"/><rect x="14" y="5.8" width="0.7" height="10.4" rx="0.35" fill="#38bdf8"/><rect x="5.6" y="20.2" width="12.8" height="1.8" rx="0.8" fill="#1e293b"/>`,
    ps4: `<polygon points="4.5,6.2 20.5,6.2 19,12.2 3,12.2" fill="#0f172a" stroke="#334155" stroke-width="0.8"/><polygon points="5,13 21,13 19.5,18.2 3.5,18.2" fill="#1e293b" stroke="#334155" stroke-width="0.8"/><rect x="4" y="12" width="15.5" height="1.2" rx="0.5" fill="#2563eb"/>`,
    ps3: `<path d="M3 16c1.5-6.8 4.8-9.5 9-9.5s7.5 2.7 9 9.5v2.2H3V16Z" fill="#0f172a" stroke="#334155" stroke-width="0.9"/><path d="M4.5 14.2h15" stroke="#64748b" stroke-width="1"/><rect x="5.5" y="16" width="13" height="0.9" fill="#38bdf8"/>`,
    ps2: `<rect x="4" y="4.8" width="16" height="14.4" rx="0.8" fill="#0f172a" stroke="#334155" stroke-width="0.9"/><path d="M7 6.5v11M9.5 6.5v11M12 6.5v11" stroke="#334155" stroke-width="1"/><rect x="15.2" y="6.8" width="2.5" height="8" rx="0.4" fill="#2563eb"/><circle cx="16.5" cy="17" r="0.9" fill="#22c55e"/>`,
    ps1: `<rect x="2.5" y="6.5" width="19" height="11" rx="1.6" fill="#94a3b8" stroke="#334155" stroke-width="0.9"/><circle cx="12" cy="12" r="4.3" fill="#cbd5e1" stroke="#475569" stroke-width="0.9"/><circle cx="5.4" cy="10.2" r="1.1" fill="#64748b"/><circle cx="18.6" cy="10.2" r="1.1" fill="#64748b"/>`,
    psp: `<rect x="1.6" y="6.8" width="20.8" height="10.4" rx="4.4" fill="#0f172a" stroke="#475569" stroke-width="0.9"/><rect x="6.2" y="8.2" width="11.6" height="7.6" rx="0.6" fill="#1e293b"/><rect x="7" y="8.9" width="10" height="3.2" rx="0.3" fill="#60a5fa" fill-opacity="0.45"/><path d="M3.9 9.8v2.6M2.6 11.1h2.6" stroke="#cbd5e1" stroke-width="1.05"/><circle cx="3.9" cy="14.4" r="1" fill="#475569"/><circle cx="19.6" cy="10.4" r="0.55" fill="#22c55e"/><circle cx="19.6" cy="13.4" r="0.55" fill="#38bdf8"/><circle cx="18.2" cy="11.9" r="0.55" fill="#e879f9"/><circle cx="21" cy="11.9" r="0.55" fill="#f87171"/>`,
    psvita: `<rect x="1.4" y="6.2" width="21.2" height="11.6" rx="5.2" fill="#0f172a" stroke="#38bdf8" stroke-width="0.95"/><rect x="6.4" y="7.8" width="11.2" height="8.4" rx="0.8" fill="#1e293b"/><circle cx="4" cy="14.2" r="1.1" fill="#38bdf8"/><circle cx="20" cy="14.2" r="1.1" fill="#38bdf8"/><path d="M4 8.9v2.4M2.8 10.1h2.4" stroke="#e2e8f0" stroke-width="1"/><circle cx="20" cy="9.2" r="0.55" fill="#e2e8f0"/><circle cx="18.8" cy="10.4" r="0.55" fill="#e2e8f0"/><circle cx="21.2" cy="10.4" r="0.55" fill="#e2e8f0"/>`,
    xbox: `<circle cx="12" cy="12" r="9.4" fill="#15803d" stroke="#22c55e" stroke-width="1.2"/><path d="M6.4 6.8c2.1 1.4 4.1 3.4 5.6 5.4 1.5-2 3.5-4 5.6-5.4M6.2 17.5c1.2-3 3.3-5.2 5.8-5.3 2.5.1 4.6 2.3 5.8 5.3" stroke="#f8fafc" stroke-width="1.9" stroke-linecap="round"/>`,
    genesis: `<rect x="2.2" y="5.8" width="19.6" height="12.4" rx="1.6" fill="#0f172a" stroke="#334155" stroke-width="0.9"/><circle cx="10" cy="12" r="4.6" fill="#1e293b" stroke="#64748b" stroke-width="0.9"/><rect x="16.2" y="8" width="3.8" height="8" rx="0.5" fill="#334155"/><rect x="16.9" y="9.2" width="2.4" height="2" rx="0.3" fill="#ef4444"/>`,
    saturn: `<rect x="2.2" y="6.2" width="19.6" height="11.6" rx="2.2" fill="#1e293b" stroke="#475569" stroke-width="0.9"/><circle cx="12" cy="12" r="4.4" fill="#0f172a" stroke="#38bdf8" stroke-width="0.9"/><path d="M6.4 13.8c3.4 1.8 8 1.2 11.2-1.8" stroke="#facc15" stroke-width="1.2" stroke-linecap="round"/>`,
    dreamcast: `<rect x="2.5" y="5.5" width="19" height="13" rx="2.4" fill="#f8fafc" stroke="#475569" stroke-width="0.9"/><circle cx="12" cy="12" r="4.5" fill="#e2e8f0" stroke="#94a3b8" stroke-width="0.8"/><path d="M12 10.2c1.1 0 1.9.8 1.9 1.8 0 1.3-1.1 2.2-2.5 2.2-1.7 0-3-1.3-3-2.9 0-2 1.6-3.5 3.8-3.5 2.1 0 3.7 1.3 4 3.2" stroke="#f97316" stroke-width="1.35" stroke-linecap="round"/>`,
    neogeo: `<rect x="2.4" y="6" width="19.2" height="12" rx="1.6" fill="#0f172a" stroke="#facc15" stroke-width="0.95"/><rect x="5" y="8.2" width="14" height="7.6" rx="0.8" fill="#1e293b"/><rect x="6.5" y="9.8" width="11" height="2" rx="0.4" fill="#facc15"/><rect x="6.5" y="12.8" width="7" height="1.5" rx="0.4" fill="#38bdf8"/>`,
    atari: `<rect x="2.2" y="6" width="19.6" height="12" rx="1.4" fill="#0f172a" stroke="#b45309" stroke-width="1"/><rect x="3.2" y="13.2" width="17.6" height="3.8" fill="#92400e"/><path d="M12 7.5v4.8M9.4 12.3c1.2-.5 1.8-1.9 1.8-4.8M14.6 12.3c-1.2-.5-1.8-1.9-1.8-4.8" stroke="#f97316" stroke-width="1.3" stroke-linecap="round"/>`,
    spectrum: `<rect x="2.2" y="6.8" width="19.6" height="10.4" rx="1.2" fill="#0f172a" stroke="#475569" stroke-width="0.9"/><rect x="4" y="9" width="10.4" height="5.8" rx="0.5" fill="#1e293b"/><path d="M15 17.1l2.2-9.5h1.2l-2.2 9.5H15Z" fill="#ef4444"/><path d="M16.5 17.1l2.2-9.5h1.2l-2.2 9.5h-1.2Z" fill="#facc15"/><path d="M18 17.1l2.2-9.5h1.2l-2.2 9.5H18Z" fill="#22c55e"/><path d="M19.5 17.1l1.8-7.6v7.6h-1.8Z" fill="#38bdf8"/>`,
    "3do": `<circle cx="7" cy="9" r="3" fill="#ef4444"/><rect x="12.5" y="6" width="6" height="6" rx="0.8" fill="#facc15"/><polygon points="7,18.5 12,11.5 17,18.5" fill="#22c55e"/><circle cx="17.2" cy="15.8" r="2.7" fill="#3b82f6"/>`,
    jaguar: `<rect x="2" y="6.5" width="20" height="11" rx="2.8" fill="#1e293b" stroke="#475569" stroke-width="0.9"/><rect x="7.8" y="8" width="8.4" height="3.2" rx="0.5" fill="#b91c1c"/><rect x="8.8" y="12.6" width="6.4" height="3" rx="0.4" fill="#64748b"/><path d="M4.8 11.4v2.6M3.5 12.7h2.6" stroke="#e2e8f0" stroke-width="1.1"/><circle cx="18.8" cy="12.6" r="0.9" fill="#ef4444"/>`,
    windows: `<polygon points="3,5.6 10.9,4.5 10.9,11.3 3,11.3" fill="#0ea5e9"/><polygon points="12.2,4.3 21,3 21,11.3 12.2,11.3" fill="#0284c7"/><polygon points="3,12.6 10.9,12.6 10.9,19.5 3,18.4" fill="#0284c7"/><polygon points="12.2,12.6 21,12.6 21,21 12.2,19.7" fill="#2563eb"/>`,
    android: `<path d="M5.5 14.5a6.5 6.5 0 0 1 13 0v2.5h-13v-2.5Z" fill="#22c55e"/><path d="M8.5 8.8 6.8 6M15.5 8.8 17.2 6" stroke="#22c55e" stroke-width="1.5" stroke-linecap="round"/><circle cx="9.6" cy="12.6" r="1.05" fill="#052e16"/><circle cx="14.4" cy="12.6" r="1.05" fill="#052e16"/>`,
    linux: `<ellipse cx="12" cy="13.2" rx="5.8" ry="7.4" fill="#0f172a"/><ellipse cx="12" cy="14.2" rx="3.7" ry="5.1" fill="#f8fafc"/><circle cx="10.2" cy="8.2" r="1.35" fill="#f8fafc"/><circle cx="13.8" cy="8.2" r="1.35" fill="#f8fafc"/><circle cx="10.4" cy="8.3" r="0.6" fill="#0f172a"/><circle cx="13.6" cy="8.3" r="0.6" fill="#0f172a"/><polygon points="10.4,9.8 13.6,9.8 12,11.8" fill="#f59e0b"/><ellipse cx="8.6" cy="20.2" rx="2.4" ry="1.2" fill="#f59e0b"/><ellipse cx="15.4" cy="20.2" rx="2.4" ry="1.2" fill="#f59e0b"/>`,
    macos: `<rect x="3" y="4.2" width="18" height="12.6" rx="1.6" fill="#1e293b" stroke="#94a3b8" stroke-width="1"/><rect x="4.5" y="5.6" width="15" height="9.8" rx="0.7" fill="#38bdf8"/><path d="M12 5.6v9.8h7.5V5.6H12Z" fill="#0284c7"/><circle cx="9.3" cy="9.4" r="0.8" fill="#0f172a"/><circle cx="14.7" cy="9.4" r="0.8" fill="#f8fafc"/><path d="M8.5 12.2c1.1 1.4 5.9 1.4 7 0" stroke="#0f172a" stroke-width="1.2" stroke-linecap="round"/><rect x="9.2" y="17.2" width="5.6" height="2" rx="0.5" fill="#cbd5e1"/><rect x="7" y="19.2" width="10" height="1.2" rx="0.6" fill="#94a3b8"/>`,
    ios: `<rect x="6.5" y="2.2" width="11" height="19.6" rx="2.4" fill="#1e293b" stroke="#94a3b8" stroke-width="1"/><rect x="7.7" y="3.5" width="8.6" height="17" rx="1.5" fill="#0f172a"/><rect x="9.9" y="4.3" width="4.2" height="1.15" rx="0.57" fill="#38bdf8"/><rect x="9.6" y="18.6" width="4.8" height="0.8" rx="0.4" fill="#cbd5e1"/>`,
    web: `<circle cx="12" cy="12" r="9" fill="#0284c7"/><ellipse cx="12" cy="12" rx="4.2" ry="9" stroke="#bae6fd" stroke-width="1.25"/><path d="M3.5 9h17M3.5 15h17" stroke="#bae6fd" stroke-width="1.2"/>`
  };

  const PLATFORMS = [
    { id: "switch", name: "Nintendo Switch" },
    { id: "switch2", name: "Nintendo Switch 2" },
    { id: "3ds", name: "Nintendo 3DS" },
    { id: "ds", name: "Nintendo DS" },
    { id: "wiiu", name: "Nintendo Wii U" },
    { id: "wii", name: "Nintendo Wii" },
    { id: "gc", name: "Nintendo GameCube" },
    { id: "n64", name: "Nintendo 64" },
    { id: "snes", name: "Super Nintendo (SNES)" },
    { id: "nes", name: "Nintendo NES" },
    { id: "gb", name: "Game Boy" },
    { id: "gba", name: "Game Boy Advance" },
    { id: "ps5", name: "PlayStation 5" },
    { id: "ps4", name: "PlayStation 4" },
    { id: "ps3", name: "PlayStation 3" },
    { id: "ps2", name: "PlayStation 2" },
    { id: "ps1", name: "PlayStation 1" },
    { id: "psp", name: "PlayStation Portable" },
    { id: "psvita", name: "PlayStation Vita" },
    { id: "xbox", name: "Xbox" },
    { id: "genesis", name: "Sega Genesis" },
    { id: "saturn", name: "Sega Saturn" },
    { id: "dreamcast", name: "Sega Dreamcast" },
    { id: "neogeo", name: "Neo Geo" },
    { id: "atari", name: "Atari" },
    { id: "spectrum", name: "ZX Spectrum" },
    { id: "3do", name: "3DO" },
    { id: "jaguar", name: "Atari Jaguar" },
    { id: "windows", name: "Windows" },
    { id: "android", name: "Android" },
    { id: "linux", name: "Linux" },
    { id: "macos", name: "macOS" },
    { id: "ios", name: "iOS" },
    { id: "web", name: "Web" }
  ];

  // Specific matchers ordered BEFORE generic substrings (e.g. switch2 before switch, 3ds before ds)
  const MATCHERS = [
    ["switch2", /\bswitch\s*2\b|\bsw2\b|\bns2\b/i],
    ["switch", /\bnintendo\s*switch\b|\bswitch\b|\bnsw\b/i],
    ["3ds", /\b3ds\b/i],
    ["ds", /\bnintendo\s*ds\b|\bnds\b|\bds\b/i],
    ["wiiu", /\bwii\s*u\b|\bwiiu\b/i],
    ["wii", /\bwii\b/i],
    ["gc", /\bgamecube\b|\bgcn\b|\bgc\b/i],
    ["n64", /\bnintendo\s*64\b|\bn64\b/i],
    ["snes", /\bsnes\b|\bsuper\s*nintendo\b|\bsuper\s*famicom\b/i],
    ["nes", /\bnes\b|\bfamicom\b/i],
    ["gba", /\bgba\b|\bgame\s*boy\s*advance\b/i],
    ["gb", /\bgbc\b|\bgame\s*boy\b|\bgb\b/i],
    ["ps5", /\bplaystation\s*5\b|\bps5\b/i],
    ["ps4", /\bplaystation\s*4\b|\bps4\b/i],
    ["ps3", /\bplaystation\s*3\b|\bps3\b/i],
    ["ps2", /\bplaystation\s*2\b|\bps2\b/i],
    ["psvita", /\bps\s*vita\b|\bvita\b/i],
    ["psp", /\bpsp\b|\bplaystation\s*portable\b/i],
    ["ps1", /\bplaystation\s*1?\b|\bps1\b|\bpsx\b/i],
    ["xbox", /\bxbox\b/i],
    ["genesis", /\bgenesis\b|\bmega\s*drive\b/i],
    ["saturn", /\bsaturn\b/i],
    ["dreamcast", /\bdreamcast\b/i],
    ["neogeo", /\bneo\s*geo\b|\bneogeo\b/i],
    ["jaguar", /\bjaguar\b/i],
    ["atari", /\batari\b/i],
    ["spectrum", /\bspectrum\b|\bzx\b/i],
    ["3do", /\b3do\b/i],
    ["windows", /\bwindows\b|\bwin32\b|\bwin11\b/i],
    ["android", /\bandroid\b/i],
    ["linux", /\blinux\b|\bubuntu\b|\bsteam\s*os\b/i],
    ["macos", /\bmacos\b|\bmac\s*os\b|\bosx\b/i],
    ["ios", /\bios\b|\biphone\b|\bipad\b/i],
    ["web", /\bweb\b|\bbrowser\b/i]
  ];

  function resolvePlatformId(nameOrId) {
    const raw = String(nameOrId || "").trim();
    if (!raw) return null;
    const low = raw.toLowerCase();
    if (Object.prototype.hasOwnProperty.call(ICONS, low)) return low;
    for (const [id, re] of MATCHERS) {
      if (re.test(raw)) return id;
    }
    return null;
  }

  function hasPlatformIcon(nameOrId) {
    return resolvePlatformId(nameOrId) !== null;
  }

  function renderPlatformIcon(nameOrId, size = 18) {
    const id = resolvePlatformId(nameOrId) || "web";
    const px = Math.max(12, Math.round(Number(size) || 18));
    return `<svg class="storm-platform-svg" data-platform-icon="${id}" width="${px}" height="${px}" viewBox="0 0 24 24" fill="none" aria-hidden="true">${ICONS[id]}</svg>`;
  }

  return { PLATFORMS, ICONS, resolvePlatformId, hasPlatformIcon, renderPlatformIcon };
})();

const StormLanguageFlags = (function () {
  const FLAGS = {
    auto: `<rect width="24" height="16" fill="#0f172a"/><circle cx="12" cy="8" r="5.6" fill="#0284c7" stroke="#bae6fd" stroke-width="0.8"/><ellipse cx="12" cy="8" rx="2.7" ry="5.6" stroke="#e0f2fe" stroke-width="0.85"/><path d="M6.6 6.4h10.8M6.6 9.6h10.8" stroke="#e0f2fe" stroke-width="0.8"/>`,
    de: `<rect width="24" height="5.34" fill="#111827"/><rect y="5.34" width="24" height="5.33" fill="#dc2626"/><rect y="10.67" width="24" height="5.33" fill="#facc15"/>`,
    en: `<rect width="24" height="16" fill="#012169"/><path d="M0 0 24 16M24 0 0 16" stroke="#ffffff" stroke-width="3.2"/><path d="M0 0 24 16M24 0 0 16" stroke="#c8102e" stroke-width="1.3"/><path d="M12 0v16M0 8h24" stroke="#ffffff" stroke-width="4.8"/><path d="M12 0v16M0 8h24" stroke="#c8102e" stroke-width="2.6"/>`,
    es: `<rect width="24" height="16" fill="#c60b1e"/><rect y="4" width="24" height="8" fill="#ffc400"/><rect x="5.2" y="6.1" width="2.4" height="3.8" rx="0.5" fill="#c60b1e"/><rect x="5.8" y="6.9" width="1.2" height="2.2" fill="#f59e0b"/>`,
    fr: `<rect width="8" height="16" fill="#0055a4"/><rect x="8" width="8" height="16" fill="#ffffff"/><rect x="16" width="8" height="16" fill="#ef4135"/>`,
    it: `<rect width="8" height="16" fill="#009246"/><rect x="8" width="8" height="16" fill="#ffffff"/><rect x="16" width="8" height="16" fill="#ce2b37"/>`,
    "pt-BR": `<rect width="24" height="16" fill="#009c3b"/><polygon points="12,2.2 21.4,8 12,13.8 2.6,8" fill="#ffdf00"/><circle cx="12" cy="8" r="3.6" fill="#002776"/><path d="M8.6 7.5c2.2-.8 4.8-.6 6.8.9" stroke="#ffffff" stroke-width="0.9"/>`,
    vi: `<rect width="24" height="16" fill="#da251d"/><polygon points="12,3.4 13.3,7.1 17.2,7.1 14,9.4 15.2,13.1 12,10.8 8.8,13.1 10,9.4 6.8,7.1 10.7,7.1" fill="#ffff00"/>`,
    be: `<rect width="24" height="10.67" fill="#c8313e"/><rect y="10.67" width="24" height="5.33" fill="#4aa657"/><rect width="3.8" height="16" fill="#ffffff"/><path d="M1.9 2.2 3.1 4 1.9 5.8.7 4 1.9 2.2ZM1.9 6.6 3.1 8.4 1.9 10.2.7 8.4 1.9 6.6ZM1.9 11 3.1 12.8 1.9 14.6.7 12.8 1.9 11Z" fill="#c8313e"/>`,
    ru: `<rect width="24" height="5.34" fill="#ffffff"/><rect y="5.34" width="24" height="5.33" fill="#0039a6"/><rect y="10.67" width="24" height="5.33" fill="#d52b1e"/>`,
    uk: `<rect width="24" height="8" fill="#0057b7"/><rect y="8" width="24" height="8" fill="#ffd700"/>`,
    ur: `<rect width="24" height="16" fill="#01411c"/><rect width="6" height="16" fill="#ffffff"/><circle cx="15" cy="8" r="4.1" fill="#ffffff"/><circle cx="16.3" cy="7.3" r="3.4" fill="#01411c"/><polygon points="17.3,4.7 17.8,6.1 19.2,6.1 18.1,7 18.5,8.3 17.3,7.5 16.1,8.3 16.5,7 15.4,6.1 16.8,6.1" fill="#ffffff"/>`,
    ar: `<rect width="24" height="16" fill="#006c35"/><path d="M6.2 6.8h11.6M7.4 5.5c1.6.9 2.6-.9 4.2 0 1.4.8 2.8-.6 4.4.1" stroke="#ffffff" stroke-width="1.2" stroke-linecap="round"/><path d="M7.2 11h9.6" stroke="#ffffff" stroke-width="1.4" stroke-linecap="round"/><path d="M15.8 10v2" stroke="#ffffff" stroke-width="1.1"/>`,
    hi: `<rect width="24" height="5.34" fill="#ff9933"/><rect y="5.34" width="24" height="5.33" fill="#ffffff"/><rect y="10.67" width="24" height="5.33" fill="#138808"/><circle cx="12" cy="8" r="2.1" stroke="#000080" stroke-width="0.7"/><circle cx="12" cy="8" r="0.6" fill="#000080"/>`,
    bn: `<rect width="24" height="16" fill="#006a4e"/><circle cx="10.8" cy="8" r="4.4" fill="#f42a41"/>`,
    ja: `<rect width="24" height="16" fill="#ffffff"/><circle cx="12" cy="8" r="4.6" fill="#bc002d"/>`,
    zh: `<rect width="24" height="16" fill="#de2910"/><polygon points="5.2,2.4 6,4.9 8.6,4.9 6.5,6.4 7.3,8.9 5.2,7.4 3.1,8.9 3.9,6.4 1.8,4.9 4.4,4.9" fill="#ffde00"/><circle cx="10.2" cy="2.6" r="0.7" fill="#ffde00"/><circle cx="11.6" cy="4.2" r="0.7" fill="#ffde00"/><circle cx="11.6" cy="6.6" r="0.7" fill="#ffde00"/><circle cx="10.1" cy="8.2" r="0.7" fill="#ffde00"/>`
  };

  const LANGUAGES = [
    { code: "auto", native: "Авто (ОС)", rtl: false, tag: "OS" },
    { code: "de", native: "Deutsch", rtl: false, tag: "DE" },
    { code: "en", native: "English", rtl: false, tag: "EN" },
    { code: "es", native: "Español", rtl: false, tag: "ES" },
    { code: "fr", native: "Français", rtl: false, tag: "FR" },
    { code: "it", native: "Italiano", rtl: false, tag: "IT" },
    { code: "pt-BR", native: "Português (Brasil)", rtl: false, tag: "PT" },
    { code: "vi", native: "Tiếng Việt", rtl: false, tag: "VI" },
    { code: "be", native: "Беларуская", rtl: false, tag: "BE" },
    { code: "ru", native: "Русский", rtl: false, tag: "RU" },
    { code: "uk", native: "Українська", rtl: false, tag: "UK" },
    { code: "ur", native: "اردو", rtl: true, tag: "RTL" },
    { code: "ar", native: "العربية", rtl: true, tag: "RTL" },
    { code: "hi", native: "हिन्दी", rtl: false, tag: "HI" },
    { code: "bn", native: "বাংলা", rtl: false, tag: "BN" },
    { code: "ja", native: "日本語", rtl: false, tag: "JA" },
    { code: "zh", native: "简体中文", rtl: false, tag: "ZH" }
  ];

  function resolveLangCode(codeOrName) {
    const raw = String(codeOrName || "").trim();
    if (!raw) return "auto";
    if (Object.prototype.hasOwnProperty.call(FLAGS, raw)) return raw;
    const low = raw.toLowerCase();
    for (const lg of LANGUAGES) {
      if (lg.code.toLowerCase() === low || lg.native.toLowerCase() === low) return lg.code;
    }
    if (low.includes("авто") || low.includes("auto")) return "auto";
    if (low.includes("portugu")) return "pt-BR";
    if (low.includes("中文") || low.startsWith("zh")) return "zh";
    if (low.startsWith("pt")) return "pt-BR";
    const base = low.split(/[-_]/)[0];
    if (Object.prototype.hasOwnProperty.call(FLAGS, base)) return base;
    return null;
  }

  function renderLanguageFlag(codeOrName, width = 22, height = 15) {
    const code = resolveLangCode(codeOrName) || "auto";
    const w = Math.max(12, Math.round(Number(width) || 22));
    const h = Math.max(9, Math.round(Number(height) || 15));
    return `<svg class="storm-flag-svg" data-lang-flag="${code}" width="${w}" height="${h}" viewBox="0 0 24 16" fill="none" aria-hidden="true">${FLAGS[code]}</svg>`;
  }

  return { LANGUAGES, FLAGS, resolveLangCode, renderLanguageFlag };
})();

/* Law 84 (G-VERSION-BADGE-COOKIES-FOOTER-AND-SITE-SHIELD / DEF-037):
   StormVersionBadge, StormCookieConsent, StormLegalFooter, StormSiteShield. */
const StormVersionBadge = (function () {
  const SEMVER_RE = /^\d+\.\d+(?:\.\d+)?(?:-[0-9A-Za-z.-]+)?$/;

  function normalizeVersion(ver) {
    let s = String(ver === undefined || ver === null ? '' : ver).trim();
    s = s.replace(/^[vV]+(?=\d)/, '').trim();
    return s;
  }

  function isValidSemver(ver) {
    const raw = String(ver === undefined || ver === null ? '' : ver).trim();
    if (/^[vV]/.test(raw)) return false;
    return SEMVER_RE.test(raw);
  }

  function escapeAttr(val) {
    return String(val)
      .replace(/&/g, '&amp;')
      .replace(/</g, '&lt;')
      .replace(/>/g, '&gt;')
      .replace(/"/g, '&quot;');
  }

  function renderVersionBadge(ver, opts) {
    const cfg = opts && typeof opts === 'object' ? opts : {};
    const clean = normalizeVersion(ver) || '0.0.0';
    const title = cfg.title ? String(cfg.title) : ('Версия ' + clean);
    const idAttr = cfg.id ? ' id="' + escapeAttr(cfg.id) + '"' : '';
    return '<span class="storm-version-badge"' + idAttr + ' data-app-version="' + escapeAttr(clean) + '" title="' + escapeAttr(title) + '">' + escapeAttr(clean) + '</span>';
  }

  return { SEMVER_RE, normalizeVersion, isValidSemver, renderVersionBadge };
})();

const StormCookieConsent = (function () {
  const STORAGE_KEY = 'storm_cookie_consent_v1';
  const CONSENT_VERSION = '1';
  const COOKIE_MAX_AGE = 31536000;
  let memConsent = null;

  function parseConsentRaw(raw) {
    if (!raw) return null;
    const str = String(raw).trim();
    if (!str) return null;
    if (str === 'accepted' || str === 'all') {
      return { mode: 'all', version: CONSENT_VERSION, acceptedAt: new Date().toISOString() };
    }
    if (str === 'essential' || str === 'dismissed') {
      return { mode: 'essential', version: CONSENT_VERSION, acceptedAt: new Date().toISOString() };
    }
    try {
      const parsed = JSON.parse(str);
      if (parsed && (parsed.mode === 'essential' || parsed.mode === 'all')) return parsed;
    } catch (err) {
      if (typeof console !== 'undefined' && console.debug) console.debug('[StormCookieConsent:parse]', err);
    }
    return null;
  }

  function readCookieRaw() {
    try {
      const doc = globalScope.document;
      if (!doc || !doc.cookie) return null;
      const prefix = STORAGE_KEY + '=';
      const parts = String(doc.cookie).split(';');
      for (let i = 0; i < parts.length; i++) {
        const part = parts[i].trim();
        if (part.indexOf(prefix) === 0) {
          return decodeURIComponent(part.slice(prefix.length));
        }
      }
    } catch (err) {
      if (typeof console !== 'undefined' && console.debug) console.debug('[StormCookieConsent:cookieRead]', err);
    }
    return null;
  }

  function writeCookieRaw(serialized) {
    try {
      const doc = globalScope.document;
      if (!doc) return;
      const loc = globalScope.location;
      const secureFlag = loc && loc.protocol === 'https:' ? '; Secure' : '';
      doc.cookie = STORAGE_KEY + '=' + encodeURIComponent(serialized) + '; Max-Age=' + COOKIE_MAX_AGE + '; Path=/; SameSite=Lax' + secureFlag;
    } catch (err) {
      if (typeof console !== 'undefined' && console.debug) console.debug('[StormCookieConsent:cookieWrite]', err);
    }
  }

  function clearCookieRaw() {
    try {
      const doc = globalScope.document;
      if (!doc) return;
      const loc = globalScope.location;
      const secureFlag = loc && loc.protocol === 'https:' ? '; Secure' : '';
      doc.cookie = STORAGE_KEY + '=; Max-Age=0; Path=/; SameSite=Lax' + secureFlag;
    } catch (err) {
      if (typeof console !== 'undefined' && console.debug) console.debug('[StormCookieConsent:cookieClear]', err);
    }
  }

  function getConsent() {
    let lsRec = null;
    try {
      const raw = globalScope.localStorage ? globalScope.localStorage.getItem(STORAGE_KEY) : null;
      lsRec = parseConsentRaw(raw);
    } catch (err) {
      if (typeof console !== 'undefined' && console.debug) console.debug('[StormCookieConsent:get]', err);
    }
    const ckRec = parseConsentRaw(readCookieRaw());
    const found = lsRec || ckRec || memConsent;
    if (!found) return null;
    memConsent = found;
    // Self-heal missing or legacy-formatted store so future synchronous reads always match
    try {
      const serialized = JSON.stringify(found);
      if (!lsRec && globalScope.localStorage) {
        globalScope.localStorage.setItem(STORAGE_KEY, serialized);
      }
      if (!ckRec) {
        writeCookieRaw(serialized);
      }
    } catch (err) {
      if (typeof console !== 'undefined' && console.debug) console.debug('[StormCookieConsent:heal]', err);
    }
    return found;
  }

  function saveConsent(mode) {
    const safeMode = mode === 'all' ? 'all' : 'essential';
    const rec = { mode: safeMode, version: CONSENT_VERSION, acceptedAt: new Date().toISOString() };
    const serialized = JSON.stringify(rec);
    memConsent = rec;
    try {
      if (globalScope.localStorage) {
        globalScope.localStorage.setItem(STORAGE_KEY, serialized);
      }
    } catch (err) {
      if (typeof console !== 'undefined' && console.debug) console.debug('[StormCookieConsent:save]', err);
    }
    writeCookieRaw(serialized);
    return rec;
  }

  function clearConsent() {
    memConsent = null;
    try {
      if (globalScope.localStorage) globalScope.localStorage.removeItem(STORAGE_KEY);
    } catch (err) {
      if (typeof console !== 'undefined' && console.debug) console.debug('[StormCookieConsent:clear]', err);
    }
    clearCookieRaw();
  }

  function mount(opts) {
    const cfg = opts && typeof opts === 'object' ? opts : {};
    const doc = globalScope.document;
    if (!doc) return { open: function () {}, close: function () {}, isOpen: function () { return false; }, getConsent, saveConsent, clearConsent };
    const hostEl = cfg.hostEl || doc.body;
    const siteName = cfg.siteName ? String(cfg.siteName) : (cfg.appName ? String(cfg.appName) : 'STORM');
    const links = cfg.links && typeof cfg.links === 'object' ? cfg.links : {
      cookies: cfg.policyUrl || '/cookies',
      privacy: cfg.privacyUrl || '/privacy',
      terms: cfg.termsUrl || '/terms'
    };
    const onOpenLegal = typeof cfg.onOpenLegal === 'function' ? cfg.onOpenLegal : null;
    const onChange = typeof cfg.onChange === 'function' ? cfg.onChange : null;

    let urlForce = false;
    try {
      const sp = new URLSearchParams(globalScope.location ? (globalScope.location.search || '') : '');
      urlForce = sp.get('cookies') === '1';
    } catch (err) {
      if (typeof console !== 'undefined' && console.debug) console.debug('[StormCookieConsent:url]', err);
    }

    let banner = hostEl.querySelector(':scope > .storm-cookie-banner') || doc.getElementById('stormCookieBanner');
    const setOpenState = function (isOpenFlag) {
      banner.hidden = !isOpenFlag;
      if (isOpenFlag) {
        banner.removeAttribute('aria-hidden');
      } else {
        banner.setAttribute('aria-hidden', 'true');
      }
    };

    if (!banner) {
      banner = doc.createElement('aside');
      banner.id = 'stormCookieBanner';
      banner.className = 'storm-cookie-banner';
      banner.setAttribute('role', 'region');
      banner.setAttribute('aria-label', 'Уведомление о cookie и локальном хранилище');
      setOpenState(false);

      const makeLinkEl = function (label, tab, href) {
        if (onOpenLegal) {
          const b = doc.createElement('button');
          b.type = 'button';
          b.className = 'storm-cookie-link';
          b.setAttribute('data-legal-tab', tab);
          b.textContent = label;
          b.addEventListener('click', function () { onOpenLegal(tab); });
          return b;
        }
        const a = doc.createElement('a');
        a.className = 'storm-cookie-link';
        a.href = href || ('/' + tab);
        a.textContent = label;
        return a;
      };

      const hd = doc.createElement('div');
      hd.className = 'storm-cookie-head';
      const title = doc.createElement('div');
      title.className = 'storm-cookie-title';
      title.textContent = 'Cookie и локальные настройки ' + siteName;
      const closeBtn = doc.createElement('button');
      closeBtn.type = 'button';
      closeBtn.className = 'storm-cookie-close';
      closeBtn.setAttribute('aria-label', 'Закрыть уведомление о cookie');
      closeBtn.textContent = 'x';
      hd.appendChild(title);
      hd.appendChild(closeBtn);

      const text = doc.createElement('p');
      text.className = 'storm-cookie-text';
      text.textContent = 'Используются обязательные cookie для работы сессии и локальное хранилище браузера (localStorage / IndexedDB) для темы, языка, настроек и кэша. Подробности:';

      const linksRow = doc.createElement('div');
      linksRow.className = 'storm-cookie-links';
      linksRow.appendChild(makeLinkEl('Политика Cookie', 'cookies', links.cookies || '/cookies'));
      linksRow.appendChild(makeLinkEl('Конфиденциальность', 'privacy', links.privacy || '/privacy'));
      linksRow.appendChild(makeLinkEl('Условия использования', 'terms', links.terms || '/terms'));

      const actions = doc.createElement('div');
      actions.className = 'storm-cookie-actions';
      const btnEssential = doc.createElement('button');
      btnEssential.type = 'button';
      btnEssential.className = 'storm-cookie-btn';
      btnEssential.setAttribute('data-cookie-action', 'essential');
      btnEssential.textContent = 'Только обязательные';
      const btnAcceptAll = doc.createElement('button');
      btnAcceptAll.type = 'button';
      btnAcceptAll.className = 'storm-cookie-btn is-primary';
      btnAcceptAll.setAttribute('data-cookie-action', 'all');
      btnAcceptAll.textContent = 'Принять';
      actions.appendChild(btnEssential);
      actions.appendChild(btnAcceptAll);

      banner.appendChild(hd);
      banner.appendChild(text);
      banner.appendChild(linksRow);
      banner.appendChild(actions);
      hostEl.appendChild(banner);

      const choose = function (mode) {
        const rec = saveConsent(mode);
        setOpenState(false);
        if (onChange) onChange(rec);
      };
      closeBtn.addEventListener('click', function () { choose('essential'); });
      btnEssential.addEventListener('click', function () { choose('essential'); });
      btnAcceptAll.addEventListener('click', function () { choose('all'); });
    }

    const open = function () { setOpenState(true); };
    const close = function () { setOpenState(false); };
    const isOpen = function () { return !banner.hidden; };

    const autoShow = cfg.autoShow === undefined ? true : Boolean(cfg.autoShow);
    if (cfg.forceShow || urlForce || (autoShow && !getConsent())) {
      open();
    } else if (!cfg.forceShow && !urlForce && getConsent()) {
      close();
    }

    return { el: banner, open, close, isOpen, getConsent, saveConsent, clearConsent };
  }

  return { STORAGE_KEY, CONSENT_VERSION, getConsent, saveConsent, clearConsent, mount };
})();

const StormLegalFooter = (function () {
  function mount(opts) {
    const cfg = opts && typeof opts === 'object' ? opts : {};
    const doc = globalScope.document;
    if (!doc) return null;
    const hostEl = cfg.hostEl || doc.body;
    const year = cfg.year || new Date().getFullYear();
    const productName = cfg.productName ? String(cfg.productName) : '';
    const version = cfg.version ? StormVersionBadge.normalizeVersion(cfg.version) : '';
    const onOpenCookies = typeof cfg.onOpenCookies === 'function' ? cfg.onOpenCookies : null;
    const onOpenLegal = typeof cfg.onOpenLegal === 'function' ? cfg.onOpenLegal : null;
    const isWebsite = cfg.isWebsite === undefined ? true : Boolean(cfg.isWebsite);

    let footer = hostEl.querySelector(':scope > .storm-legal-footer') || doc.getElementById('stormLegalFooter');
    if (!footer) {
      footer = doc.createElement('footer');
      footer.id = 'stormLegalFooter';
      footer.className = 'storm-legal-footer';
      footer.setAttribute('role', 'contentinfo');
      footer.setAttribute('aria-label', 'Правовая информация STORM TEAM');

      const copy = doc.createElement('span');
      copy.className = 'storm-legal-copy';
      const labelPrefix = productName ? (productName + (version ? ' ' + version : '') + ' | ') : '';
      copy.textContent = labelPrefix + 'Разработано STORM TEAM | \u00A9 ' + year + ' STORM TEAM. Все права защищены.';
      footer.appendChild(copy);

      const links = doc.createElement('div');
      links.className = 'storm-legal-links';
      const addAction = function (text, fn, attrName, attrVal) {
        const b = doc.createElement('button');
        b.type = 'button';
        b.className = 'storm-legal-link';
        b.textContent = text;
        if (attrName) b.setAttribute(attrName, attrVal);
        b.addEventListener('click', fn);
        links.appendChild(b);
      };
      if (isWebsite && onOpenCookies) {
        addAction('Cookies', onOpenCookies, 'data-legal-action', 'cookies');
      }
      if (onOpenLegal) {
        addAction('Конфиденциальность', function () { onOpenLegal('privacy'); }, 'data-legal-action', 'privacy');
        addAction('Условия', function () { onOpenLegal('terms'); }, 'data-legal-action', 'terms');
      }
      if (links.childNodes.length > 0) footer.appendChild(links);
      hostEl.appendChild(footer);
    }
    return footer;
  }

  return { mount };
})();

const StormSiteShield = (function () {
  const REQUIRED_SECURITY_HEADERS = [
    'Content-Security-Policy',
    'X-Frame-Options',
    'X-Content-Type-Options',
    'Referrer-Policy',
    'Permissions-Policy',
    'Strict-Transport-Security'
  ];

  function isFileOrEditableTarget(el) {
    if (!el || el.nodeType !== 1) return false;
    if (el.closest('input, textarea, select, [contenteditable="true"], [contenteditable=""], pre, code, [data-allow-copy="1"]')) {
      return true;
    }
    if (el.closest('a[download], a[href^="blob:"], a[href^="data:"], [data-storm-download], [data-allow-download="1"], input[type="file"], [data-storm-dropzone], .storm-dropzone')) {
      return true;
    }
    return false;
  }

  function hasFilesTransfer(ev) {
    try {
      if (!ev || !ev.dataTransfer || !ev.dataTransfer.types) return false;
      const types = Array.from(ev.dataTransfer.types);
      return types.indexOf('Files') >= 0;
    } catch (err) {
      if (typeof console !== 'undefined' && console.debug) console.debug('[StormSiteShield:dt]', err);
      return false;
    }
  }

  function checkFrameGuard(hostEl) {
    let status = 'top';
    try {
      if (globalScope.self !== globalScope.top) {
        status = 'framed';
      }
    } catch (err) {
      status = 'cross-origin-framed';
      if (typeof console !== 'undefined' && console.debug) console.debug('[StormSiteShield:frame]', err);
    }
    if (hostEl && hostEl.setAttribute) {
      hostEl.setAttribute('data-storm-frame-status', status);
    }
    return status;
  }

  function enable(opts) {
    const cfg = opts && typeof opts === 'object' ? opts : {};
    const doc = globalScope.document;
    if (!doc) {
      return { disable: function () {}, isEnabled: function () { return false; }, getStatus: function () { return { enabled: false }; } };
    }
    const hostEl = cfg.hostEl || doc.documentElement;
    const blockBulkCopy = cfg.blockBulkCopy === undefined ? true : Boolean(cfg.blockBulkCopy);
    const blockSaveShortcut = cfg.blockSaveShortcut === undefined ? true : Boolean(cfg.blockSaveShortcut);
    const blockViewSource = cfg.blockViewSource === undefined ? true : Boolean(cfg.blockViewSource);
    const allowDevtools = cfg.allowDevtools === undefined ? false : Boolean(cfg.allowDevtools);
    const allowAppSave = Boolean(cfg.allowAppSave);

    let enabled = true;
    hostEl.classList.add('storm-shield-active');
    hostEl.setAttribute('data-storm-shield', 'active');
    const frameStatus = checkFrameGuard(hostEl);

    const onCopyCut = function (e) {
      if (!enabled || !blockBulkCopy) return;
      if (isFileOrEditableTarget(e.target)) return;
      const sel = globalScope.getSelection ? globalScope.getSelection() : null;
      const anchorEl = sel && sel.anchorNode ? (sel.anchorNode.nodeType === 1 ? sel.anchorNode : sel.anchorNode.parentElement) : null;
      if (anchorEl && isFileOrEditableTarget(anchorEl)) return;
      e.preventDefault();
    };

    const onSelectStart = function (e) {
      if (!enabled || !blockBulkCopy) return;
      if (isFileOrEditableTarget(e.target)) return;
      e.preventDefault();
    };

    const onDragStart = function (e) {
      if (!enabled) return;
      if (hasFilesTransfer(e)) return;
      if (isFileOrEditableTarget(e.target)) return;
      const t = e.target && e.target.nodeType === 1 ? e.target : null;
      if (t && t.closest('[draggable="true"]')) return;
      if (t && (t.tagName === 'IMG' || t.tagName === 'SVG' || t.closest('svg'))) {
        e.preventDefault();
      }
    };

    const onKeyDown = function (e) {
      if (!enabled) return;
      const ctrl = e.ctrlKey || e.metaKey;
      const code = e.code || '';
      if (blockViewSource && ctrl && !e.shiftKey && !e.altKey && code === 'KeyU') {
        e.preventDefault();
        return;
      }
      if (blockSaveShortcut && !allowAppSave && ctrl && !e.shiftKey && !e.altKey && code === 'KeyS') {
        if (!isFileOrEditableTarget(e.target)) {
          e.preventDefault();
          return;
        }
      }
      if (!allowDevtools) {
        if (code === 'F12' || (ctrl && e.shiftKey && (code === 'KeyI' || code === 'KeyJ' || code === 'KeyC'))) {
          e.preventDefault();
        }
      }
    };

    const onContextMenu = function (e) {
      if (!enabled) return;
      if (isFileOrEditableTarget(e.target)) return;
      if (e.defaultPrevented) return;
      if (!globalScope.StormContextMenu) {
        e.preventDefault();
      }
    };

    hostEl.addEventListener('copy', onCopyCut);
    hostEl.addEventListener('cut', onCopyCut);
    hostEl.addEventListener('selectstart', onSelectStart);
    hostEl.addEventListener('dragstart', onDragStart);
    doc.addEventListener('keydown', onKeyDown);
    hostEl.addEventListener('contextmenu', onContextMenu);

    const disable = function () {
      enabled = false;
      hostEl.classList.remove('storm-shield-active');
      hostEl.removeAttribute('data-storm-shield');
      hostEl.removeEventListener('copy', onCopyCut);
      hostEl.removeEventListener('cut', onCopyCut);
      hostEl.removeEventListener('selectstart', onSelectStart);
      hostEl.removeEventListener('dragstart', onDragStart);
      doc.removeEventListener('keydown', onKeyDown);
      hostEl.removeEventListener('contextmenu', onContextMenu);
    };

    return {
      disable,
      isEnabled: function () { return enabled; },
      getStatus: function () {
        return {
          enabled,
          frameStatus,
          blockBulkCopy,
          blockSaveShortcut,
          blockViewSource,
          allowDevtools,
          requiredHeaders: REQUIRED_SECURITY_HEADERS.slice()
        };
      }
    };
  }

  return { REQUIRED_SECURITY_HEADERS, isFileOrEditableTarget, checkFrameGuard, enable };
})();


/* =========================================================================
   STORM PRISM (5.0.0) - LAW 89 VOLUMETRIC ANIMATED ICON ENGINE (32+ ICONS)
   Unique per-instance gradient IDs (zero collisions), pure offline inline SVG,
   multi-layer 3D depth (plate + gradient body + shadow facet + specular rim +
   micro-details), contextual GPU-only hover animations via .storm-ico classes
   ========================================================================= */
const PROGRAM_ICON_CATALOG = [
  { key: "home",      label: "Главная",         program: "Рабочее пространство", anim: "hover-lift" },
  { key: "folder",    label: "Файлы",           program: "Проекты и папки",      anim: "flap" },
  { key: "layers",    label: "Слои",            program: "Потоки и слои",        anim: "hover-lift" },
  { key: "chart",     label: "Аналитика",       program: "Мониторинг и метрики", anim: "bars" },
  { key: "shield",    label: "Защита",          program: "Щит безопасности",     anim: "sheen" },
  { key: "settings",  label: "Настройки",       program: "Конфигурация",         anim: "spin" },
  { key: "search",    label: "Поиск",           program: "Глобальный поиск",     anim: "zoom" },
  { key: "play",      label: "Запуск",          program: "Плеер и запуск",       anim: "nudge" },
  { key: "cloud",     label: "Обновления",      program: "Облако и апдейтер",    anim: "dip" },
  { key: "cpu",       label: "Процессор",       program: "Системное ядро",       anim: "pulse" },
  { key: "lock",      label: "Сейф 2FA",        program: "Защита входа",         anim: "shackle" },
  { key: "palette",   label: "Оформление",      program: "13 тем и акцентов",    anim: "sheen" },
  { key: "torrent",   label: "Торрент",         program: "STORM TORRENT",        anim: "orbit" },
  { key: "reader",    label: "Читалка",         program: "STORM READER",         anim: "pages" },
  { key: "launcher",  label: "Лаунчер",         program: "STORM LAUNCHER",       anim: "rocket" },
  { key: "music",     label: "Музыка",          program: "STORM MUSIC PLAYER",   anim: "bars" },
  { key: "tags",      label: "Теги",            program: "STORM TAG EDITOR",     anim: "swing" },
  { key: "remote",    label: "Удаленный",       program: "STORM REMOTE CONTROL", anim: "pulse" },
  { key: "archive",   label: "Архиватор",       program: "STORM ARCHIVATOR",     anim: "flap" },
  { key: "installer", label: "Установщик",      program: "StormInstaller",       anim: "dip" },
  { key: "emulator",  label: "Эмулятор",        program: "STORM RETROARCH",      anim: "nudge" },
  { key: "vpn",       label: "VPN и сеть",      program: "STORM CONNECT",        anim: "orbit" },
  { key: "minerva",   label: "Минерва",         program: "STORM MINERVA",        anim: "sheen" },
  { key: "keys",      label: "Ключи",           program: "STORM KEYS",           anim: "nudge" },
  { key: "terminal",  label: "Терминал",        program: "STORM HEX EDITOR",     anim: "cursor" },
  { key: "database",  label: "База игр",        program: "STORM GAMES BASE",     anim: "pulse" },
  { key: "legal",     label: "Право",           program: "Лицензии и 152-ФЗ",    anim: "swing" },
  { key: "bell",      label: "Сигналы",         program: "Уведомления",          anim: "swing" },
  { key: "trash",     label: "Корзина",         program: "Очистка",              anim: "lid" },
  { key: "sync",      label: "Синхрон",         program: "Синхронизация",        anim: "orbit" },
  { key: "download",  label: "Скачать",         program: "Загрузка файлов",      anim: "dip" },
  { key: "sparkles",  label: "Оптимум",         program: "STORM OPTIMIZER",      anim: "twinkle" }
];

const StormPrismIcons = (function () {
  let _uidSeq = 0;
  function nextUid(prefix) {
    _uidSeq += 1;
    return (prefix || "mn") + "-" + _uidSeq;
  }

  function lg(id, c1, c2, x1, y1, x2, y2) {
    return `<linearGradient id="${id}" x1="${x1 || 0}" y1="${y1 || 0}" x2="${x2 !== undefined ? x2 : 1}" y2="${y2 !== undefined ? y2 : 1}"><stop offset="0%" stop-color="${c1}"/><stop offset="100%" stop-color="${c2}"/></linearGradient>`;
  }

  const MINIMAL_COLORS = {
    home: "#3b82f6", folder: "#f59e0b", layers: "#8b5cf6", chart: "#06b6d4",
    shield: "#10b981", settings: "#6366f1", search: "#0ea5e9", play: "#ec4899",
    cloud: "#0284c7", cpu: "#84cc16", lock: "#d97706", palette: "#f43f5e",
    torrent: "#06b6d4", reader: "#10b981", launcher: "#6366f1", music: "#ec4899",
    tags: "#f59e0b", remote: "#3b82f6", archive: "#d97706", installer: "#6366f1",
    emulator: "#8b5cf6", vpn: "#0ea5e9", minerva: "#7c3aed", keys: "#eab308",
    terminal: "#10b981", database: "#0284c7", legal: "#d97706", bell: "#f59e0b",
    trash: "#ef4444", sync: "#14b8a6", download: "#06b6d4", sparkles: "#ec4899"
  };

  const ENAMEL_PAL = {
    home:      { bg: "#2563eb", dark: "#1e40af", hi: "#93c5fd", a: "#fbbf24" },
    folder:    { bg: "#d97706", dark: "#92400e", hi: "#fde68a", a: "#38bdf8" },
    layers:    { bg: "#7c3aed", dark: "#4c1d95", hi: "#ddd6fe", a: "#34d399" },
    chart:     { bg: "#0891b2", dark: "#155e75", hi: "#a5f3fc", a: "#fbbf24" },
    shield:    { bg: "#059669", dark: "#065f46", hi: "#a7f3d0", a: "#fde047" },
    settings:  { bg: "#4f46e5", dark: "#312e81", hi: "#c7d2fe", a: "#fb923c" },
    search:    { bg: "#0284c7", dark: "#075985", hi: "#bae6fd", a: "#f472b6" },
    play:      { bg: "#db2777", dark: "#831843", hi: "#fbcfe8", a: "#fde047" },
    cloud:     { bg: "#0369a1", dark: "#0c4a6e", hi: "#7dd3fc", a: "#34d399" },
    cpu:       { bg: "#4d7c0f", dark: "#365314", hi: "#d9f99d", a: "#38bdf8" },
    lock:      { bg: "#b45309", dark: "#78350f", hi: "#fcd34d", a: "#60a5fa" },
    palette:   { bg: "#e11d48", dark: "#881337", hi: "#fecdd3", a: "#fde047" },
    torrent:   { bg: "#0e7490", dark: "#164e63", hi: "#67e8f9", a: "#34d399" },
    reader:    { bg: "#047857", dark: "#064e3b", hi: "#6ee7b7", a: "#fde047" },
    launcher:  { bg: "#4338ca", dark: "#312e81", hi: "#a5b4fc", a: "#fb923c" },
    music:     { bg: "#be185d", dark: "#831843", hi: "#f9a8d4", a: "#22d3ee" },
    tags:      { bg: "#c2410c", dark: "#7c2d12", hi: "#fdba74", a: "#fde047" },
    remote:    { bg: "#1d4ed8", dark: "#1e3a8a", hi: "#93c5fd", a: "#34d399" },
    archive:   { bg: "#b45309", dark: "#78350f", hi: "#fcd34d", a: "#e2e8f0" },
    installer: { bg: "#4f46e5", dark: "#312e81", hi: "#c7d2fe", a: "#34d399" },
    emulator:  { bg: "#6d28d9", dark: "#4c1d95", hi: "#c4b5fd", a: "#38bdf8" },
    vpn:       { bg: "#0284c7", dark: "#075985", hi: "#7dd3fc", a: "#34d399" },
    minerva:   { bg: "#6d28d9", dark: "#2e1065", hi: "#c4b5fd", a: "#fde047" },
    keys:      { bg: "#ca8a04", dark: "#713f12", hi: "#fef08a", a: "#38bdf8" },
    terminal:  { bg: "#047857", dark: "#022c22", hi: "#6ee7b7", a: "#fde047" },
    database:  { bg: "#1e40af", dark: "#172554", hi: "#93c5fd", a: "#34d399" },
    legal:     { bg: "#065f46", dark: "#022c22", hi: "#6ee7b7", a: "#fde047" },
    bell:      { bg: "#ea580c", dark: "#7c2d12", hi: "#fdba74", a: "#fef08a" },
    trash:     { bg: "#b91c1c", dark: "#7f1d1d", hi: "#fca5a5", a: "#e2e8f0" },
    sync:      { bg: "#0f766e", dark: "#134e4a", hi: "#5eead4", a: "#38bdf8" },
    download:  { bg: "#0891b2", dark: "#164e63", hi: "#67e8f9", a: "#34d399" },
    sparkles:  { bg: "#9333ea", dark: "#581c87", hi: "#d8b4fe", a: "#fde047" }
  };

  const ICON_PAL = {
    home:      ["#3b82f6", "#1d4ed8", "#fbbf24"],
    folder:    ["#fbbf24", "#b45309", "#38bdf8"],
    layers:    ["#a855f7", "#4f46e5", "#34d399"],
    chart:     ["#06b6d4", "#1d4ed8", "#fbbf24"],
    shield:    ["#10b981", "#047857", "#fde047"],
    settings:  ["#94a3b8", "#6366f1", "#fb7185"],
    search:    ["#38bdf8", "#0369a1", "#fde047"],
    play:      ["#ec4899", "#7e22ce", "#fde047"],
    cloud:     ["#38bdf8", "#0284c7", "#34d399"],
    cpu:       ["#84cc16", "#15803d", "#38bdf8"],
    lock:      ["#f59e0b", "#1e3a8a", "#fde047"],
    palette:   ["#f43f5e", "#7c3aed", "#fde047"],
    torrent:   ["#00d4ff", "#2563eb", "#10b981"],
    reader:    ["#10b981", "#0284c7", "#fbbf24"],
    launcher:  ["#38bdf8", "#6d28d9", "#f97316"],
    music:     ["#ec4899", "#9333ea", "#22d3ee"],
    tags:      ["#fbbf24", "#ea580c", "#fde047"],
    remote:    ["#38bdf8", "#1d4ed8", "#34d399"],
    archive:   ["#f59e0b", "#c2410c", "#fde047"],
    installer: ["#818cf8", "#4338ca", "#34d399"],
    emulator:  ["#a855f7", "#334155", "#38bdf8"],
    vpn:       ["#3b82f6", "#06b6d4", "#10b981"],
    minerva:   ["#8b5cf6", "#06b6d4", "#facc15"],
    keys:      ["#fde047", "#b45309", "#38bdf8"],
    terminal:  ["#10b981", "#0e7490", "#fde047"],
    database:  ["#38bdf8", "#1e40af", "#34d399"],
    legal:     ["#fbbf24", "#065f46", "#fde047"],
    bell:      ["#fbbf24", "#ea580c", "#ef4444"],
    trash:     ["#fb7185", "#475569", "#dc2626"],
    sync:      ["#34d399", "#0284c7", "#6366f1"],
    download:  ["#22d3ee", "#059669", "#38bdf8"],
    sparkles:  ["#f472b6", "#6366f1", "#fde047"]
  };

  /* 5 RESTORED STORM MONOLITH PACKS (studio_3d default; prism_* / sovereign_3d normalized to studio_3d) */
  const APPROVED_PACK_IDS = [
    "minimal",
    "studio_3d",
    "neo_enamel",
    "vector_ink",
    "duotone_pro"
  ];

  function normalizePackId(packId) {
    const raw = String(packId || "studio_3d");
    return APPROVED_PACK_IDS.indexOf(raw) >= 0 ? raw : "studio_3d";
  }

  function coreStudio3D(key) {
    const m = {
    home: `<g class="si-flap"><path d="M4.5 11.2 12 5l7.5 6.2V20a1.5 1.5 0 0 1-1.5 1.5H6A1.5 1.5 0 0 1 4.5 20v-8.8Z" fill="#2563eb"/><path d="M12 5l7.5 6.2V20a1.5 1.5 0 0 1-1.5 1.5H12V5Z" fill="#1d4ed8"/><path d="M16 4.5h2.6v4.4L16 6.8V4.5Z" fill="#f97316"/><path d="M2.2 11.4 12 3.2l9.8 8.2-1.5 1.8L12 6.3 3.7 13.2l-1.5-1.8Z" fill="#f59e0b"/><path d="M12 3.2l9.8 8.2-1.5 1.8L12 6.3V3.2Z" fill="#ea580c"/><path d="M9.3 14.5a2.7 2.7 0 0 1 5.4 0v7H9.3v-7Z" fill="#fbbf24"/><path d="M12 11.8a2.7 2.7 0 0 1 2.7 2.7v7H12v-9.7Z" fill="#d97706"/><circle cx="12" cy="9.4" r="1.7" fill="#bae6fd" stroke="#ffffff" stroke-width="0.9"/><circle cx="13.4" cy="17.6" r="0.7" fill="#ffffff"/></g>`,
    folder: `<g class="si-flap"><path d="M2.5 6.5A2 2 0 0 1 4.5 4.5h4.8l2.2 2.2h8a2 2 0 0 1 2 2v9.8a2 2 0 0 1-2 2h-15a2 2 0 0 1-2-2v-12Z" fill="#d97706"/><rect x="5" y="7.5" width="14" height="5.5" rx="1.2" fill="#f8fafc"/><path d="M7.2 9.2h6.8M7.2 11h4.6" stroke="#38bdf8" stroke-width="1.2" stroke-linecap="round"/><path d="M2.5 10.2h19v8.3a2 2 0 0 1-2 2h-15a2 2 0 0 1-2-2v-8.3Z" fill="#f59e0b"/><path d="M2.5 10.2h19v2.2h-19v-2.2Z" fill="#fde68a" fill-opacity="0.55"/><rect x="8.8" y="13.8" width="6.4" height="2.4" rx="1.2" fill="#2563eb"/><rect x="9.6" y="14.4" width="4.8" height="0.9" rx="0.45" fill="#93c5fd"/></g>`,
    layers: `<g class="si-flap"><path d="m12 13.8 9.2-4.6v2.2L12 16l-9.2-4.6V9.2l9.2 4.6Z" fill="#0d9488"/><path d="m12 17.8 9.2-4.6v2.2L12 20l-9.2-4.6v-2.2l9.2 4.6Z" fill="#10b981"/><path d="m12 10.4 9.2-4.5L12 1.8 2.8 5.9 12 10.4Z" fill="#8b5cf6"/><path d="m12 10.4 9.2-4.5L12 1.8v8.6Z" fill="#6d28d9"/><path d="m12 14.4 9.2-4.5-2.6-1.3L12 11.9 5.4 8.6 2.8 9.9 12 14.4Z" fill="#38bdf8"/><path d="m12 14.4 9.2-4.5-2.6-1.3L12 11.9v2.5Z" fill="#0284c7"/><path d="m7.2 5.9 4.8-2.2 4.8 2.2-4.8 2.2-4.8-2.2Z" fill="#ddd6fe" fill-opacity="0.55"/></g>`,
    chart: `<g class="si-sheen"><rect x="2.5" y="3.5" width="19" height="17" rx="3.2" fill="#1e293b"/><rect x="3.5" y="4.5" width="17" height="15" rx="2.4" fill="#0f172a"/><path d="M5 16.5h14M5 12h14M5 7.5h14" stroke="#334155" stroke-width="0.9"/><rect x="5.5" y="12.5" width="2.8" height="5.5" rx="0.9" fill="#38bdf8"/><rect x="9.6" y="9.2" width="2.8" height="8.8" rx="0.9" fill="#f59e0b"/><rect x="13.7" y="10.8" width="2.8" height="7.2" rx="0.9" fill="#a855f7"/><rect x="17.2" y="6.8" width="2.2" height="11.2" rx="0.9" fill="#10b981"/><path d="M5.5 11.8 10.4 7.8l4 2.4 4.2-4.2" stroke="#fb7185" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"/><circle cx="18.6" cy="6" r="1.8" fill="#fbbf24" stroke="#ffffff" stroke-width="0.9"/></g>`,
    shield: `<g class="si-sheen"><path d="M12 2.4 4.2 5.6v5.8c0 5.1 3.3 9.2 7.8 10.6 4.5-1.4 7.8-5.5 7.8-10.6V5.6L12 2.4Z" fill="#059669"/><path d="M12 2.4v19.6c4.5-1.4 7.8-5.5 7.8-10.6V5.6L12 2.4Z" fill="#047857"/><path d="M12 4.1 5.8 6.6v4.6c0 4 2.5 7.3 6.2 8.6 3.7-1.3 6.2-4.6 6.2-8.6V6.6L12 4.1Z" fill="#10b981"/><path d="M12 4.1v15.7c3.7-1.3 6.2-4.6 6.2-8.6V6.6L12 4.1Z" fill="#0d9488"/><path d="M12 2.4 4.2 5.6v1.6L12 4.1l7.8 3.1V5.6L12 2.4Z" fill="#fbbf24"/><path d="m8.4 12.1 2.5 2.5 5-5.2" stroke="#ffffff" stroke-width="2.4" stroke-linecap="round" stroke-linejoin="round"/></g>`,
    settings: `<g class="si-spin"><path d="M10.2 2.5h3.6l.6 2.5a7.2 7.2 0 0 1 1.8.8l2.2-1.3 2.5 2.5-1.3 2.2c.3.6.6 1.2.8 1.8l2.5.6v3.6l-2.5.6a7.2 7.2 0 0 1-.8 1.8l1.3 2.2-2.5 2.5-2.2-1.3a7.2 7.2 0 0 1-1.8.8l-.6 2.5h-3.6l-.6-2.5a7.2 7.2 0 0 1-1.8-.8l-2.2 1.3-2.5-2.5 1.3-2.2a7.2 7.2 0 0 1-.8-1.8l-2.5-.6v-3.6l2.5-.6a7.2 7.2 0 0 1 .8-1.8L3.1 7l2.5-2.5 2.2 1.3a7.2 7.2 0 0 1 1.8-.8l.6-2.5Z" fill="#4f46e5"/><circle cx="12" cy="12" r="5.6" fill="#818cf8"/><circle cx="12" cy="12" r="3.8" fill="#f59e0b"/><circle cx="12" cy="12" r="2.1" fill="#ffffff"/><circle cx="12" cy="12" r="1" fill="#ef4444"/></g>`,
    search: `<g class="si-zoom"><path d="m14.8 14.8 6.4 6.4-2.2 2.2-6.4-6.4 2.2-2.2Z" fill="#ea580c"/><path d="m16.6 16.6 4.6 4.6-1.1 1.1-4.6-4.6 1.1-1.1Z" fill="#fbbf24"/><circle cx="10.4" cy="10.4" r="7.4" fill="#2563eb"/><circle cx="10.4" cy="10.4" r="5.4" fill="#38bdf8"/><circle cx="10.4" cy="10.4" r="4.2" fill="#e0f2fe"/><path d="M7.6 8.2a3.6 3.6 0 0 1 4.6-1.1" stroke="#ffffff" stroke-width="1.6" stroke-linecap="round"/></g>`,
    play: `<g class="si-nudge"><rect x="2.5" y="3.5" width="19" height="17" rx="4.5" fill="#db2777"/><path d="M12 3.5h5A4.5 4.5 0 0 1 21.5 8v8a4.5 4.5 0 0 1-4.5 4.5h-5v-17Z" fill="#be185d"/><path d="M4.5 7.5A2.5 2.5 0 0 1 7 5h10a2.5 2.5 0 0 1 2.5 2.5v2H4.5v-2Z" fill="#fbcfe8" fill-opacity="0.32"/><path d="M9.4 7.8 17.2 12 9.4 16.2V7.8Z" fill="#fde047"/><path d="M9.4 7.8 17.2 12H9.4V7.8Z" fill="#ffffff" fill-opacity="0.72"/></g>`,
    cloud: `<g class="si-dip"><path d="M6.8 17.5H5.8a4.3 4.3 0 0 1-.4-8.6 5.8 5.8 0 0 1 11.4-1.2 4 4 0 0 1 1.8 7.8H17" fill="#0284c7"/><path d="M6.8 16.3H6a3.6 3.6 0 0 1-.3-7.2 5 5 0 0 1 9.9-1 3.3 3.3 0 0 1 1.5 6.4" fill="#38bdf8"/><circle cx="12" cy="16.2" r="5" fill="#10b981" stroke="#ffffff" stroke-width="1.1"/><path d="M12 13.4v5.2m0 0-2.1-2.1M12 18.6l2.1-2.1" stroke="#ffffff" stroke-width="1.9" stroke-linecap="round" stroke-linejoin="round"/></g>`,
    cpu: `<g class="si-pulse"><path d="M8.5 2.5v3.2M12 2.5v3.2M15.5 2.5v3.2M8.5 18.3v3.2M12 18.3v3.2M15.5 18.3v3.2M2.5 8.5h3.2M2.5 12h3.2M2.5 15.5h3.2M18.3 8.5h3.2M18.3 12h3.2M18.3 15.5h3.2" stroke="#f59e0b" stroke-width="1.8" stroke-linecap="round"/><rect x="5.4" y="5.4" width="13.2" height="13.2" rx="2.6" fill="#1e293b" stroke="#38bdf8" stroke-width="1.3"/><rect x="7.8" y="7.8" width="8.4" height="8.4" rx="1.6" fill="#84cc16"/><rect x="9.6" y="9.6" width="4.8" height="4.8" rx="0.9" fill="#0ea5e9"/><circle cx="12" cy="12" r="1.2" fill="#fde047"/></g>`,
    lock: `<g class="si-shackle"><path d="M7.8 10.5V7.8a4.2 4.2 0 1 1 8.4 0v2.7" stroke="#fbbf24" stroke-width="2.6" stroke-linecap="round"/><rect x="4.5" y="10" width="15" height="11.2" rx="2.8" fill="#2563eb"/><path d="M12 10h4.7a2.8 2.8 0 0 1 2.8 2.8v5.6a2.8 2.8 0 0 1-2.8 2.8H12V10Z" fill="#1d4ed8"/><rect x="4.5" y="10" width="15" height="2.4" rx="1.2" fill="#93c5fd" fill-opacity="0.45"/><circle cx="12" cy="14.8" r="1.8" fill="#fde047"/><path d="M12 16v2.4" stroke="#fde047" stroke-width="1.8" stroke-linecap="round"/></g>`,
    palette: `<g class="si-sheen"><path d="M12 2.8a9.2 9.2 0 1 0 0 18.4h1.6a2.2 2.2 0 0 0 0-4.4h-.8a1.7 1.7 0 0 1 0-3.4h2.5a5.8 5.8 0 0 0 5.9-5.8A4.8 4.8 0 0 0 12 2.8Z" fill="#f59e0b"/><path d="M12 2.8a9.2 9.2 0 0 0-8.6 6h17.5a5.4 5.4 0 0 0-8.9-6Z" fill="#fde68a" fill-opacity="0.42"/><circle cx="7.6" cy="11.2" r="1.8" fill="#ef4444" stroke="#ffffff" stroke-width="0.7"/><circle cx="10.4" cy="7.2" r="1.8" fill="#3b82f6" stroke="#ffffff" stroke-width="0.7"/><circle cx="15.2" cy="7.6" r="1.8" fill="#10b981" stroke="#ffffff" stroke-width="0.7"/><circle cx="8.2" cy="15.6" r="1.6" fill="#a855f7" stroke="#ffffff" stroke-width="0.7"/></g>`
    };
    return m[key] || "";
  }

  function coreNeoEnamel(key, pal) {
    const m = {
    home: `<path d="M6 12.2 12 7l6 5.2v6.3h-4.2v-4h-3.6v4H6v-6.3Z" fill="#ffffff"/><path d="M5 12.2 12 6.2l7 6" stroke="${pal.a}" stroke-width="1.9" stroke-linecap="round" stroke-linejoin="round"/>`,
    folder: `<path d="M5.5 8.5A1.5 1.5 0 0 1 7 7h3.5l1.5 1.6H17a1.5 1.5 0 0 1 1.5 1.5v6.4A1.5 1.5 0 0 1 17 18H7a1.5 1.5 0 0 1-1.5-1.5v-8Z" fill="#ffffff"/><rect x="8" y="12.2" width="8" height="2" rx="1" fill="${pal.a}"/>`,
    layers: `<path d="m12 6.2 6.8 3.4L12 13 5.2 9.6 12 6.2Z" fill="#ffffff"/><path d="m5.6 12.8 6.4 3.2 6.4-3.2M5.6 15.8 12 19l6.4-3.2" stroke="${pal.a}" stroke-width="1.9" stroke-linecap="round" stroke-linejoin="round"/>`,
    chart: `<rect x="6" y="12.8" width="2.6" height="5.2" rx="0.9" fill="#ffffff"/><rect x="10.7" y="9.2" width="2.6" height="8.8" rx="0.9" fill="${pal.a}"/><rect x="15.4" y="6.8" width="2.6" height="11.2" rx="0.9" fill="#ffffff"/>`,
    shield: `<path d="M12 5.6 6.8 7.8v4.2c0 3.4 2.2 6.1 5.2 7.1 3-1 5.2-3.7 5.2-7.1V7.8L12 5.6Z" fill="#ffffff"/><path d="m9.4 12.1 1.8 1.8 3.6-3.7" stroke="${pal.dark}" stroke-width="2.1" stroke-linecap="round" stroke-linejoin="round"/>`,
    settings: `<circle cx="12" cy="12" r="4.8" stroke="#ffffff" stroke-width="2.4" stroke-dasharray="3.2 2"/><circle cx="12" cy="12" r="2.2" fill="${pal.a}"/>`,
    search: `<circle cx="10.8" cy="10.8" r="4.6" fill="#ffffff" fill-opacity="0.25" stroke="#ffffff" stroke-width="2.1"/><path d="m14.5 14.5 3.6 3.6" stroke="${pal.a}" stroke-width="2.4" stroke-linecap="round"/>`,
    play: `<path d="M9 7.2 17.5 12 9 16.8V7.2Z" fill="#ffffff"/><circle cx="16.5" cy="7.2" r="1.4" fill="${pal.a}"/>`,
    cloud: `<path d="M8 15.5H7.2a3 3 0 0 1-.3-6 4.2 4.2 0 0 1 8.2-.9 2.9 2.9 0 0 1 1.3 5.6" fill="#ffffff"/><path d="M12 11.8v6m0 0-2-2m2 2 2-2" stroke="${pal.a}" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/>`,
    cpu: `<rect x="7.5" y="7.5" width="9" height="9" rx="1.8" fill="#ffffff"/><rect x="10" y="10" width="4" height="4" rx="0.8" fill="${pal.a}"/><path d="M10 5v2.2M14 5v2.2M10 16.8V19M14 16.8V19M5 10h2.2M5 14h2.2M16.8 10H19M16.8 14H19" stroke="#ffffff" stroke-width="1.6" stroke-linecap="round"/>`,
    lock: `<path d="M9 11V8.8a3 3 0 1 1 6 0V11" stroke="${pal.a}" stroke-width="2.1" stroke-linecap="round"/><rect x="6.8" y="10.8" width="10.4" height="7.6" rx="2" fill="#ffffff"/><circle cx="12" cy="14.5" r="1.3" fill="${pal.dark}"/>`,
    palette: `<path d="M12 6a6 6 0 1 0 0 12h1a1.5 1.5 0 0 0 0-3h-.5a1.2 1.2 0 0 1 0-2.4H14a4 4 0 0 0 4-4A3.4 3.4 0 0 0 12 6Z" fill="#ffffff"/><circle cx="9.2" cy="11.2" r="1.1" fill="${pal.bg}"/><circle cx="11.4" cy="8.6" r="1.1" fill="${pal.a}"/><circle cx="14.5" cy="9.2" r="1.1" fill="#10b981"/>`
    };
    return m[key] || "";
  }

  function coreVectorInk(key) {
    const ink = "#0f172a";
    const m = {
    home: `<path d="M4.5 11 12 4.5 19.5 11v9.5h-15V11Z" fill="#60a5fa" stroke="${ink}" stroke-width="1.5" stroke-linejoin="round"/><path d="M2.5 11.5 12 3.2l9.5 8.3" stroke="#f97316" stroke-width="2.6" stroke-linecap="round" stroke-linejoin="round"/><path d="M2.5 11.5 12 3.2l9.5 8.3" stroke="${ink}" stroke-width="1.2" stroke-linecap="round" stroke-linejoin="round"/><rect x="9.5" y="13.5" width="5" height="7" rx="1" fill="#fbbf24" stroke="${ink}" stroke-width="1.4"/><circle cx="12" cy="9.5" r="1.8" fill="#fef08a" stroke="${ink}" stroke-width="1.2"/>`,
    folder: `<path d="M3 6.5A1.5 1.5 0 0 1 4.5 5H9l2 2h8.5A1.5 1.5 0 0 1 21 8.5v10a1.5 1.5 0 0 1-1.5 1.5h-15A1.5 1.5 0 0 1 3 18.5v-12Z" fill="#fbbf24" stroke="${ink}" stroke-width="1.5" stroke-linejoin="round"/><rect x="6" y="7.8" width="12" height="4.2" rx="1" fill="#ffffff" stroke="${ink}" stroke-width="1.2"/><path d="M3 10.5h18v8a1.5 1.5 0 0 1-1.5 1.5h-15A1.5 1.5 0 0 1 3 18.5v-8Z" fill="#fb923c" stroke="${ink}" stroke-width="1.5" stroke-linejoin="round"/><circle cx="8" cy="15" r="1.4" fill="#38bdf8" stroke="${ink}" stroke-width="1.1"/><path d="M11.5 15h6" stroke="#ffffff" stroke-width="1.6" stroke-linecap="round"/>`,
    layers: `<path d="m12 14.5 9-4.5-9-4.5-9 4.5 9 4.5Z" fill="#34d399" stroke="${ink}" stroke-width="1.4" stroke-linejoin="round"/><path d="m12 19 9-4.5-9-4.5-9 4.5 9 4.5Z" fill="#38bdf8" stroke="${ink}" stroke-width="1.4" stroke-linejoin="round"/><path d="m12 11 9-4.5L12 2 3 6.5 12 11Z" fill="#c084fc" stroke="${ink}" stroke-width="1.5" stroke-linejoin="round"/><circle cx="12" cy="6.5" r="1.5" fill="#fde047" stroke="${ink}" stroke-width="1"/>`,
    chart: `<rect x="3" y="4" width="18" height="16" rx="2.6" fill="#f8fafc" stroke="${ink}" stroke-width="1.5"/><rect x="5.5" y="12.5" width="3" height="5.5" fill="#38bdf8" stroke="${ink}" stroke-width="1.2"/><rect x="10.5" y="9" width="3" height="9" fill="#fbbf24" stroke="${ink}" stroke-width="1.2"/><rect x="15.5" y="6.5" width="3" height="11.5" fill="#34d399" stroke="${ink}" stroke-width="1.2"/><path d="M5.5 10.5 11.5 6.5l5.5 2" stroke="#f43f5e" stroke-width="1.8" stroke-linecap="round"/>`,
    shield: `<path d="M12 2.8 4.5 6v5.5c0 4.8 3.2 8.7 7.5 10 4.3-1.3 7.5-5.2 7.5-10V6L12 2.8Z" fill="#34d399" stroke="${ink}" stroke-width="1.5" stroke-linejoin="round"/><path d="M12 2.8v18.7c4.3-1.3 7.5-5.2 7.5-10V6L12 2.8Z" fill="#10b981" stroke="${ink}" stroke-width="1.2" stroke-linejoin="round"/><path d="m8.5 12 2.4 2.4 4.8-5" stroke="#fde047" stroke-width="2.4" stroke-linecap="round" stroke-linejoin="round"/>`,
    settings: `<circle cx="12" cy="12" r="8.2" fill="#818cf8" stroke="${ink}" stroke-width="1.5"/><circle cx="12" cy="12" r="4.6" fill="#fbbf24" stroke="${ink}" stroke-width="1.4"/><circle cx="12" cy="12" r="1.8" fill="#ffffff" stroke="${ink}" stroke-width="1.2"/><circle cx="12" cy="5.5" r="1.2" fill="#34d399"/><circle cx="18.5" cy="12" r="1.2" fill="#f43f5e"/><circle cx="12" cy="18.5" r="1.2" fill="#38bdf8"/><circle cx="5.5" cy="12" r="1.2" fill="#fde047"/>`,
    search: `<path d="m15 15 5.8 5.8-2 2-5.8-5.8 2-2Z" fill="#fb923c" stroke="${ink}" stroke-width="1.4" stroke-linejoin="round"/><circle cx="10.5" cy="10.5" r="7" fill="#38bdf8" stroke="${ink}" stroke-width="1.5"/><circle cx="10.5" cy="10.5" r="4.5" fill="#e0f2fe" stroke="${ink}" stroke-width="1.2"/><circle cx="8.8" cy="8.8" r="1.2" fill="#ffffff"/>`,
    play: `<circle cx="12" cy="12" r="9" fill="#f472b6" stroke="${ink}" stroke-width="1.5"/><path d="M9.5 7.5 17 12l-7.5 4.5v-9Z" fill="#fde047" stroke="${ink}" stroke-width="1.4" stroke-linejoin="round"/>`,
    cloud: `<path d="M6.8 16.5H5.8a4 4 0 0 1-.4-8 5.4 5.4 0 0 1 10.6-1.1 3.7 3.7 0 0 1 1.7 7.1H17" fill="#38bdf8" stroke="${ink}" stroke-width="1.5" stroke-linejoin="round"/><circle cx="12" cy="16.2" r="4.5" fill="#34d399" stroke="${ink}" stroke-width="1.4"/><path d="M12 13.8v4.6m0 0-1.9-1.9M12 18.4l1.9-1.9" stroke="${ink}" stroke-width="1.7" stroke-linecap="round" stroke-linejoin="round"/>`,
    cpu: `<path d="M9 2.5v3M15 2.5v3M9 18.5v3M15 18.5v3M2.5 9h3M2.5 15h3M18.5 9h3M18.5 15h3" stroke="#f59e0b" stroke-width="2" stroke-linecap="round"/><rect x="5.5" y="5.5" width="13" height="13" rx="2.2" fill="#a3e635" stroke="${ink}" stroke-width="1.5"/><rect x="8.8" y="8.8" width="6.4" height="6.4" rx="1" fill="#38bdf8" stroke="${ink}" stroke-width="1.3"/><circle cx="12" cy="12" r="1.3" fill="#fde047"/>`,
    lock: `<path d="M8 10.5V7.8a4 4 0 1 1 8 0v2.7" stroke="#f59e0b" stroke-width="2.4" stroke-linecap="round"/><rect x="4.5" y="10" width="15" height="11" rx="2.5" fill="#fbbf24" stroke="${ink}" stroke-width="1.5"/><rect x="7" y="12.5" width="10" height="6" rx="1.2" fill="#38bdf8" stroke="${ink}" stroke-width="1.2"/><circle cx="12" cy="15.5" r="1.4" fill="${ink}"/>`,
    palette: `<path d="M12 3a9 9 0 1 0 0 18h1.5a2.1 2.1 0 0 0 0-4.2h-.7a1.6 1.6 0 0 1 0-3.2H15a5.6 5.6 0 0 0 5.6-5.6A4.5 4.5 0 0 0 12 3Z" fill="#fde68a" stroke="${ink}" stroke-width="1.5" stroke-linejoin="round"/><circle cx="7.8" cy="11" r="1.7" fill="#ef4444" stroke="${ink}" stroke-width="1.1"/><circle cx="10.8" cy="7.2" r="1.7" fill="#3b82f6" stroke="${ink}" stroke-width="1.1"/><circle cx="15.2" cy="7.8" r="1.7" fill="#10b981" stroke="${ink}" stroke-width="1.1"/><circle cx="8.5" cy="15.4" r="1.5" fill="#a855f7" stroke="${ink}" stroke-width="1.1"/>`
    };
    return m[key] || "";
  }

  function progMinimal(key, col) {
    const m = {
    home: `<path d="M4 11 12 4.5 20 11v8.5h-5.5v-5h-5v5H4V11Z" fill="${col}"/>`,
    folder: `<path d="M3.5 7A1.5 1.5 0 0 1 5 5.5h4.5l2 2H19A1.5 1.5 0 0 1 20.5 9v9A1.5 1.5 0 0 1 19 19.5H5A1.5 1.5 0 0 1 3.5 18V7Z" fill="${col}"/>`,
    layers: `<path d="m12 3.5 9 4.8-9 4.8-9-4.8 9-4.8Z" fill="${col}"/><path d="m3 12.6 9 4.8 9-4.8M3 16.4l9 4.8 9-4.8" stroke="${col}" stroke-width="2" stroke-linecap="round"/>`,
    chart: `<rect x="3" y="4.5" width="18" height="15" rx="3" fill="${col}"/><path d="M6.5 14h2.5l2-5 2.5 7 1.8-3.6H17.5" stroke="#ffffff" stroke-width="1.9" stroke-linecap="round" stroke-linejoin="round"/>`,
    shield: `<path d="M12 3 5 6v5.5c0 4.6 3 8.2 7 9.5 4-1.3 7-4.9 7-9.5V6l-7-3Z" fill="${col}"/><path d="m9 12 2.2 2.2 4.2-4.4" stroke="#ffffff" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/>`,
    settings: `<path d="M4 7.5h16M4 12h16M4 16.5h16" stroke="${col}" stroke-width="2.1" stroke-linecap="round"/><circle cx="9" cy="7.5" r="2.4" fill="${col}"/><circle cx="15.5" cy="12" r="2.4" fill="${col}"/><circle cx="10.5" cy="16.5" r="2.4" fill="${col}"/>`,
    search: `<circle cx="10.5" cy="10.5" r="6.5" fill="${col}"/><path d="m15.5 15.5 4.5 4.5" stroke="${col}" stroke-width="2.2" stroke-linecap="round"/>`,
    play: `<path d="M7 5.2 19 12 7 18.8V5.2Z" fill="${col}"/>`,
    cloud: `<path d="M7 16.5H6a4 4 0 0 1-.4-8 5.4 5.4 0 0 1 10.6-1.1A3.7 3.7 0 0 1 17.5 16H16" fill="${col}"/><path d="M12 11v8.5m0 0-3-3m3 3 3-3" stroke="${col}" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"/>`,
    cpu: `<rect x="6" y="6" width="12" height="12" rx="2.4" fill="${col}"/><rect x="9.5" y="9.5" width="5" height="5" rx="1" fill="#ffffff"/>`,
    lock: `<path d="M8 10.5V7.8a4 4 0 1 1 8 0v2.7" stroke="${col}" stroke-width="2.2" stroke-linecap="round"/><rect x="5" y="10" width="14" height="10.5" rx="2.5" fill="${col}"/>`,
    palette: `<path d="M12 3.5a8.5 8.5 0 1 0 0 17h1.4a2.1 2.1 0 0 0 0-4.2h-.7a1.6 1.6 0 0 1 0-3.2H15a5.5 5.5 0 0 0 5.5-5.5A4.1 4.1 0 0 0 12 3.5Z" fill="${col}"/>`,
    torrent: `<path d="M12 4a8 8 0 1 1-6.9 4" stroke="${col}" stroke-width="2.2" stroke-linecap="round"/><path d="M5 4.8v3.6h3.6" stroke="${col}" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/><path d="M12 7.5v7.5m0 0-3-3m3 3 3-3" stroke="${col}" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"/>`,
    reader: `<path d="M4 7c2.8-1 5.6-.6 8 .8v11c-2.4-1.4-5.2-1.8-8-.8V7Zm16 0c-2.8-1-5.6-.6-8 .8v11c2.4-1.4 5.2-1.8 8-.8V7Z" fill="${col}"/>`,
    launcher: `<path d="M15 4c3 0 5 1 5 5-1.5 3-4 5.5-7 7L8 11c1.5-3 4-5.5 7-7Z" fill="${col}"/><path d="M7.5 16.5c-2 .4-2.8 1.4-3 3.2 1.8-.2 2.8-1 3.2-3l-.2-.2Z" fill="${col}"/>`,
    music: `<path d="M5 13.5V11a7 7 0 0 1 14 0v2.5" stroke="${col}" stroke-width="2.2" stroke-linecap="round"/><rect x="4" y="12.5" width="3.5" height="6.5" rx="1.4" fill="${col}"/><rect x="16.5" y="12.5" width="3.5" height="6.5" rx="1.4" fill="${col}"/><rect x="9.5" y="12" width="1.8" height="6" rx="0.9" fill="${col}"/><rect x="12.7" y="10" width="1.8" height="8" rx="0.9" fill="${col}"/>`,
    tags: `<path d="M4.5 11.4 11.4 4.5H19v7.6l-6.9 6.9a1.5 1.5 0 0 1-2.1 0l-5.5-5.5a1.5 1.5 0 0 1 0-2.1Z" fill="${col}"/><circle cx="15.3" cy="8.7" r="1.5" fill="#ffffff"/>`,
    remote: `<rect x="3.5" y="5.5" width="13.5" height="9.5" rx="1.8" fill="${col}"/><rect x="14.2" y="10" width="6.2" height="9" rx="1.2" fill="${col}" stroke="#0f172a" stroke-width="1"/>`,
    archive: `<rect x="4" y="8.5" width="16" height="11" rx="2" fill="${col}"/><rect x="3" y="4.5" width="18" height="4" rx="1.2" fill="${col}"/><rect x="10.5" y="5" width="3" height="14" fill="#ffffff" fill-opacity="0.6"/>`,
    installer: `<path d="M12 3.5 19.5 7.8v8.4L12 20.5 4.5 16.2V7.8L12 3.5Z" fill="${col}"/><path d="M12 8.2v6.6m0 0-2.6-2.6m2.6 2.6 2.6-2.6" stroke="#ffffff" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/>`,
    emulator: `<rect x="3" y="7.5" width="18" height="10" rx="4.5" fill="${col}"/><path d="M7.8 10.6v3.8M5.9 12.5h3.8" stroke="#ffffff" stroke-width="1.8" stroke-linecap="round"/><circle cx="15.4" cy="11.2" r="1" fill="#ffffff"/><circle cx="17.2" cy="13.6" r="1" fill="#ffffff"/>`,
    vpn: `<circle cx="12" cy="12" r="7.5" fill="${col}"/><path d="M5 12h14M12 4.5c2.2 2 2.2 13 0 15M12 4.5c-2.2 2-2.2 13 0 15" stroke="#ffffff" stroke-width="1.4"/>`,
    minerva: `<path d="M12 3.2 4.8 6.2v5.4c0 4.6 3.1 8.3 7.2 9.6 4.1-1.3 7.2-5 7.2-9.6V6.2L12 3.2Z" fill="${col}"/><path d="M13 6.8 8.6 13h3.2l-1 4.6L15.4 11h-3.2l.8-4.2Z" fill="#ffffff"/>`,
    keys: `<circle cx="8" cy="12" r="4" fill="${col}"/><circle cx="8" cy="12" r="1.4" fill="#ffffff"/><path d="M12 12h8.2M16.5 12v3M19 12v2.2" stroke="${col}" stroke-width="2.2" stroke-linecap="round"/>`,
    terminal: `<rect x="3" y="4.8" width="18" height="14.4" rx="2.4" fill="${col}"/><path d="m7 9.4 3 2.6-3 2.6M12.2 14.6h4.8" stroke="#ffffff" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/>`,
    database: `<ellipse cx="12" cy="7" rx="7" ry="2.8" fill="${col}"/><path d="M5 7v10c0 1.6 3.1 2.8 7 2.8s7-1.2 7-2.8V7" fill="${col}"/><path d="M5 12c0 1.6 3.1 2.8 7 2.8s7-1.2 7-2.8" stroke="#ffffff" stroke-width="1.3"/>`,
    legal: `<path d="M12 4.5v14.2M8 19h8M5.2 8h13.6" stroke="${col}" stroke-width="2" stroke-linecap="round"/><path d="M6 8 4 13h4L6 8Zm12 0-2 5h4l-2-5Z" fill="${col}"/>`,
    bell: `<path d="M12 4a5 5 0 0 0-5 5v3.6L5 15.8h14l-2-3.2V9a5 5 0 0 0-5-5Z" fill="${col}"/><circle cx="12" cy="18.2" r="1.9" fill="${col}"/>`,
    trash: `<path d="M5.5 7h13M9.2 7V5h5.6v2" stroke="${col}" stroke-width="2" stroke-linecap="round"/><path d="M7 8.4h10l-.9 10.8a1.5 1.5 0 0 1-1.5 1.3H9.4a1.5 1.5 0 0 1-1.5-1.3L7 8.4Z" fill="${col}"/>`,
    sync: `<path d="M6.8 9.6A5.6 5.6 0 0 1 16.8 9M14 9h3V6M17.2 14.4A5.6 5.6 0 0 1 7.2 15M10 15H7v3" stroke="${col}" stroke-width="2.1" stroke-linecap="round" stroke-linejoin="round"/>`,
    download: `<path d="M12 4.5v10m0 0-3.6-3.6M12 14.5l3.6-3.6" stroke="${col}" stroke-width="2.3" stroke-linecap="round" stroke-linejoin="round"/><path d="M5 16.8v2a1.4 1.4 0 0 0 1.4 1.4h11.2a1.4 1.4 0 0 0 1.4-1.4v-2" stroke="${col}" stroke-width="2" stroke-linecap="round"/>`,
    sparkles: `<path d="M12 3.8 13.8 9 19 10.8 13.8 12.6 12 17.8 10.2 12.6 5 10.8 10.2 9 12 3.8Z" fill="${col}"/><path d="M18.2 14.5l.8 2 2 .8-2 .8-.8 2-.8-2-2-.8 2-.8.8-2Z" fill="${col}"/>`,
    };
    return m[key] || m.home;
  }

  function progDuotone(key, col, acc) {
    const m = {
    home: `<path d="M4 10.5 12 4l8 6.5V19.5H4v-9Z" fill="${acc}" fill-opacity="0.22" stroke="${col}" stroke-width="1.75" stroke-linejoin="round"/><path d="M9.5 19.5v-5.5h5v5.5" stroke="${acc}" stroke-width="1.75" stroke-linecap="round"/>`,
    folder: `<path d="M3.5 6.5h6l2 2h9v11h-17v-13Z" fill="${acc}" fill-opacity="0.22" stroke="${col}" stroke-width="1.75" stroke-linejoin="round"/>`,
    layers: `<path d="M12 4 3.5 8.5 12 13l8.5-4.5L12 4Z" fill="${acc}" fill-opacity="0.22" stroke="${col}" stroke-width="1.75" stroke-linejoin="round"/><path d="M3.5 13 12 17.5 20.5 13M3.5 17 12 21.5 20.5 17" stroke="${acc}" stroke-width="1.75" stroke-linecap="round"/>`,
    chart: `<path d="M4 19.5h16M6.5 16v-4M12 16V7.5M17.5 16v-7" stroke="${col}" stroke-width="1.75" stroke-linecap="round"/><circle cx="12" cy="7.5" r="1.6" fill="${acc}"/>`,
    shield: `<path d="M12 3.5 5 6.2v5.3c0 4.4 2.9 8 7 9.3 4.1-1.3 7-4.9 7-9.3V6.2L12 3.5Z" fill="${acc}" fill-opacity="0.22" stroke="${col}" stroke-width="1.75" stroke-linejoin="round"/><path d="m9.2 12 2 2 3.8-4" stroke="${acc}" stroke-width="1.8" stroke-linecap="round"/>`,
    settings: `<circle cx="12" cy="12" r="3" fill="${acc}" fill-opacity="0.22" stroke="${acc}" stroke-width="1.75"/><path d="M12 3.5v2.2M12 18.3v2.2M3.5 12h2.2M18.3 12h2.2M6 6l1.6 1.6M16.4 16.4 18 18M18 6l-1.6 1.6M7.6 16.4 6 18" stroke="${col}" stroke-width="1.75" stroke-linecap="round"/>`,
    search: `<circle cx="10.8" cy="10.8" r="6.5" fill="${acc}" fill-opacity="0.22" stroke="${col}" stroke-width="1.75"/><path d="m15.8 15.8 4.4 4.4" stroke="${acc}" stroke-width="1.8" stroke-linecap="round"/>`,
    play: `<path d="M7 5.5 18.5 12 7 18.5v-13Z" fill="${acc}" fill-opacity="0.22" stroke="${col}" stroke-width="1.75" stroke-linejoin="round"/>`,
    cloud: `<path d="M7 16.5H6a4 4 0 0 1-.4-8 5.4 5.4 0 0 1 10.6-1.1 3.7 3.7 0 0 1 1.7 7.1" fill="${acc}" fill-opacity="0.22" stroke="${col}" stroke-width="1.75" stroke-linecap="round"/><path d="M12 11.5v7.5m0 0-2.5-2.5M12 19l2.5-2.5" stroke="${acc}" stroke-width="1.8" stroke-linecap="round"/>`,
    cpu: `<rect x="6" y="6" width="12" height="12" rx="2" fill="${acc}" fill-opacity="0.22" stroke="${col}" stroke-width="1.75"/><rect x="9.5" y="9.5" width="5" height="5" fill="${acc}"/>`,
    lock: `<path d="M8 10.5V7.8a4 4 0 1 1 8 0v2.7" stroke="${acc}" stroke-width="1.75"/><rect x="5" y="10.5" width="14" height="10" rx="2" fill="${acc}" fill-opacity="0.22" stroke="${col}" stroke-width="1.75"/>`,
    palette: `<path d="M12 3.5a8.5 8.5 0 1 0 0 17h1.4a2.1 2.1 0 0 0 0-4.2h-.7a1.6 1.6 0 0 1 0-3.2H15a5.5 5.5 0 0 0 5.5-5.5A4.1 4.1 0 0 0 12 3.5Z" fill="${acc}" fill-opacity="0.22" stroke="${col}" stroke-width="1.75"/>`,
    torrent: `<path d="M12 4a8 8 0 1 1-6.9 4" stroke="${col}" stroke-width="1.75" stroke-linecap="round"/><path d="M5 4.8v3.6h3.6" stroke="${acc}" stroke-width="1.75" stroke-linecap="round" stroke-linejoin="round"/><path d="M12 7.5v7.5m0 0-3-3m3 3 3-3" stroke="${acc}" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"/>`,
    reader: `<path d="M4 7c2.8-1 5.6-.6 8 .8v11c-2.4-1.4-5.2-1.8-8-.8V7Zm16 0c-2.8-1-5.6-.6-8 .8v11c2.4-1.4 5.2-1.8 8-.8V7Z" fill="${acc}" fill-opacity="0.22" stroke="${col}" stroke-width="1.75" stroke-linejoin="round"/>`,
    launcher: `<path d="M15 4c3 0 5 1 5 5-1.5 3-4 5.5-7 7L8 11c1.5-3 4-5.5 7-7Z" fill="${acc}" fill-opacity="0.22" stroke="${col}" stroke-width="1.75" stroke-linejoin="round"/><path d="M7.5 16.5c-2 .4-2.8 1.4-3 3.2 1.8-.2 2.8-1 3.2-3" stroke="${acc}" stroke-width="1.75" stroke-linecap="round"/>`,
    music: `<path d="M5 13.5V11a7 7 0 0 1 14 0v2.5" stroke="${col}" stroke-width="1.75" stroke-linecap="round"/><rect x="4" y="12.5" width="3.5" height="6.5" rx="1.4" fill="${acc}" fill-opacity="0.22" stroke="${col}" stroke-width="1.75"/><rect x="16.5" y="12.5" width="3.5" height="6.5" rx="1.4" fill="${acc}" fill-opacity="0.22" stroke="${col}" stroke-width="1.75"/><path d="M10.4 13v5M13.6 10.5v7.5" stroke="${acc}" stroke-width="1.8" stroke-linecap="round"/>`,
    tags: `<path d="M4.5 11.4 11.4 4.5H19v7.6l-6.9 6.9a1.5 1.5 0 0 1-2.1 0l-5.5-5.5a1.5 1.5 0 0 1 0-2.1Z" fill="${acc}" fill-opacity="0.22" stroke="${col}" stroke-width="1.75" stroke-linejoin="round"/><circle cx="15.3" cy="8.7" r="1.4" fill="${acc}"/>`,
    remote: `<rect x="3.5" y="5.5" width="13.5" height="9.5" rx="1.8" fill="${acc}" fill-opacity="0.22" stroke="${col}" stroke-width="1.75"/><rect x="14.2" y="10" width="6.2" height="9" rx="1.2" fill="${acc}" fill-opacity="0.22" stroke="${acc}" stroke-width="1.75"/>`,
    archive: `<rect x="4" y="8.5" width="16" height="11" rx="2" fill="${acc}" fill-opacity="0.22" stroke="${col}" stroke-width="1.75"/><rect x="3" y="4.5" width="18" height="4" rx="1.2" fill="${acc}" fill-opacity="0.22" stroke="${col}" stroke-width="1.75"/><path d="M12 5v14" stroke="${acc}" stroke-width="1.8"/>`,
    installer: `<path d="M12 3.5 19.5 7.8v8.4L12 20.5 4.5 16.2V7.8L12 3.5Z" fill="${acc}" fill-opacity="0.22" stroke="${col}" stroke-width="1.75" stroke-linejoin="round"/><path d="M12 8.2v6.6m0 0-2.6-2.6m2.6 2.6 2.6-2.6" stroke="${acc}" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"/>`,
    emulator: `<rect x="3" y="7.5" width="18" height="10" rx="4.5" fill="${acc}" fill-opacity="0.22" stroke="${col}" stroke-width="1.75"/><path d="M7.8 10.6v3.8M5.9 12.5h3.8" stroke="${col}" stroke-width="1.75" stroke-linecap="round"/><circle cx="15.4" cy="11.2" r="1.1" fill="${acc}"/><circle cx="17.2" cy="13.6" r="1.1" fill="${acc}"/>`,
    vpn: `<circle cx="12" cy="12" r="7.5" fill="${acc}" fill-opacity="0.22" stroke="${col}" stroke-width="1.75"/><path d="M5 12h14M12 4.5c2.2 2 2.2 13 0 15M12 4.5c-2.2 2-2.2 13 0 15" stroke="${acc}" stroke-width="1.5"/>`,
    minerva: `<path d="M12 3.2 4.8 6.2v5.4c0 4.6 3.1 8.3 7.2 9.6 4.1-1.3 7.2-5 7.2-9.6V6.2L12 3.2Z" fill="${acc}" fill-opacity="0.22" stroke="${col}" stroke-width="1.75" stroke-linejoin="round"/><path d="M13 6.8 8.6 13h3.2l-1 4.6L15.4 11h-3.2l.8-4.2Z" stroke="${acc}" stroke-width="1.6" stroke-linejoin="round"/>`,
    keys: `<circle cx="8" cy="12" r="4" fill="${acc}" fill-opacity="0.22" stroke="${col}" stroke-width="1.75"/><path d="M12 12h8.2M16.5 12v3M19 12v2.2" stroke="${acc}" stroke-width="1.8" stroke-linecap="round"/>`,
    terminal: `<rect x="3" y="4.8" width="18" height="14.4" rx="2.4" fill="${acc}" fill-opacity="0.22" stroke="${col}" stroke-width="1.75"/><path d="m7 9.4 3 2.6-3 2.6" stroke="${col}" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"/><path d="M12.2 14.6h4.8" stroke="${acc}" stroke-width="1.8" stroke-linecap="round"/>`,
    database: `<ellipse cx="12" cy="7" rx="7" ry="2.8" fill="${acc}" fill-opacity="0.22" stroke="${col}" stroke-width="1.75"/><path d="M5 7v10c0 1.6 3.1 2.8 7 2.8s7-1.2 7-2.8V7" stroke="${col}" stroke-width="1.75"/><path d="M5 12c0 1.6 3.1 2.8 7 2.8s7-1.2 7-2.8" stroke="${acc}" stroke-width="1.75"/>`,
    legal: `<path d="M12 4.5v14.2M8 19h8M5.2 8h13.6" stroke="${col}" stroke-width="1.75" stroke-linecap="round"/><path d="M6 8 4 13h4L6 8Zm12 0-2 5h4l-2-5Z" fill="${acc}" fill-opacity="0.22" stroke="${acc}" stroke-width="1.5" stroke-linejoin="round"/>`,
    bell: `<path d="M12 4a5 5 0 0 0-5 5v3.6L5 15.8h14l-2-3.2V9a5 5 0 0 0-5-5Z" fill="${acc}" fill-opacity="0.22" stroke="${col}" stroke-width="1.75" stroke-linejoin="round"/><circle cx="12" cy="18.2" r="1.6" fill="${acc}"/>`,
    trash: `<path d="M5.5 7h13M9.2 7V5h5.6v2" stroke="${acc}" stroke-width="1.75" stroke-linecap="round"/><path d="M7 8.4h10l-.9 10.8a1.5 1.5 0 0 1-1.5 1.3H9.4a1.5 1.5 0 0 1-1.5-1.3L7 8.4Z" fill="${acc}" fill-opacity="0.22" stroke="${col}" stroke-width="1.75"/>`,
    sync: `<path d="M6.8 9.6A5.6 5.6 0 0 1 16.8 9M14 9h3V6" stroke="${col}" stroke-width="1.75" stroke-linecap="round" stroke-linejoin="round"/><path d="M17.2 14.4A5.6 5.6 0 0 1 7.2 15M10 15H7v3" stroke="${acc}" stroke-width="1.75" stroke-linecap="round" stroke-linejoin="round"/>`,
    download: `<path d="M12 4.5v10m0 0-3.6-3.6M12 14.5l3.6-3.6" stroke="${acc}" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"/><path d="M5 16.8v2a1.4 1.4 0 0 0 1.4 1.4h11.2a1.4 1.4 0 0 0 1.4-1.4v-2" stroke="${col}" stroke-width="1.75" stroke-linecap="round"/>`,
    sparkles: `<path d="M12 3.8 13.8 9 19 10.8 13.8 12.6 12 17.8 10.2 12.6 5 10.8 10.2 9 12 3.8Z" fill="${acc}" fill-opacity="0.22" stroke="${col}" stroke-width="1.75" stroke-linejoin="round"/><path d="M18.2 14.5l.8 2 2 .8-2 .8-.8 2-.8-2-2-.8 2-.8.8-2Z" fill="${acc}"/>`,
    };
    return m[key] || m.home;
  }

  function renderPackShell(pack, p, key, c1, c2, c3, glyphInner, extraDefs, onAccent) {
    const defs = extraDefs ? `<defs>${extraDefs}</defs>` : "";
    if (pack === "minimal") {
      const col = onAccent ? "currentColor" : (MINIMAL_COLORS[key] || c1 || "#3b82f6");
      return progMinimal(key, col);
    }
    if (pack === "duotone_pro") {
      const col = "currentColor";
      const acc = onAccent ? "currentColor" : "var(--t-accent, " + (c1 || "#8b5cf6") + ")";
      return progDuotone(key, col, acc);
    }
    if (pack === "neo_enamel") {
      const pal = ENAMEL_PAL[key] || ENAMEL_PAL.home;
      const coreEnamel = coreNeoEnamel(key, pal);
      const inner = coreEnamel
        ? coreEnamel
        : `<g transform="translate(12,12) scale(0.76) translate(-12,-12)">${glyphInner}</g>`;
      return (
        `${defs}` +
        `<rect x="1.5" y="1.5" width="21" height="21" rx="6" fill="${pal.bg}"/>` +
        `<path d="M1.5 15.5h21v1a6 6 0 0 1-6 6h-9a6 6 0 0 1-6-6v-1Z" fill="${pal.dark}" fill-opacity="0.45"/>` +
        `<path d="M3 7a4.5 4.5 0 0 1 4.5-4.5h9A4.5 4.5 0 0 1 21 7v4.2C17.5 12.6 6.5 12.6 3 11.2V7Z" fill="#ffffff" fill-opacity="0.24" class="si-sheen"/>` +
        `<rect x="2" y="2" width="20" height="20" rx="5.6" stroke="${pal.hi}" stroke-opacity="0.58" stroke-width="1"/>` +
        inner
      );
    }
    if (pack === "vector_ink") {
      const coreVec = coreVectorInk(key);
      if (coreVec) return `<g class="si-sheen">${coreVec}</g>`;
      return (
        `${defs}` +
        `<circle cx="12" cy="12" r="9.4" fill="${c1}" fill-opacity="0.18" stroke="#0f172a" stroke-width="1.35"/>` +
        `<g transform="translate(12,12) scale(0.92) translate(-12,-12)" stroke="#0f172a" stroke-width="0.35" stroke-linejoin="round">${glyphInner}</g>`
      );
    }
    // Default: studio_3d (STORM MONOLITH full-color volumetric vector, unboxed)
    const core3d = coreStudio3D(key);
    if (core3d) return core3d;
    return `${defs}${glyphInner}`;
  }

  function buildVolumetric(key, uid, packId, onAccent) {
    const pk = normalizePackId(packId);
    const p = "sg-" + pk + "-" + key + "-" + uid;
    const pal = ICON_PAL[key] || ICON_PAL.home;
    switch (key) {
      case "home": return renderPackShell(pk, p, "home", pal[0], pal[1], pal[2], "", "", onAccent);
      case "folder": return renderPackShell(pk, p, "folder", pal[0], pal[1], pal[2], "", "", onAccent);
      case "layers": return renderPackShell(pk, p, "layers", pal[0], pal[1], pal[2], "", "", onAccent);
      case "chart": return renderPackShell(pk, p, "chart", pal[0], pal[1], pal[2], "", "", onAccent);
      case "shield": return renderPackShell(pk, p, "shield", pal[0], pal[1], pal[2], "", "", onAccent);
      case "settings": return renderPackShell(pk, p, "settings", pal[0], pal[1], pal[2], "", "", onAccent);
      case "search": return renderPackShell(pk, p, "search", pal[0], pal[1], pal[2], "", "", onAccent);
      case "play": return renderPackShell(pk, p, "play", pal[0], pal[1], pal[2], "", "", onAccent);
      case "cloud": return renderPackShell(pk, p, "cloud", pal[0], pal[1], pal[2], "", "", onAccent);
      case "cpu": return renderPackShell(pk, p, "cpu", pal[0], pal[1], pal[2], "", "", onAccent);
      case "lock": return renderPackShell(pk, p, "lock", pal[0], pal[1], pal[2], "", "", onAccent);
      case "palette": return renderPackShell(pk, p, "palette", pal[0], pal[1], pal[2], "", "", onAccent);
      case "torrent": return renderPackShell(pk, p, "torrent", pal[0], pal[1], pal[2], `<g class="si-orbit"><path d="M12 4.2a7.8 7.8 0 1 1-6.8 4" stroke="url(#${p}r)" stroke-width="2.2" stroke-linecap="round"/><path d="M5.2 4.8v3.6h3.6" stroke="#22d3ee" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"/></g><g class="si-dip"><path d="M12 7.2v7.6m0 0-3-3m3 3 3-3" stroke="url(#${p}a)" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"/></g>`, `${lg(p+"b","#1e1b4b","#090d16")}${lg(p+"r","#22d3ee","#8b5cf6")}${lg(p+"a","#34d399","#059669")}`, onAccent);
      case "reader": return renderPackShell(pk, p, "reader", pal[0], pal[1], pal[2], `<g class="si-pages"><path d="M4.2 7.4C6.8 6.4 9.6 6.8 12 8.2V18.8C9.6 17.4 6.8 17 4.2 18V7.4Z" fill="url(#${p}p)" stroke="url(#${p}c)" stroke-width="0.9"/><path d="M19.8 7.4c-2.6-1-5.4-.6-7.8.8v10.6c2.4-1.4 5.2-1.8 7.8-.8V7.4Z" fill="#f1f5f9" stroke="url(#${p}c)" stroke-width="0.9"/><path d="M12 8.2v10.6" stroke="#f59e0b" stroke-width="1.4"/><path d="M6.4 10.6h3.8M6.4 13.2h3.4M13.8 10.6h3.8M13.8 13.2h3.2" stroke="#0284c7" stroke-width="1" stroke-linecap="round"/></g>`, `${lg(p+"b","#064e3b","#0f172a")}${lg(p+"c","#34d399","#0284c7")}${lg(p+"p","#ffffff","#dbeafe")}`, onAccent);
      case "launcher": return renderPackShell(pk, p, "launcher", pal[0], pal[1], pal[2], `<g class="si-rocket"><path d="M14.8 4.4c2.8-.2 4.8.6 4.8 4.8-1.4 2.8-3.8 5.2-6.6 6.6L8.2 11c1.4-2.8 3.8-5.2 6.6-6.6Z" fill="url(#${p}r)" stroke="#2563eb" stroke-width="0.7"/><circle cx="14.2" cy="9.8" r="1.7" fill="#6366f1" stroke="#ffffff" stroke-width="0.7"/><path d="M8.2 11 5.2 11.4l2.4 2.4L8.2 11Zm4.8 4.8-.4 3-2.4-2.4 2.8-.6Z" fill="#f97316"/><path d="M7.6 16.4c-1.8.4-2.6 1.4-2.8 3.2 1.8-.2 2.8-1 3.2-2.8l-.4-.4Z" fill="url(#${p}f)"/></g>`, `${lg(p+"b","#172554","#1e1b4b")}${lg(p+"r","#e0f2fe","#38bdf8")}${lg(p+"f","#fde047","#ef4444")}`, onAccent);
      case "music": return renderPackShell(pk, p, "music", pal[0], pal[1], pal[2], `<path d="M5.4 13.4V11a6.6 6.6 0 0 1 13.2 0v2.4" stroke="url(#${p}h)" stroke-width="2" stroke-linecap="round"/><rect x="4.4" y="12.6" width="3.2" height="6.2" rx="1.2" fill="#ec4899"/><rect x="16.4" y="12.6" width="3.2" height="6.2" rx="1.2" fill="#8b5cf6"/><rect class="si-bar-1" x="9.2" y="12.8" width="1.6" height="5.4" rx="0.8" fill="url(#${p}e)"/><rect class="si-bar-2" x="11.2" y="10.2" width="1.6" height="8" rx="0.8" fill="#38bdf8"/><rect class="si-bar-3" x="13.2" y="12" width="1.6" height="6.2" rx="0.8" fill="#34d399"/>`, `${lg(p+"b","#500724","#1e1b4b")}${lg(p+"h","#f472b6","#7c3aed")}${lg(p+"e","#fde047","#fb923c")}`, onAccent);
      case "tags": return renderPackShell(pk, p, "tags", pal[0], pal[1], pal[2], `<g class="si-swing"><path d="M4.8 11.4 11.6 4.6h6.8v6.8l-6.8 6.8a1.4 1.4 0 0 1-2 0l-4.8-4.8a1.4 1.4 0 0 1 0-2Z" fill="url(#${p}t)" stroke="#fff7ed" stroke-width="0.7"/><circle cx="15.2" cy="8.6" r="1.6" fill="#1e1b4b"/><path d="M8.6 12.2 12 15.6" stroke="#7c2d12" stroke-width="1.3" stroke-linecap="round"/></g>`, `${lg(p+"b","#451a03","#3b0764")}${lg(p+"t","#fde047","#ea580c")}`, onAccent);
      case "remote": return renderPackShell(pk, p, "remote", pal[0], pal[1], pal[2], `<rect x="4.2" y="5.8" width="12.6" height="9" rx="1.6" fill="#1e293b" stroke="url(#${p}s)" stroke-width="1.2"/><rect x="5.6" y="7.2" width="9.8" height="6.2" rx="0.9" fill="url(#${p}s)" fill-opacity="0.35"/><path d="M8.4 17.6h4.2" stroke="#94a3b8" stroke-width="1.6" stroke-linecap="round"/><g class="si-pulse"><rect x="14.4" y="10.4" width="5.4" height="8.4" rx="1.1" fill="#0f172a" stroke="url(#${p}w)" stroke-width="1.1"/><circle cx="17.1" cy="17.1" r="0.6" fill="#34d399"/></g>`, `${lg(p+"b","#0f172a","#082f49")}${lg(p+"s","#38bdf8","#2563eb")}${lg(p+"w","#34d399","#06b6d4")}`, onAccent);
      case "archive": return renderPackShell(pk, p, "archive", pal[0], pal[1], pal[2], `<rect x="4.8" y="8.2" width="14.4" height="11" rx="1.8" fill="url(#${p}c)"/><g class="si-flap"><rect x="3.8" y="5.2" width="16.4" height="4" rx="1.2" fill="#fde68a"/></g><rect x="10.4" y="5.2" width="3.2" height="14" fill="url(#${p}z)"/><rect x="11" y="11" width="2" height="3.2" rx="0.6" fill="#1e293b"/>`, `${lg(p+"b","#422006","#0f172a")}${lg(p+"c","#f59e0b","#b45309")}${lg(p+"z","#e2e8f0","#94a3b8")}`, onAccent);
      case "installer": return renderPackShell(pk, p, "installer", pal[0], pal[1], pal[2], `<path d="M12 4 19 8v8l-7 4-7-4V8l7-4Z" fill="url(#${p}c)"/><path d="M12 4 19 8l-7 4-7-4 7-4Z" fill="#c7d2fe" fill-opacity="0.55"/><g class="si-dip"><path d="M12 8.2v6.6m0 0-2.6-2.6m2.6 2.6 2.6-2.6" stroke="url(#${p}a)" stroke-width="2.1" stroke-linecap="round" stroke-linejoin="round"/></g>`, `${lg(p+"b","#1e1b4b","#0a091c")}${lg(p+"c","#818cf8","#4f46e5")}${lg(p+"a","#34d399","#059669")}`, onAccent);
      case "emulator": return renderPackShell(pk, p, "emulator", pal[0], pal[1], pal[2], `<g class="si-nudge"><rect x="3.4" y="8" width="17.2" height="9.2" rx="4.2" fill="url(#${p}g)" stroke="#a78bfa" stroke-width="0.9"/><path d="M7.8 10.6v4M5.8 12.6h4" stroke="#f8fafc" stroke-width="1.6" stroke-linecap="round"/><circle cx="15.2" cy="11.4" r="1" fill="#ef4444"/><circle cx="17.2" cy="12.6" r="1" fill="#38bdf8"/><circle cx="15.2" cy="13.8" r="1" fill="#10b981"/><circle cx="13.2" cy="12.6" r="1" fill="#fbbf24"/></g>`, `${lg(p+"b","#2e1065","#0f172a")}${lg(p+"g","#475569","#1e293b")}`, onAccent);
      case "vpn": return renderPackShell(pk, p, "vpn", pal[0], pal[1], pal[2], `<circle cx="12" cy="12" r="5.6" fill="url(#${p}g)"/><path d="M7 12h10M12 6.4c1.8 1.6 1.8 9.6 0 11.2M12 6.4c-1.8 1.6-1.8 9.6 0 11.2" stroke="#e0f2fe" stroke-width="0.9"/><g class="si-orbit"><ellipse cx="12" cy="12" rx="8.4" ry="3.2" transform="rotate(-24 12 12)" stroke="url(#${p}r)" stroke-width="1.4"/></g>`, `${lg(p+"b","#082f49","#1e1b4b")}${lg(p+"g","#38bdf8","#1d4ed8")}${lg(p+"r","#34d399","#10b981")}`, onAccent);
      case "minerva": return renderPackShell(pk, p, "minerva", pal[0], pal[1], pal[2], `<path d="M12 3.8 5.2 6.6v5c0 4.4 2.9 7.9 6.8 9.2 3.9-1.3 6.8-4.8 6.8-9.2v-5L12 3.8Z" fill="#0f172a" stroke="url(#${p}s)" stroke-width="1.5"/><path class="si-sheen" d="M13 6.8 8.6 13h3.2l-1 4.8L15.4 11h-3.2l.8-4.2Z" fill="url(#${p}z)"/>`, `${lg(p+"b","#1e1b4b","#0c0a24")}${lg(p+"s","#a855f7","#06b6d4")}${lg(p+"z","#38bdf8","#34d399")}`, onAccent);
      case "keys": return renderPackShell(pk, p, "keys", pal[0], pal[1], pal[2], `<g class="si-nudge"><circle cx="8.4" cy="12" r="3.6" stroke="url(#${p}k)" stroke-width="2"/><circle cx="8.4" cy="12" r="1.2" fill="#38bdf8"/><path d="M12 12h7.6M16.2 12v2.8M18.6 12v2" stroke="url(#${p}k)" stroke-width="2" stroke-linecap="round"/></g>`, `${lg(p+"b","#451a03","#0f172a")}${lg(p+"k","#fde047","#d97706")}`, onAccent);
      case "terminal": return renderPackShell(pk, p, "terminal", pal[0], pal[1], pal[2], `<rect x="3.8" y="5.4" width="16.4" height="13.2" rx="1.8" fill="#020617" stroke="#475569" stroke-width="1"/><path d="m7.2 9.4 3 2.6-3 2.6" stroke="url(#${p}t)" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/><rect class="si-cursor" x="11.8" y="13.8" width="5" height="1.8" rx="0.6" fill="#34d399"/>`, `${lg(p+"b","#020617","#0f172a")}${lg(p+"t","#34d399","#06b6d4")}`, onAccent);
      case "database": return renderPackShell(pk, p, "database", pal[0], pal[1], pal[2], `<path d="M5.4 7.4v9.2c0 1.6 3 2.8 6.6 2.8s6.6-1.2 6.6-2.8V7.4" fill="url(#${p}d)"/><ellipse cx="12" cy="7.4" rx="6.6" ry="2.6" fill="#bae6fd"/><path d="M5.4 12c0 1.6 3 2.8 6.6 2.8s6.6-1.2 6.6-2.8" stroke="#e0f2fe" stroke-width="0.9"/><g class="si-pulse"><circle cx="15.8" cy="10.4" r="0.9" fill="#34d399"/><circle cx="15.8" cy="15" r="0.9" fill="#fde047"/></g>`, `${lg(p+"b","#0c4a6e","#0f172a")}${lg(p+"d","#38bdf8","#1d4ed8")}`, onAccent);
      case "legal": return renderPackShell(pk, p, "legal", pal[0], pal[1], pal[2], `<path d="M12 5v13.2M8.4 18.6h7.2" stroke="url(#${p}g)" stroke-width="1.8" stroke-linecap="round"/><g class="si-swing"><path d="M5.8 7.8h12.4" stroke="url(#${p}g)" stroke-width="1.5" stroke-linecap="round"/><path d="M6.4 7.8 4.4 12.6h4L6.4 7.8Zm11.2 0-2 4.8h4l-2-4.8Z" fill="#fde68a" fill-opacity="0.82"/></g>`, `${lg(p+"b","#064e3b","#1e1b4b")}${lg(p+"g","#fde047","#b45309")}`, onAccent);
      case "bell": return renderPackShell(pk, p, "bell", pal[0], pal[1], pal[2], `<g class="si-swing"><path d="M12 4.6a4.8 4.8 0 0 0-4.8 4.8v3.4L5.6 15.6h12.8l-1.6-2.8V9.4A4.8 4.8 0 0 0 12 4.6Z" fill="url(#${p}g)"/><circle cx="12" cy="17.8" r="1.7" fill="#fef08a"/><circle cx="16.8" cy="6.6" r="2.2" fill="#ef4444" stroke="#ffffff" stroke-width="0.7"/></g>`, `${lg(p+"b","#451a03","#1e1b4b")}${lg(p+"g","#fde047","#ea580c")}`, onAccent);
      case "trash": return renderPackShell(pk, p, "trash", pal[0], pal[1], pal[2], `<g class="si-lid"><path d="M5.8 7.2h12.4M9.4 7.2V5.4h5.2v1.8" stroke="url(#${p}l)" stroke-width="1.8" stroke-linecap="round"/></g><path d="M7.2 8.4h9.6l-.8 10.6a1.4 1.4 0 0 1-1.4 1.3H9.4A1.4 1.4 0 0 1 8 19L7.2 8.4Z" fill="url(#${p}c)"/><path d="M10.2 11v6.2M13.8 11v6.2" stroke="#0f172a" stroke-opacity="0.55" stroke-width="1.3" stroke-linecap="round"/>`, `${lg(p+"b","#3b0764","#0f172a")}${lg(p+"c","#94a3b8","#475569")}${lg(p+"l","#fb7185","#dc2626")}`, onAccent);
      case "sync": return renderPackShell(pk, p, "sync", pal[0], pal[1], pal[2], `<g class="si-orbit"><path d="M6.4 11A5.8 5.8 0 0 1 16.8 7.8" stroke="url(#${p}1)" stroke-width="2.2" stroke-linecap="round"/><path d="M14.4 7.8h2.9V4.9" stroke="#34d399" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"/><path d="M17.6 13A5.8 5.8 0 0 1 7.2 16.2" stroke="url(#${p}2)" stroke-width="2.2" stroke-linecap="round"/><path d="M9.6 16.2H6.7v2.9" stroke="#38bdf8" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"/></g>`, `${lg(p+"b","#064e3b","#082f49")}${lg(p+"1","#34d399","#06b6d4")}${lg(p+"2","#38bdf8","#6366f1")}`, onAccent);
      case "download": return renderPackShell(pk, p, "download", pal[0], pal[1], pal[2], `<g class="si-dip"><path d="M12 5.2v9m0 0-3.4-3.4M12 14.2l3.4-3.4" stroke="url(#${p}a)" stroke-width="2.3" stroke-linecap="round" stroke-linejoin="round"/></g><path d="M5.6 16.4v1.8a1.4 1.4 0 0 0 1.4 1.4h10a1.4 1.4 0 0 0 1.4-1.4v-1.8" stroke="#e0f2fe" stroke-width="1.8" stroke-linecap="round"/>`, `${lg(p+"b","#082f49","#064e3b")}${lg(p+"a","#34d399","#22d3ee")}`, onAccent);
      case "sparkles": return renderPackShell(pk, p, "sparkles", pal[0], pal[1], pal[2], `<g class="si-twinkle"><path d="M12 4.2l1.6 4.8L18.4 10.6l-4.8 1.6L12 17l-1.6-4.8-4.8-1.6 4.8-1.6L12 4.2Z" fill="url(#${p}s)"/><path d="M17.8 14.2l.8 2 2 .8-2 .8-.8 2-.8-2-2-.8 2-.8.8-2Z" fill="url(#${p}c)"/></g>`, `${lg(p+"b","#3b0764","#1e1b4b")}${lg(p+"s","#fde047","#f472b6")}${lg(p+"c","#38bdf8","#818cf8")}`, onAccent);
      default: return buildVolumetric("home", uid, pk, onAccent);
    }
  }

  function render(key, size = 20, packId = "studio_3d", onAccent = false) {
    const pk = normalizePackId(packId);
    const k = PROGRAM_ICON_CATALOG.some(function (x) { return x.key === key; }) ? key : "home";
    const uid = nextUid(pk);
    return `<svg class="storm-ico si-pack-${pk}" data-storm-icon="${k}" data-storm-pack="${pk}" width="${size}" height="${size}" viewBox="0 0 24 24" fill="none" style="flex-shrink:0;display:inline-block" aria-hidden="true">${buildVolumetric(k, uid, pk, !!onAccent)}</svg>`;
  }

  function getProgramIconKey(appName) {
    const s = String(appName || "").toLowerCase();
    if (s.includes("torrent")) return "torrent";
    if (s.includes("reader") || s.includes("book")) return "reader";
    if (s.includes("launcher")) return "launcher";
    if (s.includes("music") || s.includes("audio") || s.includes("yandex")) return "music";
    if (s.includes("tag")) return "tags";
    if (s.includes("remote")) return "remote";
    if (s.includes("archiv") || s.includes("7z") || s.includes("zip")) return "archive";
    if (s.includes("install")) return "installer";
    if (s.includes("retro") || s.includes("emu") || s.includes("switch") || s.includes("ps4")) return "emulator";
    if (s.includes("connect") || s.includes("vpn") || s.includes("limits")) return "vpn";
    if (s.includes("minerva")) return "minerva";
    if (s.includes("key")) return "keys";
    if (s.includes("hex") || s.includes("term") || s.includes("cmd")) return "terminal";
    if (s.includes("base") || s.includes("db")) return "database";
    if (s.includes("optim")) return "sparkles";
    return "shield";
  }

  return { CATALOG: PROGRAM_ICON_CATALOG, APPROVED_PACKS: APPROVED_PACK_IDS, normalizePackId: normalizePackId, render: render, getProgramIconKey: getProgramIconKey, nextUid: nextUid };
})();

/* =========================================================================
   LAW 87 (DEF-041): StormSafeHtml (Trusted Types + Sanitizer), Integrity,
   DLP Watermark, Clipboard Guard (30s wipe), Session Lock, Checksum, Edge
   ========================================================================= */
const StormSafeHtml = (function () {
  let _policy = null;
  function getPolicy() {
    if (_policy) return _policy;
    if (typeof window !== "undefined" && window.trustedTypes && typeof window.trustedTypes.createPolicy === "function") {
      try {
        _policy = window.trustedTypes.createPolicy("storm-prism-safe", {
          createHTML: function (raw) { return sanitize(raw); }
        });
      } catch (err) {
        if (typeof console !== "undefined" && console.debug) console.debug("[StormSafeHtml:policy]", err);
        _policy = { createHTML: sanitize };
      }
    } else {
      _policy = { createHTML: sanitize };
    }
    return _policy;
  }
  function sanitize(raw) {
    return String(raw == null ? "" : raw)
      .replace(/<script\b[^>]*>[\s\S]*?<\/script>/gi, "")
      .replace(/\son[a-z]+\s*=\s*("[^"]*"|'[^']*'|[^\s>]+)/gi, "")
      .replace(/javascript\s*:/gi, "");
  }
  function setSafeHtml(el, html) {
    if (!el) return;
    const pol = getPolicy();
    const cleaned = pol.createHTML(html);
    el.innerHTML = cleaned;
  }
  function escapeText(text) {
    return String(text == null ? "" : text)
      .replace(/&/g, "&amp;")
      .replace(/</g, "&lt;")
      .replace(/>/g, "&gt;")
      .replace(/"/g, "&quot;")
      .replace(/'/g, "&#39;");
  }
  return { sanitize: sanitize, setSafeHtml: setSafeHtml, escapeText: escapeText, policyName: "storm-prism-safe" };
})();

const StormIntegrityGuard = (function () {
  async function sha256Hex(data) {
    const buf = typeof data === "string" ? new TextEncoder().encode(data) : data;
    if (typeof crypto !== "undefined" && crypto.subtle && crypto.subtle.digest) {
      const hash = await crypto.subtle.digest("SHA-256", buf);
      return Array.from(new Uint8Array(hash)).map(function (b) { return b.toString(16).padStart(2, "0"); }).join("");
    }
    let h = 2166136261;
    const view = new Uint8Array(buf);
    for (let i = 0; i < view.length; i += 1) {
      h ^= view[i];
      h = Math.imul(h, 16777619);
    }
    return (h >>> 0).toString(16).padStart(8, "0").repeat(8);
  }
  async function verifyText(text, expectedHex) {
    const actual = await sha256Hex(text);
    return { ok: actual.toLowerCase() === String(expectedHex || "").toLowerCase(), actual: actual };
  }
  return { sha256Hex: sha256Hex, verifyText: verifyText };
})();

const StormDlpWatermark = (function () {
  let _el = null;
  function enable(label) {
    disable();
    if (typeof document === "undefined") return null;
    _el = document.createElement("div");
    _el.className = "storm-dlp-watermark";
    _el.setAttribute("aria-hidden", "true");
    _el.setAttribute("data-dlp-watermark", "1");
    const stamp = String(label || ("STORM TEAM - " + new Date().toISOString().slice(0, 16)));
    for (let i = 0; i < 9; i += 1) {
      const sp = document.createElement("span");
      sp.textContent = stamp;
      _el.appendChild(sp);
    }
    document.body.appendChild(_el);
    return _el;
  }
  function disable() {
    if (_el && _el.parentNode) _el.parentNode.removeChild(_el);
    _el = null;
  }
  function isEnabled() { return !!_el; }
  return { enable: enable, disable: disable, isEnabled: isEnabled };
})();

const StormClipboardGuard = (function () {
  let _timer = null;
  async function copySecret(secret, ttlMs) {
    const wait = Number(ttlMs) > 0 ? Number(ttlMs) : 30000;
    try {
      if (navigator.clipboard && navigator.clipboard.writeText) {
        await navigator.clipboard.writeText(String(secret || ""));
      }
    } catch (err) {
      if (typeof console !== "undefined" && console.debug) console.debug("[StormClipboardGuard:write]", err);
    }
    if (_timer) clearTimeout(_timer);
    _timer = setTimeout(function () {
      try {
        if (navigator.clipboard && navigator.clipboard.writeText) {
          navigator.clipboard.writeText("").catch(function (err2) {
            if (typeof console !== "undefined" && console.debug) console.debug("[StormClipboardGuard:wipe]", err2);
          });
        }
      } catch (err) {
        if (typeof console !== "undefined" && console.debug) console.debug("[StormClipboardGuard:timer]", err);
      }
      _timer = null;
    }, wait);
    return { scheduledWipeMs: wait };
  }
  function cancel() { if (_timer) clearTimeout(_timer); _timer = null; }
  return { copySecret: copySecret, cancel: cancel, DEFAULT_TTL_MS: 30000 };
})();

const StormSessionLock = (function () {
  let _overlay = null;
  function lock(opts) {
    const o = opts || {};
    if (typeof document === "undefined") return null;
    if (!_overlay) {
      _overlay = document.createElement("div");
      _overlay.className = "storm-session-lock";
      _overlay.setAttribute("role", "dialog");
      _overlay.setAttribute("aria-modal", "true");
      _overlay.setAttribute("aria-label", "Сеанс заблокирован");
      const box = document.createElement("div");
      box.className = "storm-dialog-box";
      const h = document.createElement("h3");
      h.style.margin = "0 0 8px 0";
      h.textContent = o.title || "Сеанс защищен (STORM Session Lock)";
      const p = document.createElement("p");
      p.style.margin = "0 0 12px 0";
      p.style.fontSize = "12.5px";
      p.textContent = o.message || "Нажмите разблокировать для продолжения работы. Загрузка файлов в фоне не прерывается.";
      const btn = document.createElement("button");
      btn.type = "button";
      btn.className = "st-btn st-btn-primary";
      btn.textContent = "Разблокировать";
      btn.addEventListener("click", unlock);
      box.appendChild(h);
      box.appendChild(p);
      box.appendChild(btn);
      _overlay.appendChild(box);
      document.body.appendChild(_overlay);
    }
    _overlay.hidden = false;
    return _overlay;
  }
  function unlock() { if (_overlay) _overlay.hidden = true; }
  function isLocked() { return !!(_overlay && !_overlay.hidden); }
  return { lock: lock, unlock: unlock, isLocked: isLocked };
})();

const StormChecksumBadge = (function () {
  function render(hex, algo) {
    const clean = String(hex || "").slice(0, 16).toUpperCase();
    const wrap = document.createElement("span");
    wrap.className = "storm-checksum-badge";
    wrap.setAttribute("data-allow-copy", "1");
    wrap.textContent = (algo || "SHA-256") + ": " + (clean || "PENDING");
    return wrap;
  }
  async function fromText(text) {
    const hex = await StormIntegrityGuard.sha256Hex(text);
    return { hex: hex, element: render(hex, "SHA-256") };
  }
  return { render: render, fromText: fromText };
})();

const StormEdgeShield = (function () {
  const POLICY = {
    csp: "default-src 'self'; img-src 'self' data: blob:; script-src 'self' 'unsafe-inline'; style-src 'self' 'unsafe-inline'; frame-ancestors 'none'; object-src 'none'; require-trusted-types-for 'script';",
    xFrameOptions: "DENY",
    xContentTypeOptions: "nosniff",
    referrerPolicy: "strict-origin-when-cross-origin",
    preserveDownloads: true,
    preserveFileInputs: true,
    preserveDragDrop: true
  };
  return { POLICY: POLICY, getPolicy: function () { return Object.assign({}, POLICY); } };
})();

/* =========================================================================
   LAW 85 (DEF-039): StormTooltip, StormCombobox, StormDialog,
   StormCommandPalette, StormToast (+Undo), StormSkeleton, StormEmptyState,
   StormMotion, StormNumberFlow, StormTypeRuler
   ========================================================================= */
const StormMotion = (function () {
  function isReduced() {
    try {
      if (typeof document !== "undefined" && document.documentElement.getAttribute("data-reduced-motion") === "1") return true;
      if (typeof window !== "undefined" && window.matchMedia) return window.matchMedia("(prefers-reduced-motion: reduce)").matches;
    } catch (err) {
      if (typeof console !== "undefined" && console.debug) console.debug("[StormMotion:isReduced]", err);
    }
    return false;
  }
  function setReduced(flag) {
    if (typeof document !== "undefined") {
      document.documentElement.setAttribute("data-reduced-motion", flag ? "1" : "0");
    }
  }
  function withViewTransition(fn) {
    if (typeof document !== "undefined" && typeof document.startViewTransition === "function" && !isReduced()) {
      return document.startViewTransition(fn);
    }
    fn();
    return null;
  }
  return { isReduced: isReduced, setReduced: setReduced, withViewTransition: withViewTransition, SPRING: "cubic-bezier(0.22, 1, 0.36, 1)" };
})();

const StormTooltip = (function () {
  let _tip = null;
  let _bound = false;
  function ensureEl() {
    if (_tip || typeof document === "undefined") return _tip;
    _tip = document.createElement("div");
    _tip.className = "storm-tooltip";
    _tip.setAttribute("role", "tooltip");
    document.body.appendChild(_tip);
    return _tip;
  }
  function show(target, text) {
    const el = ensureEl();
    if (!el || !target) return;
    el.textContent = String(text || "");
    const r = target.getBoundingClientRect();
    el.style.left = Math.max(8, Math.min(window.innerWidth - 288, r.left)) + "px";
    el.style.top = Math.max(8, r.bottom + 8) + "px";
    el.classList.add("is-open");
  }
  function hide() { if (_tip) _tip.classList.remove("is-open"); }
  function bind(root) {
    if (_bound || typeof document === "undefined") return;
    _bound = true;
    const host = root || document;
    host.addEventListener("pointerover", function (e) {
      const t = e.target && e.target.closest ? e.target.closest("[data-storm-tip]") : null;
      if (t) show(t, t.getAttribute("data-storm-tip"));
    });
    host.addEventListener("pointerout", function (e) {
      if (e.target && e.target.closest && e.target.closest("[data-storm-tip]")) hide();
    });
    host.addEventListener("focusin", function (e) {
      const t = e.target && e.target.closest ? e.target.closest("[data-storm-tip]") : null;
      if (t) show(t, t.getAttribute("data-storm-tip"));
    });
    host.addEventListener("focusout", hide);
  }
  return { bind: bind, show: show, hide: hide };
})();

const StormToast = (function () {
  let _stack = null;
  function ensureStack() {
    if (_stack || typeof document === "undefined") return _stack;
    _stack = document.createElement("div");
    _stack.className = "storm-toast-stack";
    _stack.setAttribute("aria-live", "polite");
    document.body.appendChild(_stack);
    return _stack;
  }
  function show(message, opts) {
    const o = opts || {};
    const stack = ensureStack();
    if (!stack) return null;
    while (stack.children.length >= 3) stack.removeChild(stack.firstChild);
    const toast = document.createElement("div");
    toast.className = "storm-toast";
    const span = document.createElement("span");
    span.textContent = String(message || "");
    toast.appendChild(span);
    if (typeof o.onUndo === "function") {
      const btn = document.createElement("button");
      btn.type = "button";
      btn.className = "storm-toast-undo";
      btn.textContent = o.undoLabel || "Отмена";
      btn.addEventListener("click", function () {
        o.onUndo();
        if (toast.parentNode) toast.parentNode.removeChild(toast);
      });
      toast.appendChild(btn);
    }
    stack.appendChild(toast);
    const ttl = Number(o.durationMs) > 0 ? Number(o.durationMs) : 3400;
    setTimeout(function () { if (toast.parentNode) toast.parentNode.removeChild(toast); }, ttl);
    return toast;
  }
  return { show: show, MAX_QUEUE: 3 };
})();

const StormModalStack = (function () {
  function _getArr() {
    if (typeof globalScope !== "undefined") {
      if (!Array.isArray(globalScope.__STORM_ESCAPE_STACK__)) {
        globalScope.__STORM_ESCAPE_STACK__ = [];
      }
      return globalScope.__STORM_ESCAPE_STACK__;
    }
    return [];
  }
  function remove(id) {
    const arr = _getArr();
    for (let i = arr.length - 1; i >= 0; i -= 1) {
      if (arr[i] && arr[i].id === id) arr.splice(i, 1);
    }
  }
  function push(id, closeFn, meta) {
    if (!id || typeof closeFn !== "function") return;
    remove(id);
    _getArr().push({ id: id, closeFn: closeFn, meta: meta || null, ts: Date.now() });
  }
  function peek() {
    const arr = _getArr();
    return arr.length > 0 ? arr[arr.length - 1] : null;
  }
  function popTop() {
    const arr = _getArr();
    while (arr.length > 0) {
      const top = arr.pop();
      if (top && typeof top.closeFn === "function") {
        let res = true;
        try { res = top.closeFn(); } catch (err) {
          if (typeof console !== "undefined" && console.debug) console.debug("[StormModalStack:popTop]", err);
        }
        if (res !== false) return top.id;
      }
    }
    return null;
  }
  function getStack() {
    return _getArr().map(function (x) { return x && x.id; });
  }
  let _escBound = false;
  function installGlobalEscapeListener() {
    if (_escBound || typeof window === "undefined") return;
    _escBound = true;
    window.addEventListener("keydown", function (e) {
      if (!e || (e.key !== "Escape" && e.keyCode !== 27) || e._stormEscHandled) return;
      if (typeof document !== "undefined") {
        const ctxOpen = document.querySelector(".storm-ctx-menu:not([hidden])");
        if (ctxOpen && typeof StormContextMenu !== "undefined" && ctxOpen.style.display !== "none") {
          ctxOpen.hidden = true;
          e._stormEscHandled = true;
          e.preventDefault();
          e.stopPropagation();
          if (typeof e.stopImmediatePropagation === "function") e.stopImmediatePropagation();
          return;
        }
      }
      if (_getArr().length > 0) {
        const closedId = popTop();
        if (closedId) {
          e._stormEscHandled = true;
          e.preventDefault();
          e.stopPropagation();
          if (typeof e.stopImmediatePropagation === "function") e.stopImmediatePropagation();
        }
      }
    }, true);
  }
  return { push: push, remove: remove, popTop: popTop, peek: peek, getStack: getStack, installGlobalEscapeListener: installGlobalEscapeListener };
})();

const StormLivePreview = (function () {
  const THEMES = [
    { id: "t01", key: "day",       name: "STORM DAY",            light: true,  bg: "#f1f5fb", surf: "#ffffff", fg: "#000000", border: "rgba(15,23,42,0.22)",  accent: "#2563eb" },
    { id: "t02", key: "night",     name: "STORM NIGHT",          light: false, bg: "#06070a", surf: "#10131a", fg: "#ffffff", border: "rgba(148,163,184,0.28)", accent: "#06b6d4" },
    { id: "t03", key: "midnight",  name: "STORM MIDNIGHT",       light: false, bg: "#0a091c", surf: "#13122b", fg: "#ffffff", border: "rgba(139,92,246,0.34)", accent: "#8b5cf6" },
    { id: "t04", key: "day",       name: "STORM DREAM",          light: true,  bg: "#e4d2fc", surf: "#f6efff", fg: "#000000", border: "rgba(109,40,217,0.26)", accent: "#7c3aed" },
    { id: "t05", key: "day",       name: "STORM ELEMENTS",       light: true,  bg: "#efede4", surf: "#faf9f4", fg: "#000000", border: "rgba(15,118,110,0.28)", accent: "#0f766e" },
    { id: "t06", key: "midnight",  name: "STORM GOTHIC",         light: false, bg: "#100b14", surf: "#1a1122", fg: "#ffffff", border: "rgba(168,85,247,0.32)", accent: "#a855f7" },
    { id: "t07", key: "storm",     name: "STORM ENERGY",         light: false, bg: "#09121e", surf: "#101e31", fg: "#ffffff", border: "rgba(56,189,248,0.34)", accent: "#38bdf8" },
    { id: "t08", key: "dark",      name: "STORM BLADE",          light: false, bg: "#0f1216", surf: "#181d24", fg: "#ffffff", border: "rgba(59,130,246,0.30)", accent: "#3b82f6" },
    { id: "t09", key: "elemental", name: "STORM ELECTRO",        light: false, bg: "#061522", surf: "#0c2235", fg: "#ffffff", border: "rgba(34,211,238,0.34)", accent: "#22d3ee" },
    { id: "t10", key: "fantasy",   name: "STORM FANTASY",        light: false, bg: "#130e24", surf: "#1f1638", fg: "#ffffff", border: "rgba(245,158,11,0.34)", accent: "#f59e0b" },
    { id: "t11", key: "cyberpunk", name: "STORM CYBERPUNK 2077", light: false, bg: "#08070c", surf: "#15111e", fg: "#ffffff", border: "rgba(236,72,153,0.42)", accent: "#ec4899" },
    { id: "t12", key: "warhammer", name: "STORM WARHAMMER 40K",  light: false, bg: "#0b0908", surf: "#1a1410", fg: "#ffffff", border: "rgba(217,119,6,0.40)",  accent: "#d97706" },
    { id: "t13", key: "day",       name: "STORM CITY",           light: true,  bg: "#b9c3d1", surf: "#dbe2ec", fg: "#000000", border: "rgba(51,65,85,0.30)",   accent: "#475569" }
  ];
  const ACCENTS = {
    default:  { label: "По теме",  hex: null },
    violet:   { label: "Violet",   hex: "#8b5cf6" },
    cyan:     { label: "Cyan",     hex: "#06b6d4" },
    blue:     { label: "Blue",     hex: "#3b82f6" },
    indigo:   { label: "Indigo",   hex: "#6366f1" },
    teal:     { label: "Teal",     hex: "#14b8a6" },
    emerald:  { label: "Emerald",  hex: "#10b981" },
    lime:     { label: "Lime",     hex: "#84cc16" },
    amber:    { label: "Amber",    hex: "#f59e0b" },
    orange:   { label: "Orange",   hex: "#f97316" },
    crimson:  { label: "Crimson",  hex: "#ef4444" },
    rose:     { label: "Rose",     hex: "#f43f5e" },
    pink:     { label: "Pink",     hex: "#ec4899" },
    platinum: { label: "Platinum", hex: "#e2e8f0" }
  };
  const FONTS = {
    "Century Gothic":    { css: '"Century Gothic", "URW Gothic", "AppleGothic", sans-serif', desc: "Канонический геометрический гротеск STORM" },
    "Inter Variable":    { css: '"Inter Variable", "Inter", "Segoe UI", system-ui, sans-serif', desc: "Нейтральный UI-гротеск с четкой кириллицей" },
    "Plus Jakarta Sans": { css: '"Plus Jakarta Sans", "Segoe UI", sans-serif', desc: "Современный мягкий продуктовый гротеск" },
    "Geist Sans":        { css: '"Geist Sans", "Inter", "Segoe UI", sans-serif', desc: "Контрастный минималистичный нео-гротеск" },
    "Manrope":           { css: '"Manrope", "Segoe UI", sans-serif', desc: "Полугеометрический, удобный для плотных таблиц" },
    "Outfit":            { css: '"Outfit", "Century Gothic", sans-serif', desc: "Открытые округлые формы заголовков" },
    "Montserrat":        { css: '"Montserrat", "Segoe UI", sans-serif', desc: "Широкие выразительные акценты витрины" },
    "Rubik":             { css: '"Rubik", "Segoe UI", sans-serif', desc: "Чуть скругленные углы для комфортного чтения" },
    "Orbitron":          { css: '"Orbitron", "Segoe UI", sans-serif', desc: "Футуристичный техно-шрифт для заголовков" },
    "JetBrains Mono":    { css: '"JetBrains Mono", "Cascadia Mono", Consolas, monospace', desc: "Моноширинный для цифр, логов и кода" },
    "Fira Code":         { css: '"Fira Code", "Cascadia Code", Consolas, monospace', desc: "Технический моноширинный с балансом знаков" }
  };
  const LANGUAGES = {
    auto:    { label: "Авто (Язык системы)", dir: "ltr", sampleTitle: "Каталог STORM", sampleBtn: "Смотреть", sampleNum: "1 250 400,50", sampleTag: "АВТО" },
    ru:      { label: "Русский",             dir: "ltr", sampleTitle: "Каталог STORM", sampleBtn: "Смотреть", sampleNum: "1 250 400,50", sampleTag: "RU" },
    en:      { label: "English",             dir: "ltr", sampleTitle: "STORM Catalog", sampleBtn: "Watch",    sampleNum: "1,250,400.50", sampleTag: "EN" },
    de:      { label: "Deutsch",             dir: "ltr", sampleTitle: "STORM Katalog", sampleBtn: "Ansehen",  sampleNum: "1.250.400,50", sampleTag: "DE" },
    es:      { label: "Español",             dir: "ltr", sampleTitle: "Catálogo STORM",sampleBtn: "Ver",      sampleNum: "1.250.400,50", sampleTag: "ES" },
    fr:      { label: "Français",            dir: "ltr", sampleTitle: "Catalogue STORM",sampleBtn: "Regarder",sampleNum: "1 250 400,50", sampleTag: "FR" },
    it:      { label: "Italiano",            dir: "ltr", sampleTitle: "Catalogo STORM",sampleBtn: "Guarda",   sampleNum: "1.250.400,50", sampleTag: "IT" },
    "pt-BR": { label: "Português (Brasil)",  dir: "ltr", sampleTitle: "Catálogo STORM",sampleBtn: "Assistir", sampleNum: "1.250.400,50", sampleTag: "PT-BR" },
    vi:      { label: "Tiếng Việt",          dir: "ltr", sampleTitle: "Danh mục STORM",sampleBtn: "Xem",      sampleNum: "1.250.400,50", sampleTag: "VI" },
    be:      { label: "Беларуская",          dir: "ltr", sampleTitle: "Каталог STORM", sampleBtn: "Глядзець", sampleNum: "1 250 400,50", sampleTag: "BE" },
    uk:      { label: "Українська",          dir: "ltr", sampleTitle: "Каталог STORM", sampleBtn: "Дивитись", sampleNum: "1 250 400,50", sampleTag: "UK" },
    ur:      { label: "اردو (RTL)",          dir: "rtl", sampleTitle: "کیٹلاگ STORM",  sampleBtn: "دیکھیں",   sampleNum: "1,250,400.50", sampleTag: "RTL" },
    ar:      { label: "العربية (RTL)",       dir: "rtl", sampleTitle: "كتالوج STORM",  sampleBtn: "مشاهدة",   sampleNum: "1,250,400.50", sampleTag: "RTL" },
    hi:      { label: "हिन्दी",               dir: "ltr", sampleTitle: "STORM सूची",    sampleBtn: "देखें",    sampleNum: "12,50,400.50", sampleTag: "HI" },
    bn:      { label: "বাংলা",                dir: "ltr", sampleTitle: "STORM তালিকা",  sampleBtn: "দেখুন",    sampleNum: "12,50,400.50", sampleTag: "BN" },
    ja:      { label: "日本語",              dir: "ltr", sampleTitle: "STORM カタログ",sampleBtn: "再生",     sampleNum: "1,250,400.50", sampleTag: "JA" },
    zh:      { label: "简体中文",            dir: "ltr", sampleTitle: "STORM 目录",    sampleBtn: "观看",     sampleNum: "1,250,400.50", sampleTag: "ZH" }
  };
  const VIEW_LABELS = {
    flagship: "Флагман Призма",
    compact: "Компакт",
    minimal: "Минимал",
    cybergrid: "Киберсетка",
    "grid-1": "1 колонка",
    "grid-2": "2 колонки",
    "grid-3": "3 колонки",
    "grid-4": "4 колонки",
    "compact-list": "Компактный список",
    "detailed-list": "Подробный список"
  };
  const STRUCT_LABELS = {
    s1: "Боковая панель",
    s2: "Верхняя панель",
    s3: "Нижний док",
    s4: "Двойная панель",
    s5: "Остров"
  };
  const PACK_LABELS = {
    minimal: "Простой минимал",
    studio_3d: "Цветной объем (Деталь 3D)",
    neo_enamel: "Цветной бейдж (Стекло)",
    vector_ink: "Цветной вектор (Контур)",
    duotone_pro: "Архитектурный дуотон"
  };

  function getThemeMeta(idOrKey) {
    const raw = String(idOrKey || "t03").trim().toLowerCase();
    for (let i = 0; i < THEMES.length; i += 1) {
      if (THEMES[i].id === raw || THEMES[i].name.toLowerCase() === raw || THEMES[i].key === raw) return THEMES[i];
    }
    return THEMES[2];
  }
  function getAccentMeta(accentKey) {
    const k = String(accentKey || "default").trim().toLowerCase();
    return ACCENTS[k === "magenta" ? "pink" : k] || ACCENTS.default;
  }
  function getFontMeta(fontName) {
    const f = String(fontName || "Century Gothic").trim();
    return FONTS[f] || FONTS["Century Gothic"];
  }
  function getLangMeta(code) {
    const c = String(code || "ru").trim();
    return LANGUAGES[c] || LANGUAGES.ru;
  }
  function formatScalePct(scaleVal) {
    if (String(scaleVal) === "auto") return "AUTO";
    const num = parseFloat(scaleVal);
    if (!Number.isFinite(num) || num <= 0) return "100%";
    return Math.round(num * 100) + "%";
  }

  function renderStructWireframe(structId) {
    const id = String(structId || "s1");
    const frame = '<rect x="1" y="1" width="34" height="22" rx="3" fill="none" stroke="currentColor" stroke-opacity="0.45" stroke-width="1.2"/>';
    if (id === "s2") {
      return '<svg class="storm-wf-svg" width="36" height="24" viewBox="0 0 36 24" aria-hidden="true">' + frame +
        '<rect x="3" y="3" width="30" height="4" rx="1" fill="var(--t-accent,#8b5cf6)"/>' +
        '<rect x="3" y="9" width="30" height="12" rx="1.5" fill="currentColor" fill-opacity="0.16"/></svg>';
    }
    if (id === "s3") {
      return '<svg class="storm-wf-svg" width="36" height="24" viewBox="0 0 36 24" aria-hidden="true">' + frame +
        '<rect x="3" y="3" width="30" height="13" rx="1.5" fill="currentColor" fill-opacity="0.16"/>' +
        '<rect x="9" y="17.5" width="18" height="3.5" rx="1.5" fill="var(--t-accent,#8b5cf6)"/></svg>';
    }
    if (id === "s4") {
      return '<svg class="storm-wf-svg" width="36" height="24" viewBox="0 0 36 24" aria-hidden="true">' + frame +
        '<rect x="3" y="3" width="6" height="18" rx="1" fill="var(--t-accent,#8b5cf6)"/>' +
        '<rect x="11" y="3" width="22" height="4" rx="1" fill="var(--t-accent,#8b5cf6)" fill-opacity="0.68"/>' +
        '<rect x="11" y="9" width="22" height="12" rx="1.5" fill="currentColor" fill-opacity="0.16"/></svg>';
    }
    if (id === "s5") {
      return '<svg class="storm-wf-svg" width="36" height="24" viewBox="0 0 36 24" aria-hidden="true">' + frame +
        '<rect x="5" y="4" width="26" height="16" rx="2" fill="currentColor" fill-opacity="0.14" stroke="var(--t-accent,#8b5cf6)" stroke-width="1"/>' +
        '<rect x="11" y="16" width="14" height="2.8" rx="1" fill="var(--t-accent,#8b5cf6)"/></svg>';
    }
    return '<svg class="storm-wf-svg" width="36" height="24" viewBox="0 0 36 24" aria-hidden="true">' + frame +
      '<rect x="3" y="3" width="8" height="18" rx="1" fill="var(--t-accent,#8b5cf6)"/>' +
      '<rect x="13" y="3" width="20" height="18" rx="1.5" fill="currentColor" fill-opacity="0.16"/></svg>';
  }

  function renderViewWireframe(viewId) {
    const id = String(viewId || "flagship");
    const frame = '<rect x="1" y="1" width="34" height="22" rx="3" fill="none" stroke="currentColor" stroke-opacity="0.4" stroke-width="1.1"/>';
    if (id === "compact" || id === "grid-4") {
      return '<svg class="storm-wf-svg" width="36" height="24" viewBox="0 0 36 24" aria-hidden="true">' + frame +
        '<rect x="3" y="4" width="6.5" height="7" rx="1" fill="var(--t-accent,#8b5cf6)" fill-opacity="0.8"/>' +
        '<rect x="10.8" y="4" width="6.5" height="7" rx="1" fill="currentColor" fill-opacity="0.28"/>' +
        '<rect x="18.6" y="4" width="6.5" height="7" rx="1" fill="currentColor" fill-opacity="0.28"/>' +
        '<rect x="26.4" y="4" width="6.5" height="7" rx="1" fill="currentColor" fill-opacity="0.28"/>' +
        '<rect x="3" y="13" width="6.5" height="7" rx="1" fill="currentColor" fill-opacity="0.22"/>' +
        '<rect x="10.8" y="13" width="6.5" height="7" rx="1" fill="currentColor" fill-opacity="0.22"/>' +
        '<rect x="18.6" y="13" width="6.5" height="7" rx="1" fill="currentColor" fill-opacity="0.22"/>' +
        '<rect x="26.4" y="13" width="6.5" height="7" rx="1" fill="currentColor" fill-opacity="0.22"/></svg>';
    }
    if (id === "minimal" || id === "compact-list") {
      return '<svg class="storm-wf-svg" width="36" height="24" viewBox="0 0 36 24" aria-hidden="true">' + frame +
        '<rect x="4" y="5" width="28" height="3" rx="1" fill="var(--t-accent,#8b5cf6)"/>' +
        '<rect x="4" y="10.5" width="28" height="3" rx="1" fill="currentColor" fill-opacity="0.28"/>' +
        '<rect x="4" y="16" width="22" height="3" rx="1" fill="currentColor" fill-opacity="0.22"/></svg>';
    }
    if (id === "cybergrid") {
      return '<svg class="storm-wf-svg" width="36" height="24" viewBox="0 0 36 24" aria-hidden="true">' + frame +
        '<rect x="3" y="4" width="14" height="16" rx="1.2" fill="var(--t-accent,#8b5cf6)" fill-opacity="0.45" stroke="var(--t-accent,#8b5cf6)" stroke-width="0.9"/>' +
        '<rect x="19" y="4" width="14" height="7" rx="1" fill="currentColor" fill-opacity="0.28"/>' +
        '<rect x="19" y="13" width="14" height="7" rx="1" fill="currentColor" fill-opacity="0.28"/></svg>';
    }
    if (id === "grid-2") {
      return '<svg class="storm-wf-svg" width="36" height="24" viewBox="0 0 36 24" aria-hidden="true">' + frame +
        '<rect x="4" y="4" width="13" height="16" rx="1.5" fill="var(--t-accent,#8b5cf6)" fill-opacity="0.8"/>' +
        '<rect x="19" y="4" width="13" height="16" rx="1.5" fill="currentColor" fill-opacity="0.28"/></svg>';
    }
    if (id === "grid-1" || id === "detailed-list") {
      return '<svg class="storm-wf-svg" width="36" height="24" viewBox="0 0 36 24" aria-hidden="true">' + frame +
        '<rect x="4" y="4" width="9" height="16" rx="1.5" fill="var(--t-accent,#8b5cf6)"/>' +
        '<rect x="15" y="5" width="17" height="3.2" rx="1" fill="currentColor" fill-opacity="0.42"/>' +
        '<rect x="15" y="10.5" width="14" height="2.4" rx="1" fill="currentColor" fill-opacity="0.26"/>' +
        '<rect x="15" y="15" width="10" height="4" rx="1" fill="var(--t-accent,#8b5cf6)" fill-opacity="0.65"/></svg>';
    }
    return '<svg class="storm-wf-svg" width="36" height="24" viewBox="0 0 36 24" aria-hidden="true">' + frame +
      '<rect x="3" y="4" width="9" height="16" rx="1.5" fill="var(--t-accent,#8b5cf6)" fill-opacity="0.85"/>' +
      '<rect x="13.5" y="4" width="9" height="16" rx="1.5" fill="currentColor" fill-opacity="0.28"/>' +
      '<rect x="24" y="4" width="9" height="16" rx="1.5" fill="currentColor" fill-opacity="0.22"/></svg>';
  }

  function renderPackSwatches(packId, size) {
    const s = Number(size) || 16;
    const icoMod = (typeof StormPrismIcons !== "undefined" && StormPrismIcons && typeof StormPrismIcons.render === "function") ? StormPrismIcons : null;
    if (!icoMod) return "";
    const keys = ["home", "sparkles", "play"];
    let out = '<span class="storm-pack-swatches">';
    for (let i = 0; i < keys.length; i += 1) {
      out += icoMod.render(keys[i], s, packId);
    }
    out += "</span>";
    return out;
  }

  function _setSafeMarkup(el, htmlStr) {
    if (!el) return;
    if (typeof StormSafeHtml !== "undefined" && StormSafeHtml && typeof StormSafeHtml.setSafeHtml === "function") {
      StormSafeHtml.setSafeHtml(el, htmlStr);
    } else {
      el.replaceChildren();
    }
  }

  function renderStage(host, stateInput, opts) {
    if (!host || typeof document === "undefined") return;
    const st = stateInput || {};
    const o = opts || {};
    const th = getThemeMeta(st.theme || "t03");
    const acc = getAccentMeta(st.accent || "default");
    const effectiveAccent = acc.hex || th.accent;
    const fontMeta = getFontMeta(st.font || "Century Gothic");
    const langMeta = getLangMeta(st.lang || "ru");
    const scaleNum = String(st.scale) === "auto" ? 1 : Math.max(0.75, Math.min(2, parseFloat(st.scale) || 1));
    const visualScale = Math.max(0.84, Math.min(1.22, 0.85 + (scaleNum - 0.75) * 0.28));
    const structId = STRUCT_LABELS[st.structId] ? st.structId : "s1";
    const viewId = VIEW_LABELS[st.viewMode] ? st.viewMode : "flagship";
    const packId = PACK_LABELS[st.iconPack] ? st.iconPack : "studio_3d";
    const badgeLabel = o.isPreview ? ("Предпросмотр: " + (o.previewLabel || "")) : "Активно сейчас";

    const stage = document.createElement("div");
    stage.className = "storm-live-stage";
    stage.setAttribute("dir", langMeta.dir);
    stage.setAttribute("data-preview-state", o.isPreview ? "hover" : "active");
    stage.setAttribute("data-live-theme", th.id);
    stage.setAttribute("data-live-accent", String(st.accent || "default"));
    stage.setAttribute("data-live-font", String(st.font || "Century Gothic"));
    stage.setAttribute("data-live-scale", formatScalePct(st.scale));
    stage.setAttribute("data-live-struct", structId);
    stage.setAttribute("data-live-view", viewId);
    stage.setAttribute("data-live-pack", packId);
    stage.setAttribute("data-live-lang", String(st.lang || "ru"));
    stage.style.background = th.bg;
    stage.style.color = th.fg;
    stage.style.borderColor = th.border;
    stage.style.fontFamily = fontMeta.css;

    const head = document.createElement("div");
    head.className = "storm-live-stage-head";
    const statusBadge = document.createElement("span");
    statusBadge.className = "storm-live-status" + (o.isPreview ? " is-previewing" : "");
    statusBadge.style.borderColor = effectiveAccent;
    statusBadge.style.color = th.fg;
    statusBadge.style.background = o.isPreview ? effectiveAccent : th.surf;
    if (o.isPreview) statusBadge.style.color = "#ffffff";
    statusBadge.textContent = badgeLabel;
    head.appendChild(statusBadge);

    const chips = document.createElement("div");
    chips.className = "storm-live-meta-chips";
    const chipSpecs = [
      ["Тема", th.name, "data-preview-theme"],
      ["Акцент", acc.label, "data-preview-accent"],
      ["Шрифт", String(st.font || "Century Gothic"), "data-preview-font"],
      ["Масштаб", formatScalePct(st.scale), "data-preview-scale"]
    ];
    for (let i = 0; i < chipSpecs.length; i += 1) {
      const sp = document.createElement("span");
      sp.className = "storm-live-chip";
      sp.style.borderColor = th.border;
      sp.style.background = th.surf;
      sp.style.color = th.fg;
      const b = document.createElement("strong");
      b.textContent = chipSpecs[i][0] + ": ";
      const v = document.createElement("span");
      v.setAttribute(chipSpecs[i][2], "");
      v.textContent = chipSpecs[i][1];
      sp.appendChild(b);
      sp.appendChild(v);
      chips.appendChild(sp);
    }
    head.appendChild(chips);
    stage.appendChild(head);

    const mini = document.createElement("div");
    mini.className = "storm-live-mini-app is-struct-" + structId + " is-view-" + viewId;
    mini.style.background = th.surf;
    mini.style.borderColor = th.border;
    mini.style.color = th.fg;

    const nav = document.createElement("div");
    nav.className = "storm-live-mini-nav";
    nav.style.borderColor = th.border;
    const navIcoWrap = document.createElement("div");
    navIcoWrap.className = "storm-live-mini-icons";
    _setSafeMarkup(navIcoWrap, renderPackSwatches(packId, 16));
    nav.appendChild(navIcoWrap);
    const navPill = document.createElement("span");
    navPill.className = "storm-live-nav-pill";
    navPill.style.background = effectiveAccent;
    navPill.textContent = STRUCT_LABELS[structId];
    nav.appendChild(navPill);

    const body = document.createElement("div");
    body.className = "storm-live-mini-body";

    const rowTop = document.createElement("div");
    rowTop.className = "storm-live-mini-top";
    const flagSlot = document.createElement("span");
    flagSlot.className = "storm-live-flag-slot";
    if (typeof StormLanguageFlags !== "undefined" && StormLanguageFlags && typeof StormLanguageFlags.renderLanguageFlag === "function") {
      _setSafeMarkup(flagSlot, StormLanguageFlags.renderLanguageFlag(st.lang || "ru", 16));
    }
    const titleEl = document.createElement("span");
    titleEl.className = "storm-live-sample-title";
    titleEl.style.fontSize = Math.round(13.5 * visualScale) + "px";
    titleEl.textContent = langMeta.sampleTitle + " - " + langMeta.sampleNum;
    const cta = document.createElement("span");
    cta.className = "storm-live-mini-cta";
    cta.style.background = effectiveAccent;
    cta.style.fontSize = Math.round(11 * visualScale) + "px";
    cta.textContent = langMeta.sampleBtn;
    rowTop.appendChild(flagSlot);
    rowTop.appendChild(titleEl);
    rowTop.appendChild(cta);
    body.appendChild(rowTop);

    const cards = document.createElement("div");
    cards.className = "storm-live-mini-cards";
    const cardCount = viewId === "compact" || viewId === "grid-4" ? 4 : (viewId === "grid-2" ? 2 : (viewId === "grid-1" ? 1 : 3));
    for (let c = 0; c < cardCount; c += 1) {
      const card = document.createElement("div");
      card.className = "storm-live-mini-card";
      card.style.borderColor = c === 0 ? effectiveAccent : th.border;
      card.style.background = th.bg;
      const bar = document.createElement("span");
      bar.className = "storm-live-mini-bar";
      bar.style.background = c === 0 ? effectiveAccent : th.fg;
      bar.style.opacity = c === 0 ? "1" : "0.28";
      const lbl = document.createElement("span");
      lbl.className = "storm-live-mini-card-lbl";
      lbl.style.fontSize = Math.round(10 * visualScale) + "px";
      lbl.textContent = c === 0 ? (VIEW_LABELS[viewId] || viewId) : (langMeta.sampleTag + " #" + (c + 1));
      card.appendChild(bar);
      card.appendChild(lbl);
      cards.appendChild(card);
    }
    body.appendChild(cards);

    if (structId === "s3" || structId === "s5") {
      mini.appendChild(body);
      mini.appendChild(nav);
    } else {
      mini.appendChild(nav);
      mini.appendChild(body);
    }
    stage.appendChild(mini);

    const footerInfo = document.createElement("div");
    footerInfo.className = "storm-live-stage-foot";
    footerInfo.textContent = "Иконки: " + (PACK_LABELS[packId] || packId) + " | Структура: " + STRUCT_LABELS[structId] + " | Макет: " + (VIEW_LABELS[viewId] || viewId) + " | Язык: " + langMeta.label;
    stage.appendChild(footerInfo);

    host.replaceChildren(stage);
  }

  function renderFocusedPreview(host, kind, value, baseState) {
    if (!host || typeof document === "undefined") return;
    const st = Object.assign({}, baseState || {});
    let previewLabel = String(value || "");
    if (kind === "font") { st.font = value; previewLabel = value; }
    else if (kind === "scale") { st.scale = value; previewLabel = formatScalePct(value); }
    else if (kind === "lang") { st.lang = value; previewLabel = getLangMeta(value).label; }
    else if (kind === "theme") { st.theme = value; previewLabel = getThemeMeta(value).name; }
    else if (kind === "accent") { st.accent = value; previewLabel = getAccentMeta(value).label; }
    else if (kind === "view") { st.viewMode = value; previewLabel = VIEW_LABELS[value] || value; }
    else if (kind === "struct") { st.structId = value; previewLabel = STRUCT_LABELS[value] || value; }
    else if (kind === "icon-pack") { st.iconPack = value; previewLabel = PACK_LABELS[value] || value; }

    const wrap = document.createElement("div");
    wrap.className = "storm-focused-preview";
    const stageHost = document.createElement("div");
    renderStage(stageHost, st, { isPreview: true, previewLabel: previewLabel });
    wrap.appendChild(stageHost);

    if (kind === "font") {
      const fm = getFontMeta(value);
      const spec = document.createElement("div");
      spec.className = "storm-font-specimen";
      spec.style.fontFamily = fm.css;
      const big = document.createElement("div");
      big.className = "storm-font-specimen-big";
      big.textContent = "Аа Бб Вв - Aa Bb Cc";
      const pangram = document.createElement("div");
      pangram.className = "storm-font-specimen-line";
      pangram.textContent = "Съешь еще этих мягких французских булок, да выпей чаю.";
      const nums = document.createElement("div");
      nums.className = "storm-font-specimen-nums";
      nums.textContent = "1 250 400,50 | 4K UHD 60 FPS | 0123456789";
      const desc = document.createElement("div");
      desc.className = "storm-font-specimen-desc";
      desc.textContent = fm.desc;
      spec.appendChild(big);
      spec.appendChild(pangram);
      spec.appendChild(nums);
      spec.appendChild(desc);
      wrap.appendChild(spec);
    } else if (kind === "scale") {
      const pct = formatScalePct(value);
      const scNum = String(value) === "auto" ? 1 : Math.max(0.75, Math.min(2, parseFloat(value) || 1));
      const box = document.createElement("div");
      box.className = "storm-scale-specimen";
      const lbl = document.createElement("div");
      lbl.className = "storm-scale-specimen-lbl";
      lbl.textContent = "Масштаб интерфейса: " + pct + " (базовый текст " + Math.round(14 * scNum) + "px)";
      const sample = document.createElement("div");
      sample.className = "storm-scale-specimen-sample";
      sample.style.fontSize = Math.round(14 * scNum) + "px";
      sample.textContent = "STORM MULTIMEDIA - Пример размера текста";
      box.appendChild(lbl);
      box.appendChild(sample);
      wrap.appendChild(box);
    } else if (kind === "lang") {
      const lm = getLangMeta(value);
      const box = document.createElement("div");
      box.className = "storm-lang-specimen";
      box.setAttribute("dir", lm.dir);
      const lbl = document.createElement("div");
      lbl.textContent = lm.label + " | Направление: " + lm.dir.toUpperCase() + " | Числа: " + lm.sampleNum;
      box.appendChild(lbl);
      wrap.appendChild(box);
    }

    host.replaceChildren(wrap);
  }

  return {
    THEMES: THEMES,
    ACCENTS: ACCENTS,
    FONTS: FONTS,
    LANGUAGES: LANGUAGES,
    VIEW_LABELS: VIEW_LABELS,
    STRUCT_LABELS: STRUCT_LABELS,
    PACK_LABELS: PACK_LABELS,
    getThemeMeta: getThemeMeta,
    getAccentMeta: getAccentMeta,
    getFontMeta: getFontMeta,
    getLangMeta: getLangMeta,
    formatScalePct: formatScalePct,
    renderStructWireframe: renderStructWireframe,
    renderViewWireframe: renderViewWireframe,
    renderPackSwatches: renderPackSwatches,
    renderStage: renderStage,
    renderFocusedPreview: renderFocusedPreview
  };
})();

const StormDialog = (function () {
  let _openBackdrop = null;
  function close() {
    StormModalStack.remove("storm-dialog");
    if (_openBackdrop && _openBackdrop.parentNode) _openBackdrop.parentNode.removeChild(_openBackdrop);
    _openBackdrop = null;
  }
  function open(opts) {
    const o = opts || {};
    close();
    return new Promise(function (resolve) {
      if (typeof document === "undefined") { resolve(false); return; }
      const back = document.createElement("div");
      back.className = "storm-dialog-backdrop";
      back.setAttribute("role", "dialog");
      back.setAttribute("aria-modal", "true");
      const box = document.createElement("div");
      box.className = "storm-dialog-box";
      const h = document.createElement("h3");
      h.style.margin = "0 0 8px 0";
      h.textContent = o.title || "Подтверждение";
      const body = document.createElement("p");
      body.style.margin = "0";
      body.style.fontSize = "12.5px";
      body.textContent = o.message || "";
      const actions = document.createElement("div");
      actions.className = "storm-dialog-actions";
      const cancelBtn = document.createElement("button");
      cancelBtn.type = "button";
      cancelBtn.className = "st-btn";
      cancelBtn.textContent = o.cancelLabel || "Отмена";
      const okBtn = document.createElement("button");
      okBtn.type = "button";
      okBtn.className = "st-btn st-btn-primary";
      okBtn.textContent = o.confirmLabel || "Подтвердить";
      function finish(val) { close(); resolve(val); }
      cancelBtn.addEventListener("click", function () { finish(false); });
      okBtn.addEventListener("click", function () { finish(true); });
      back.addEventListener("click", function (e) { if (e.target === back) finish(false); });
      actions.appendChild(cancelBtn);
      actions.appendChild(okBtn);
      box.appendChild(h);
      box.appendChild(body);
      box.appendChild(actions);
      back.appendChild(box);
      document.body.appendChild(back);
      _openBackdrop = back;
      StormModalStack.push("storm-dialog", function () {
        if (!_openBackdrop) return false;
        finish(false);
        return true;
      });
      okBtn.focus();
    });
  }
  return { open: open, confirm: open, close: close };
})();

const StormCombobox = (function () {
  function mount(host, opts) {
    if (!host) return null;
    const o = opts || {};
    const items = Array.isArray(o.items) ? o.items : [];
    let selected = o.value || (items[0] && items[0].value) || "";
    host.classList.add("storm-combobox");
    host.replaceChildren();
    const btn = document.createElement("button");
    btn.type = "button";
    btn.className = "storm-combobox-btn";
    btn.setAttribute("aria-haspopup", "listbox");
    btn.setAttribute("aria-expanded", "false");
    const labelSpan = document.createElement("span");
    const caret = document.createElement("span");
    caret.textContent = "v";
    btn.appendChild(labelSpan);
    btn.appendChild(caret);
    const pop = document.createElement("div");
    pop.className = "storm-combobox-pop";
    pop.hidden = true;
    const search = document.createElement("input");
    search.type = "text";
    search.className = "storm-combobox-search";
    search.placeholder = o.placeholder || "Поиск...";
    const list = document.createElement("div");
    list.className = "storm-combobox-list";
    list.setAttribute("role", "listbox");
    pop.appendChild(search);
    pop.appendChild(list);
    host.appendChild(btn);
    host.appendChild(pop);

    function syncLabel() {
      const found = items.find(function (x) { return x.value === selected; });
      labelSpan.textContent = found ? found.label : (o.placeholder || "Выбор...");
    }
    function renderList(filter) {
      const q = String(filter || "").trim().toLowerCase();
      list.replaceChildren();
      items.filter(function (x) { return !q || x.label.toLowerCase().includes(q); }).forEach(function (x) {
        const opt = document.createElement("button");
        opt.type = "button";
        opt.className = "storm-combobox-opt" + (x.value === selected ? " is-active" : "");
        opt.setAttribute("role", "option");
        opt.textContent = x.label;
        opt.addEventListener("click", function () {
          selected = x.value;
          syncLabel();
          pop.hidden = true;
          btn.setAttribute("aria-expanded", "false");
          if (typeof o.onChange === "function") o.onChange(selected, x);
        });
        list.appendChild(opt);
      });
    }
    btn.addEventListener("click", function () {
      const next = pop.hidden;
      pop.hidden = !next;
      btn.setAttribute("aria-expanded", next ? "true" : "false");
      if (next) {
        StormModalStack.push("storm-combobox-" + (host.id || "anon"), function () {
          if (pop.hidden) return false;
          pop.hidden = true;
          btn.setAttribute("aria-expanded", "false");
          return true;
        });
        renderList(""); search.value = ""; search.focus();
      } else {
        StormModalStack.remove("storm-combobox-" + (host.id || "anon"));
      }
    });
    search.addEventListener("input", function () { renderList(search.value); });
    syncLabel();
    renderList("");
    return { getValue: function () { return selected; }, setValue: function (v) { selected = v; syncLabel(); }, close: function () { pop.hidden = true; } };
  }
  return { mount: mount };
})();

const StormCommandPalette = (function () {
  let _back = null;
  let _commands = [];
  function register(cmds) { _commands = Array.isArray(cmds) ? cmds.slice() : []; }
  function close() {
    StormModalStack.remove("storm-command-palette");
    if (_back && _back.parentNode) _back.parentNode.removeChild(_back);
    _back = null;
  }
  function open(cmds) {
    const src = Array.isArray(cmds) ? cmds : _commands;
    close();
    if (typeof document === "undefined") return;
    _back = document.createElement("div");
    _back.className = "storm-cmdk-backdrop";
    _back.setAttribute("role", "dialog");
    _back.setAttribute("aria-modal", "true");
    _back.setAttribute("aria-label", "Палитра команд");
    const box = document.createElement("div");
    box.className = "storm-cmdk";
    const inp = document.createElement("input");
    inp.type = "text";
    inp.className = "storm-cmdk-input";
    inp.placeholder = "Введите команду (Ctrl+K)...";
    const list = document.createElement("div");
    list.className = "storm-cmdk-list";
    function draw(q) {
      const term = String(q || "").trim().toLowerCase();
      list.replaceChildren();
      src.filter(function (c) { return !term || c.label.toLowerCase().includes(term); }).forEach(function (c) {
        const b = document.createElement("button");
        b.type = "button";
        b.className = "storm-cmdk-item";
        const sp = document.createElement("span");
        sp.textContent = c.label;
        const k = document.createElement("span");
        k.textContent = c.shortcut || "";
        k.style.fontSize = "11px";
        b.appendChild(sp);
        b.appendChild(k);
        b.addEventListener("click", function () {
          close();
          if (typeof c.run === "function") c.run();
        });
        list.appendChild(b);
      });
    }
    inp.addEventListener("input", function () { draw(inp.value); });
    _back.addEventListener("click", function (e) { if (e.target === _back) close(); });
    box.appendChild(inp);
    box.appendChild(list);
    _back.appendChild(box);
    document.body.appendChild(_back);
    StormModalStack.push("storm-command-palette", function () {
      if (!_back) return false;
      close();
      return true;
    });
    draw("");
    inp.focus();
  }
  function isOpen() { return !!_back; }
  return { register: register, open: open, close: close, isOpen: isOpen };
})();

const StormSkeleton = (function () {
  function create(lines) {
    const wrap = document.createElement("div");
    wrap.style.display = "flex";
    wrap.style.flexDirection = "column";
    wrap.style.gap = "8px";
    const n = Number(lines) > 0 ? Number(lines) : 3;
    for (let i = 0; i < n; i += 1) {
      const row = document.createElement("div");
      row.className = "storm-skeleton";
      row.style.width = i === n - 1 ? "64%" : "100%";
      row.style.height = i === 0 ? "18px" : "13px";
      wrap.appendChild(row);
    }
    return wrap;
  }
  return { create: create };
})();

const StormEmptyState = (function () {
  function create(title, desc, actionLabel, onAction) {
    const box = document.createElement("div");
    box.className = "storm-empty-state";
    const h = document.createElement("div");
    h.style.fontWeight = "700";
    h.textContent = title || "Нет данных";
    const p = document.createElement("div");
    p.style.fontSize = "12px";
    p.textContent = desc || "Добавьте элементы или измените фильтр.";
    box.appendChild(h);
    box.appendChild(p);
    if (actionLabel && typeof onAction === "function") {
      const b = document.createElement("button");
      b.type = "button";
      b.className = "st-btn st-btn-primary";
      b.textContent = actionLabel;
      b.addEventListener("click", onAction);
      box.appendChild(b);
    }
    return box;
  }
  return { create: create };
})();

const StormNumberFlow = (function () {
  function animate(el, target, durationMs, decimals) {
    if (!el) return;
    el.classList.add("storm-numflow");
    const end = Number(target) || 0;
    const dec = Number(decimals) || 0;
    if (StormMotion.isReduced()) { el.textContent = fmt(end, dec); return; }
    const start = Number(el.dataset.nfVal || 0);
    const dur = Number(durationMs) > 0 ? Number(durationMs) : 380;
    const t0 = performance.now();
    function tick(now) {
      const p = Math.min(1, (now - t0) / dur);
      const eased = 1 - Math.pow(1 - p, 3);
      const cur = start + (end - start) * eased;
      el.textContent = fmt(cur, dec);
      if (p < 1) requestAnimationFrame(tick);
      else el.dataset.nfVal = String(end);
    }
    requestAnimationFrame(tick);
  }
  return { animate: animate };
})();

const StormTypeRuler = (function () {
  function measure(el) {
    if (!el) return null;
    const cs = getComputedStyle(el);
    return { fontFamily: cs.fontFamily, fontSize: cs.fontSize, fontWeight: cs.fontWeight, lineHeight: cs.lineHeight, width: Math.round(el.getBoundingClientRect().width), height: Math.round(el.getBoundingClientRect().height) };
  }
  return { measure: measure };
})();

/* =========================================================================
   LAW 86 (DEF-040): Legal 152-FZ/GDPR, EULA, Licenses, DMCA, Age, Ad ERID,
   Data Subject Panel, MinTsifry IT Requisites, Help (F1), Tour, WCAG AAA
   ========================================================================= */
const StormConsentLog = (function () {
  const KEY = "storm_consent_log_v1";
  function readAll() {
    try {
      const raw = localStorage.getItem(KEY);
      return raw ? JSON.parse(raw) : [];
    } catch (err) {
      if (typeof console !== "undefined" && console.debug) console.debug("[StormConsentLog:read]", err);
      return [];
    }
  }
  function record(category, granted) {
    const log = readAll();
    const entry = { ts: new Date().toISOString(), category: String(category), granted: !!granted, law: "152-FZ/GDPR" };
    log.push(entry);
    try { localStorage.setItem(KEY, JSON.stringify(log.slice(-50))); } catch (err) {
      if (typeof console !== "undefined" && console.debug) console.debug("[StormConsentLog:write]", err);
    }
    return entry;
  }
  function revokeAll() {
    try { localStorage.setItem(KEY, JSON.stringify([{ ts: new Date().toISOString(), category: "ALL", granted: false, law: "152-FZ/GDPR" }])); } catch (err) {
      if (typeof console !== "undefined" && console.debug) console.debug("[StormConsentLog:revoke]", err);
    }
    return true;
  }
  return { readAll: readAll, record: record, revokeAll: revokeAll, STORAGE_KEY: KEY };
})();

const StormEulaGate = { open: function (text) { return StormDialog.open({ title: "Пользовательское соглашение (EULA)", message: text || "Программное обеспечение предоставляется STORM TEAM. Нажмите Принять для продолжения.", confirmLabel: "Принять", cancelLabel: "Закрыть" }); } };
const StormLicenseViewer = { renderList: function (deps) { return (Array.isArray(deps) ? deps : [{ name: "Century Gothic / System", license: "System" }, { name: "STORM PRISM SSOT", license: "Proprietary STORM TEAM" }]).map(function (d) { return d.name + " - " + d.license; }); } };
const StormDmcaForm = { endpoint: "/legal/dmca", fields: ["holder", "workUrl", "signature", "email"] };
const StormAgeRating = { render: function (rating) { const el = document.createElement("span"); el.className = "storm-age-badge"; el.textContent = String(rating || "12+"); return el; } };
const StormAdLabel = { render: function (erid) { const el = document.createElement("span"); el.className = "storm-ad-label"; el.textContent = "Реклама ERID: " + String(erid || "STORM-DEMO"); return el; } };
const StormDataSubjectPanel = { exportJson: function () { return JSON.stringify({ consents: StormConsentLog.readAll(), exportedAt: new Date().toISOString() }, null, 2); }, requestDelete: function () { StormConsentLog.revokeAll(); return true; } };
const StormItRequisitesCard = {
  get: function () {
    return { organization: "STORM TEAM", standard: "MinTsifry #449 Ready", email: "support@stormgamesworld.ru", site: "stormgamesworld.ru" };
  }
};
const StormContextHelp = { show: function (topic) { return StormToast.show("Справка (F1): " + (topic || "Используйте Ctrl+K для палитры команд и Esc для закрытия окон.")); } };
const StormOnboardingTour = {
  highlight: function (selector) {
    if (typeof document === "undefined") return false;
    document.querySelectorAll(".storm-tour-ring").forEach(function (el) { el.classList.remove("storm-tour-ring"); });
    const target = document.querySelector(selector);
    if (!target) return false;
    target.classList.add("storm-tour-ring");
    setTimeout(function () { target.classList.remove("storm-tour-ring"); }, 2400);
    return true;
  }
};
const StormKeyboardNav = {
  ensureSkipLink: function (targetId) {
    if (typeof document === "undefined" || document.querySelector(".storm-skip-link")) return null;
    const a = document.createElement("a");
    a.className = "storm-skip-link";
    a.href = "#" + (targetId || "mainContent");
    a.textContent = "Перейти к содержимому";
    document.body.insertBefore(a, document.body.firstChild);
    return a;
  }
};
const StormLiveRegion = {
  announce: function (msg) {
    if (typeof document === "undefined") return;
    let r = document.getElementById("stormLiveRegion");
    if (!r) {
      r = document.createElement("div");
      r.id = "stormLiveRegion";
      r.setAttribute("aria-live", "polite");
      r.setAttribute("aria-atomic", "true");
      r.style.cssText = "position:absolute;width:1px;height:1px;overflow:hidden;clip:rect(0,0,0,0);white-space:nowrap;";
      document.body.appendChild(r);
    }
    r.textContent = String(msg || "");
  }
};
const StormDualStatus = {
  render: function (kind, label) {
    const map = { ok: "[OK]", warn: "[!]", err: "[X]", info: "[i]" };
    const k = map[kind] ? kind : "info";
    const sp = document.createElement("span");
    sp.className = "storm-dual-status is-" + k;
    sp.setAttribute("data-dual-status", k);
    sp.textContent = map[k] + " " + String(label || "");
    return sp;
  }
};

/* =========================================================================
   LAW 88 (DEF-042): VirtualList (100k+ rows), WorkerPool, OfflineCache,
   EcoPerf (modal blur>=10px floor!), CrashShield (Error Boundary + Watchdog)
   ========================================================================= */
const StormVirtualList = (function () {
  function mount(host, opts) {
    if (!host) return null;
    const o = opts || {};
    const total = Number(o.totalRows) > 0 ? Number(o.totalRows) : 100000;
    const rowH = Number(o.rowHeight) > 0 ? Number(o.rowHeight) : 32;
    const getRow = typeof o.getRow === "function" ? o.getRow : function (i) {
      return { id: i + 1, title: "STORM запись #" + fmt(i + 1), status: (i % 5 === 0) ? "Готово" : "Активно", score: fmt(92 + (i % 80) / 10, 1) + "%" };
    };
    host.className = "storm-vlist";
    host.replaceChildren();
    const head = document.createElement("div");
    head.className = "storm-vlist-head";
    ["Код", "Название", "Статус", "Оценка"].forEach(function (t) {
      const c = document.createElement("div");
      c.textContent = t;
      head.appendChild(c);
    });
    const vp = document.createElement("div");
    vp.className = "storm-vlist-viewport";
    const spacer = document.createElement("div");
    spacer.className = "storm-vlist-spacer";
    spacer.style.height = (total * rowH) + "px";
    vp.appendChild(spacer);
    host.appendChild(head);
    host.appendChild(vp);

    let lastDomCount = 0;
    function draw() {
      const scrollTop = vp.scrollTop;
      const viewH = vp.clientHeight || 240;
      const first = Math.max(0, Math.floor(scrollTop / rowH) - 2);
      const count = Math.ceil(viewH / rowH) + 5;
      const last = Math.min(total - 1, first + count);
      const frag = document.createDocumentFragment();
      for (let i = first; i <= last; i += 1) {
        const d = getRow(i);
        const row = document.createElement("div");
        row.className = "storm-vlist-row";
        row.style.top = (i * rowH) + "px";
        const c1 = document.createElement("div"); c1.textContent = fmt(d.id);
        const c2 = document.createElement("div"); c2.className = "is-title"; c2.textContent = d.title;
        const c3 = document.createElement("div"); c3.textContent = d.status;
        const c4 = document.createElement("div"); c4.textContent = d.score;
        row.appendChild(c1); row.appendChild(c2); row.appendChild(c3); row.appendChild(c4);
        frag.appendChild(row);
      }
      spacer.replaceChildren();
      spacer.appendChild(frag);
      lastDomCount = spacer.children.length;
      if (typeof o.onRender === "function") o.onRender({ total: total, domNodes: lastDomCount, first: first, last: last });
    }
    vp.addEventListener("scroll", function () { requestAnimationFrame(draw); }, { passive: true });
    draw();
    return { refresh: draw, getStats: function () { return { total: total, domNodes: lastDomCount }; } };
  }
  return { mount: mount };
})();

const StormWorkerPool = (function () {
  function runInline(fnBody, payload) {
    return new Promise(function (resolve, reject) {
      if (typeof Worker === "undefined" || typeof Blob === "undefined") {
        reject(new Error("Worker API unavailable"));
        return;
      }
      const src = "self.onmessage=function(e){try{var res=(" + fnBody + ")(e.data);self.postMessage({ok:true,res:res});}catch(err){self.postMessage({ok:false,err:String(err)});}};";
      const blob = new Blob([src], { type: "text/javascript" });
      const url = URL.createObjectURL(blob);
      const w = new Worker(url);
      w.onmessage = function (e) {
        URL.revokeObjectURL(url);
        w.terminate();
        if (e.data && e.data.ok) resolve(e.data.res);
        else reject(new Error((e.data && e.data.err) || "Worker error"));
      };
      w.onerror = function (err) {
        URL.revokeObjectURL(url);
        w.terminate();
        reject(err);
      };
      w.postMessage(payload);
    });
  }
  return { runInline: runInline };
})();

const StormOfflineCache = (function () {
  const mem = new Map();
  function set(key, value, etag) { mem.set(String(key), { value: value, etag: etag || null, ts: Date.now() }); }
  function get(key) { return mem.get(String(key)) || null; }
  function clear() { mem.clear(); }
  return { set: set, get: get, clear: clear };
})();

const StormEcoPerf = (function () {
  let _tier = "full";
  const MIN_MODAL_BLUR_PX = 10;
  function setTier(tier) {
    const allowed = ["full", "balanced", "eco"];
    _tier = allowed.indexOf(tier) >= 0 ? tier : "full";
    if (typeof document !== "undefined") {
      document.documentElement.setAttribute("data-eco-perf", _tier);
    }
    return { tier: _tier, modalBlurMinPx: MIN_MODAL_BLUR_PX };
  }
  function getTier() { return _tier; }
  function getModalBlurFloorPx() { return MIN_MODAL_BLUR_PX; }
  return { setTier: setTier, getTier: getTier, getModalBlurFloorPx: getModalBlurFloorPx, MIN_MODAL_BLUR_PX: MIN_MODAL_BLUR_PX };
})();

const StormCrashShield = (function () {
  let _installed = false;
  let _safeMode = false;
  const _events = [];
  function record(kind, msg) {
    const clean = String(msg || "").replace(/([A-Za-z]:\\Users\\[^\\]+)/gi, "<USER_HOME>").slice(0, 220);
    _events.push({ ts: new Date().toISOString(), kind: kind, msg: clean });
    if (_events.length > 40) _events.shift();
  }
  function install() {
    if (_installed || typeof window === "undefined") return;
    _installed = true;
    window.addEventListener("error", function (ev) { record("error", ev && ev.message); });
    window.addEventListener("unhandledrejection", function (ev) { record("rejection", ev && ev.reason); });
  }
  function setSafeMode(flag) { _safeMode = !!flag; if (typeof document !== "undefined") document.documentElement.setAttribute("data-safe-mode", _safeMode ? "1" : "0"); return _safeMode; }
  function isSafeMode() { return _safeMode; }
  function exportDiagnostics() { return JSON.stringify({ preset: "STORM PRISM", version: "5.0.0", safeMode: _safeMode, events: _events.slice() }, null, 2); }
  function saveAtomic(key, obj) {
    try {
      const payload = JSON.stringify(obj);
      localStorage.setItem(key + ".tmp", payload);
      localStorage.setItem(key, payload);
      localStorage.removeItem(key + ".tmp");
      return true;
    } catch (err) {
      if (typeof console !== "undefined" && console.debug) console.debug("[StormCrashShield:save]", err);
      return false;
    }
  }
  return { install: install, record: record, setSafeMode: setSafeMode, isSafeMode: isSafeMode, exportDiagnostics: exportDiagnostics, saveAtomic: saveAtomic, FREEZE_WATCHDOG_MS: 250 };
})();

  const _stormPrismApi = {
    DESIGN_SYSTEM_NAME: 'STORM PRISM',
    DESIGN_SYSTEM_VERSION: '5.0.0',
    DESIGN_BADGE_TEXT: 'STORM PRISM',
    DEFAULT_THEME_ID: 't03',
    DEFAULT_THEME_NAME: 'STORM MIDNIGHT',
    DEFAULT_INSTALLER_THEME: 'STORM MIDNIGHT',
    DEFAULT_ICON_PACK: 'studio_3d',
    OPTICAL_DOT_GRID_STEP_PX: 22,
    version: '5.0.0',
    preset: 'STORM PRISM',
    legacySovereignPreset: 'STORM PRISM',
    legacyPredecessorPreset: 'STORM MONOLITH',
    legacyHyperionPreset: 'STORM HYPERION 2026',
    HOTKEY_CATALOG: HOTKEY_CATALOG,
    isTypingTarget: isTypingTarget,
    isFullscreen: isFullscreen,
    toggleFullscreen: toggleFullscreen,
    exitFullscreen: exitFullscreen,
    bindStormHotkeys: bindStormHotkeys,
    isWebBrowser: isWebBrowser,
    OPTIONAL_FEATURES: OPTIONAL_FEATURES,
    HYP: HYP,
    THEMES: THEMES,
    ACCENTS: ACCENTS,
    STRUCTURES: STRUCTURES,
    ICON_PACKS: ICON_PACKS,
    PROGRAM_ICON_CATALOG: PROGRAM_ICON_CATALOG,
    APP_ICON_STYLE: "studio_sculpture_3d",
    APP_ICON_STYLE_NAME: "Студийная 3D-скульптура (STORM MONOLITH)",
    VIEW_MODES: VIEW_MODES,
    SNAP_ZONES: SNAP_ZONES,
    fmt: fmt,
    iconSvg: iconSvg,
    renderOdometer: renderOdometer,
    playUiTone: playUiTone,
    startHypEngines: startHypEngines,
    stopHypEngines: stopHypEngines,
    StudioTactile: StudioTactile,
    ContextMenu: StormContextMenu,
    PlatformIcons: StormPlatformIcons,
    LanguageFlags: StormLanguageFlags,
    VersionBadge: StormVersionBadge,
    CookieConsent: StormCookieConsent,
    LegalFooter: StormLegalFooter,
    SiteShield: StormSiteShield,
    PrismIcons: StormPrismIcons,
    SovereignIcons: StormPrismIcons,
    MonolithIcons: StormPrismIcons,
    Motion: StormMotion,
    Tooltip: StormTooltip,
    Combobox: StormCombobox,
    Dialog: StormDialog,
    CommandPalette: StormCommandPalette,
    Toast: StormToast,
    Skeleton: StormSkeleton,
    EmptyState: StormEmptyState,
    NumberFlow: StormNumberFlow,
    TypeRuler: StormTypeRuler,
    ConsentLog: StormConsentLog,
    EulaGate: StormEulaGate,
    LicenseViewer: StormLicenseViewer,
    DmcaForm: StormDmcaForm,
    AgeRating: StormAgeRating,
    AdLabel: StormAdLabel,
    DataSubjectPanel: StormDataSubjectPanel,
    ItRequisitesCard: StormItRequisitesCard,
    ContextHelp: StormContextHelp,
    OnboardingTour: StormOnboardingTour,
    KeyboardNav: StormKeyboardNav,
    LiveRegion: StormLiveRegion,
    DualStatus: StormDualStatus,
    SafeHtml: StormSafeHtml,
    IntegrityGuard: StormIntegrityGuard,
    DlpWatermark: StormDlpWatermark,
    ClipboardGuard: StormClipboardGuard,
    SessionLock: StormSessionLock,
    ChecksumBadge: StormChecksumBadge,
    EdgeShield: StormEdgeShield,
    VirtualList: StormVirtualList,
    WorkerPool: StormWorkerPool,
    OfflineCache: StormOfflineCache,
    EcoPerf: StormEcoPerf,
    CrashShield: StormCrashShield,
    ModalStack: StormModalStack,
    LivePreview: StormLivePreview
  };
  globalScope.STORM_PRISM = _stormPrismApi;
  globalScope.StormPrism = _stormPrismApi;
  globalScope.STORM_SOVEREIGN = _stormPrismApi;
  globalScope.STORM_MONOLITH = _stormPrismApi;
  globalScope.STORM_HYPERION_2026 = _stormPrismApi;
  globalScope.StormSovereign = _stormPrismApi;
  globalScope.StormMonolith = _stormPrismApi;
  globalScope.StormHyperion2026 = _stormPrismApi;
  globalScope.StormStudioTactile = StudioTactile;
  globalScope.StormContextMenu = StormContextMenu;
  globalScope.StormPlatformIcons = StormPlatformIcons;
  globalScope.StormLanguageFlags = StormLanguageFlags;
  globalScope.StormVersionBadge = StormVersionBadge;
  globalScope.StormCookieConsent = StormCookieConsent;
  globalScope.StormLegalFooter = StormLegalFooter;
  globalScope.StormSiteShield = StormSiteShield;
  globalScope.StormPrismIcons = StormPrismIcons;
  globalScope.StormSovereignIcons = StormPrismIcons;
  globalScope.StormMonolithIcons = StormPrismIcons;
  globalScope.StormTooltip = StormTooltip;
  globalScope.StormCombobox = StormCombobox;
  globalScope.StormDialog = StormDialog;
  globalScope.StormCommandPalette = StormCommandPalette;
  globalScope.StormToast = StormToast;
  globalScope.StormSkeleton = StormSkeleton;
  globalScope.StormEmptyState = StormEmptyState;
  globalScope.StormMotion = StormMotion;
  globalScope.StormNumberFlow = StormNumberFlow;
  globalScope.StormTypeRuler = StormTypeRuler;
  globalScope.StormConsentLog = StormConsentLog;
  globalScope.StormEulaGate = StormEulaGate;
  globalScope.StormLicenseViewer = StormLicenseViewer;
  globalScope.StormDmcaForm = StormDmcaForm;
  globalScope.StormAgeRating = StormAgeRating;
  globalScope.StormAdLabel = StormAdLabel;
  globalScope.StormDataSubjectPanel = StormDataSubjectPanel;
  globalScope.StormItRequisitesCard = StormItRequisitesCard;
  globalScope.StormContextHelp = StormContextHelp;
  globalScope.StormOnboardingTour = StormOnboardingTour;
  globalScope.StormKeyboardNav = StormKeyboardNav;
  globalScope.StormLiveRegion = StormLiveRegion;
  globalScope.StormDualStatus = StormDualStatus;
  globalScope.StormSafeHtml = StormSafeHtml;
  globalScope.StormIntegrityGuard = StormIntegrityGuard;
  globalScope.StormDlpWatermark = StormDlpWatermark;
  globalScope.StormClipboardGuard = StormClipboardGuard;
  globalScope.StormSessionLock = StormSessionLock;
  globalScope.StormChecksumBadge = StormChecksumBadge;
  globalScope.StormEdgeShield = StormEdgeShield;
  globalScope.StormVirtualList = StormVirtualList;
  globalScope.StormWorkerPool = StormWorkerPool;
  globalScope.StormOfflineCache = StormOfflineCache;
  globalScope.StormEcoPerf = StormEcoPerf;
  globalScope.StormCrashShield = StormCrashShield;
  globalScope.StormModalStack = StormModalStack;
  globalScope.StormLivePreview = StormLivePreview;
  if (typeof globalScope.registerEscapeHandler !== "function") {
    globalScope.registerEscapeHandler = function (id, fn) { StormModalStack.push(id, fn); };
  }
  if (typeof globalScope.unregisterEscapeHandler !== "function") {
    globalScope.unregisterEscapeHandler = function (id) { StormModalStack.remove(id); };
  }
  try { StormModalStack.installGlobalEscapeListener(); } catch (err) { void err; }
})(typeof window !== 'undefined' ? window : globalThis);
