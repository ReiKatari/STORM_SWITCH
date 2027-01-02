// SPDX-FileCopyrightText: Copyright 2026 STORM TEAM
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QColor>
#include <QIcon>
#include <QPixmap>
#include <QString>

namespace StormIcons {

enum class IconId {
    // Status bar section icons (U-01)
    SecControls,
    SecAddons,
    SecRender,
    SecGraphics,
    SecAstc,
    SecMode,
    SecSystem,
    SecNetwork,

    // Status bar pills & telemetry (U-02, U-05, U-06)
    Gamepad,
    Mods,
    Cheats,
    Vulkan,
    OpenGL,
    GpuAccuracy,
    UpscaleFilter,
    ResolutionScale,
    AntiAliasing,
    AstcDecode,
    AstcRecompress,
    Docked,
    Handheld,
    SpeedLimit,
    VolumeHigh,
    VolumeLow,
    VolumeMute,
    Firmware,
    NetworkOnline,
    NetworkOffline,
    FpsMeter,
    Frametime,
    RamChip,
    CustomizeGear,
    Refresh,
    MouseCursor,

    // Settings sidebar & tabs (U-09)
    CatGeneral,
    CatSystem,
    CatCpu,
    CatGraphics,
    CatAudio,
    CatControls,
    CatFilesystem,
    CatWeb,
    CatDebug,
    TabHotkeys,
    TabUi,
    TabAdvanced,
    TabProfiles,
    TabShaders,
    TabAmiibo,

    // Theme replacement icons (U-07)
    Checked,
    Failed,
    NoAvatar,
    PlusFolder,
    Lock,
    Chip,

    // UI widgets, search, translator, dialogs, menus (U-08, U-11, U-12)
    Search,
    ClearClose,
    ViewList,
    ViewGrid,
    TranslateGlobe,
    BoltLightning,
    TagLabel,
    PublisherBuilding,
    PackageBox,
    UpdateArrow,
    Play,
    Pause,
    Stop,
    Folder,
    SaveDisk,
    CloudSync,
    ShieldCheck,
    DownloadArrow,
    TrashDelete,
    InfoCircle,
    WarningTriangle,
    StarFavorite,
    KeyLock,
    Camera,
    TerminalLog,
    Sliders,

    // Unique tab, player & toolbar icons (STORM PRISM 5.0.0)
    Player1,
    Player2,
    Player3,
    Player4,
    Player5,
    Player6,
    Player7,
    Player8,
    AutoTuneWand,
    PresetProfiles,
    TabApplets,
    TabGeneral,
    TabSystemClock,
    TabGraphicsMain,
    TabExtensions,
    TabInputAdvanced,
    TabCpuDebug,
    TabDebugLog,
    GuideBook,
    HelpQuestion,
    QuickOverlay,
    RecordVideo,
    InstantReplay,
    BottleneckGraph,
    AiTranslator,

    // Theme-recolorable UI arrows (W-03, W-04)
    ArrowDown,
    ArrowUp,
};

/// Returns the canonical SVG resource key (without `.svg`) for an IconId.
QString KeyFor(IconId id);

/// Returns a HiDPI-aware vector QIcon backed by StormSvgIconEngine and QPixmapCache.
QIcon Get(IconId id, int logical_size = 18);

/// Returns a HiDPI-aware vector QIcon with optional accent token replacement ({{ACCENT}}).
QIcon GetTinted(IconId id, const QColor& accent, int logical_size = 18);

/// Returns a HiDPI-aware vector QIcon by resource key name (falls back to InfoCircle if unknown).
QIcon FromName(const QString& key, int logical_size = 18, const QColor& accent = QColor());

/// Renders a crisp HiDPI QPixmap for QLabel/QPainter consumers (dpr <= 0 auto-detects screen DPR).
QPixmap GetPixmap(IconId id, int logical_size = 18, qreal dpr = 0.0, const QColor& accent = QColor());

/// Writes (and caches on disk) a themed PNG arrow for QSS `image: url(...)` in QComboBox / QSpinBox.
/// Returns a forward-slash filesystem path safe to embed inside QSS `url(...)`.
QString GetThemedArrowPath(const QColor& color, bool up = false, int px_size = 24);

/// Clears the in-memory QPixmapCache entries created by StormIcons (call on theme changes).
void ClearCache();

} // namespace StormIcons
