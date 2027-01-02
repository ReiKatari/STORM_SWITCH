#include "storm_switch/common/storm_design_engine.h"
#include "storm_switch/common/storm_theme.h"
#include "storm_switch/configuration/storm_ui_structure_helper.h"
#include "qt_common/config/setting_conflicts.h"
// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2016 Citra Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <memory>
#include <QTabBar>
#include <QGraphicsDropShadowEffect>
#include <QMessageBox>
#include <QScreen>
#include <QGuiApplication>
#include <QScrollArea>
#include <QLineEdit>
#include <QComboBox>
#include <QCheckBox>
#include <QGroupBox>
#include <QFontMetrics>
#include <QLabel>
#include <QListWidget>
#include <QKeyEvent>
#include <QTimer>
#include <QScrollBar>
#include <QStyle>
#include "common/cpu_features.h"
#include "common/memory_detect.h"
#ifdef _WIN32
#undef LoadString
#endif
#include "common/logging.h"
#include "common/settings.h"
#include "common/settings_enums.h"
#include "core/core.h"
#include "qt_common/config/uisettings.h"
#include "qt_common/util/vk.h"
#undef LoadString
#include "ui_configure.h"
#include "storm_switch/configuration/configure_applets.h"
#include "storm_switch/configuration/configure_audio.h"
#include "storm_switch/configuration/configure_cpu.h"
#include "storm_switch/configuration/configure_debug_tab.h"
#include "storm_switch/configuration/configure_dialog.h"
#include "storm_switch/settings_profiles_dialog.h"
#include "storm_switch/game_fix_dialog.h"
#include "storm_switch/configuration/configure_filesystem.h"
#include "storm_switch/configuration/configure_general.h"
#include "storm_switch/configuration/configure_graphics.h"
#include "storm_switch/configuration/configure_graphics_advanced.h"
#include "storm_switch/configuration/configure_graphics_extensions.h"
#include "storm_switch/configuration/configure_hotkeys.h"
#include "storm_switch/configuration/configure_input.h"
#include "storm_switch/configuration/configure_input_player.h"
#include "storm_switch/configuration/configure_network.h"
#include "storm_switch/configuration/configure_profile_manager.h"
#include "storm_switch/configuration/configure_system.h"
#include "storm_switch/configuration/configure_ui.h"
#include "storm_switch/configuration/configure_web.h"
#include "storm_switch/configuration/shared_widget.h"

#include "storm_switch/common/storm_icons.h"
#include "storm_switch/common/storm_lang.h"

static QIcon GetIconForTab(const QString& accessible_name) {
    if (accessible_name == QStringLiteral("General"))
        return StormIcons::Get(StormIcons::IconId::TabGeneral, 20);
    if (accessible_name == QStringLiteral("Hotkeys"))
        return StormIcons::Get(StormIcons::IconId::TabHotkeys, 20);
    if (accessible_name == QStringLiteral("UI") || accessible_name == QStringLiteral("Game List"))
        return StormIcons::Get(StormIcons::IconId::TabUi, 20);
    if (accessible_name == QStringLiteral("Web"))
        return StormIcons::Get(StormIcons::IconId::CatWeb, 20);
    if (accessible_name == QStringLiteral("Debug"))
        return StormIcons::Get(StormIcons::IconId::TabDebugLog, 20);
    if (accessible_name == QStringLiteral("System"))
        return StormIcons::Get(StormIcons::IconId::TabSystemClock, 20);
    if (accessible_name == QStringLiteral("Profiles"))
        return StormIcons::Get(StormIcons::IconId::TabProfiles, 20);
    if (accessible_name == QStringLiteral("Filesystem"))
        return StormIcons::Get(StormIcons::IconId::CatFilesystem, 20);
    if (accessible_name == QStringLiteral("Applets"))
        return StormIcons::Get(StormIcons::IconId::TabApplets, 20);
    if (accessible_name == QStringLiteral("CPU"))
        return StormIcons::Get(StormIcons::IconId::CatCpu, 20);
    if (accessible_name == QStringLiteral("Graphics"))
        return StormIcons::Get(StormIcons::IconId::TabGraphicsMain, 20);
    if (accessible_name == QStringLiteral("Advanced") || accessible_name == QStringLiteral("GraphicsAdvanced"))
        return StormIcons::Get(StormIcons::IconId::TabAdvanced, 20);
    if (accessible_name == QStringLiteral("Extensions") || accessible_name == QStringLiteral("GraphicsExtra"))
        return StormIcons::Get(StormIcons::IconId::TabExtensions, 20);
    if (accessible_name == QStringLiteral("Audio"))
        return StormIcons::Get(StormIcons::IconId::CatAudio, 20);
    if (accessible_name == QStringLiteral("Network"))
        return StormIcons::Get(StormIcons::IconId::SecNetwork, 20);
    if (accessible_name == QStringLiteral("Controls") || accessible_name == QStringLiteral("Input"))
        return StormIcons::Get(StormIcons::IconId::TabInputAdvanced, 20);
    if (accessible_name == QStringLiteral("Input Profiles"))
        return StormIcons::Get(StormIcons::IconId::PresetProfiles, 20);
    if (accessible_name == QStringLiteral("Add-Ons"))
        return StormIcons::Get(StormIcons::IconId::SecAddons, 20);
    if (accessible_name == QStringLiteral("GameBanana Mods"))
        return StormIcons::Get(StormIcons::IconId::Mods, 20);
    if (accessible_name == QStringLiteral("Amiibo"))
        return StormIcons::Get(StormIcons::IconId::TabAmiibo, 20);
    if (accessible_name == QStringLiteral("Cheats"))
        return StormIcons::Get(StormIcons::IconId::Cheats, 20);
    if (accessible_name == QStringLiteral("Player 1")) return StormIcons::Get(StormIcons::IconId::Player1, 20);
    if (accessible_name == QStringLiteral("Player 2")) return StormIcons::Get(StormIcons::IconId::Player2, 20);
    if (accessible_name == QStringLiteral("Player 3")) return StormIcons::Get(StormIcons::IconId::Player3, 20);
    if (accessible_name == QStringLiteral("Player 4")) return StormIcons::Get(StormIcons::IconId::Player4, 20);
    if (accessible_name == QStringLiteral("Player 5")) return StormIcons::Get(StormIcons::IconId::Player5, 20);
    if (accessible_name == QStringLiteral("Player 6")) return StormIcons::Get(StormIcons::IconId::Player6, 20);
    if (accessible_name == QStringLiteral("Player 7")) return StormIcons::Get(StormIcons::IconId::Player7, 20);
    if (accessible_name == QStringLiteral("Player 8")) return StormIcons::Get(StormIcons::IconId::Player8, 20);
    if (accessible_name.startsWith(QStringLiteral("Player ")))
        return StormIcons::Get(StormIcons::IconId::Gamepad, 20);
    return StormIcons::Get(StormIcons::IconId::CustomizeGear, 20);
}

static QString GetLocalizedTabText(const QString& accessible_name) {
    if (accessible_name == QStringLiteral("General"))
        return StormLang(QStringLiteral("Общие"), QStringLiteral("General"), QStringLiteral("Allgemein"), QStringLiteral("Général"), QStringLiteral("通用"), QStringLiteral("全般"), QStringLiteral("عام"), QStringLiteral("General"));
    if (accessible_name == QStringLiteral("Hotkeys"))
        return StormLang(QStringLiteral("Горячие клавиши"), QStringLiteral("Hotkeys"), QStringLiteral("Tastenkürzel"), QStringLiteral("Raccourcis"), QStringLiteral("快捷键"), QStringLiteral("ショートカット"), QStringLiteral("مفاتيح الاختصار"), QStringLiteral("Atajos de teclado"));
    if (accessible_name == QStringLiteral("UI") || accessible_name == QStringLiteral("Game List"))
        return StormLang(QStringLiteral("Интерфейс"), QStringLiteral("Interface"), QStringLiteral("Benutzeroberfläche"), QStringLiteral("Interface"), QStringLiteral("界面"), QStringLiteral("インターフェース"), QStringLiteral("الواجهة"), QStringLiteral("Interfaz"));
    if (accessible_name == QStringLiteral("Web"))
        return StormLang(QStringLiteral("Веб"), QStringLiteral("Web"), QStringLiteral("Web"), QStringLiteral("Web"), QStringLiteral("网络服务"), QStringLiteral("Web"), QStringLiteral("الويب"), QStringLiteral("Web"));
    if (accessible_name == QStringLiteral("Debug"))
        return StormLang(QStringLiteral("Отладка"), QStringLiteral("Debug"), QStringLiteral("Debug"), QStringLiteral("Débogage"), QStringLiteral("调试"), QStringLiteral("デバッグ"), QStringLiteral("تصحيح الأخطاء"), QStringLiteral("Depuración"));
    if (accessible_name == QStringLiteral("System"))
        return StormLang(QStringLiteral("Система"), QStringLiteral("System"), QStringLiteral("System"), QStringLiteral("Système"), QStringLiteral("系统"), QStringLiteral("システム"), QStringLiteral("النظام"), QStringLiteral("Sistema"));
    if (accessible_name == QStringLiteral("Profiles"))
        return StormLang(QStringLiteral("Профили"), QStringLiteral("Profiles"), QStringLiteral("Profile"), QStringLiteral("Profils"), QStringLiteral("用户配置"), QStringLiteral("プロフィール"), QStringLiteral("الملفات الشخصية"), QStringLiteral("Perfiles"));
    if (accessible_name == QStringLiteral("Filesystem"))
        return StormLang(QStringLiteral("Файловая система"), QStringLiteral("Filesystem"), QStringLiteral("Dateisystem"), QStringLiteral("Système de fichiers"), QStringLiteral("文件系统"), QStringLiteral("ファイルシステム"), QStringLiteral("نظام الملفات"), QStringLiteral("Sistema de archivos"));
    if (accessible_name == QStringLiteral("Applets"))
        return StormLang(QStringLiteral("Апплеты"), QStringLiteral("Applets"), QStringLiteral("Applets"), QStringLiteral("Applets"), QStringLiteral("小程序"), QStringLiteral("アプレット"), QStringLiteral("البريمجات"), QStringLiteral("Applets"));
    if (accessible_name == QStringLiteral("CPU"))
        return StormLang(QStringLiteral("ЦП"), QStringLiteral("CPU"), QStringLiteral("CPU"), QStringLiteral("CPU"), QStringLiteral("CPU"), QStringLiteral("CPU"), QStringLiteral("المعالج"), QStringLiteral("CPU"));
    if (accessible_name == QStringLiteral("Graphics"))
        return StormLang(QStringLiteral("Основное"), QStringLiteral("Main"), QStringLiteral("Standard"), QStringLiteral("Principal"), QStringLiteral("基础"), QStringLiteral("基本"), QStringLiteral("أساسي"), QStringLiteral("Básico"));
    if (accessible_name == QStringLiteral("Advanced") || accessible_name == QStringLiteral("GraphicsAdvanced"))
        return StormLang(QStringLiteral("Расширенное"), QStringLiteral("Advanced"), QStringLiteral("Erweitert"), QStringLiteral("Avancé"), QStringLiteral("高级"), QStringLiteral("高度な設定"), QStringLiteral("متقدم"), QStringLiteral("Avanzado"));
    if (accessible_name == QStringLiteral("Extensions") || accessible_name == QStringLiteral("GraphicsExtra"))
        return StormLang(QStringLiteral("Хаки и расширения"), QStringLiteral("Hacks and Extensions"), QStringLiteral("Hacks und Erweiterungen"), QStringLiteral("Hacks et extensions"), QStringLiteral("Hacks 与扩展"), QStringLiteral("ハックと拡張機能"), QStringLiteral("القرصنة والملحقات"), QStringLiteral("Hacks y extensiones"));
    if (accessible_name == QStringLiteral("Audio"))
        return StormLang(QStringLiteral("Аудио"), QStringLiteral("Audio"), QStringLiteral("Audio"), QStringLiteral("Audio"), QStringLiteral("音频"), QStringLiteral("オーディオ"), QStringLiteral("الصوت"), QStringLiteral("Audio"));
    if (accessible_name == QStringLiteral("Network"))
        return StormLang(QStringLiteral("Сеть"), QStringLiteral("Network"), QStringLiteral("Netzwerk"), QStringLiteral("Réseau"), QStringLiteral("网络"), QStringLiteral("ネットワーク"), QStringLiteral("الشبكة"), QStringLiteral("Red"));
    if (accessible_name == QStringLiteral("Controls") || accessible_name == QStringLiteral("Input"))
        return StormLang(QStringLiteral("Управление"), QStringLiteral("Controls"), QStringLiteral("Steuerung"), QStringLiteral("Commandes"), QStringLiteral("控制"), QStringLiteral("操作"), QStringLiteral("التحكم"), QStringLiteral("Controles"));
    if (accessible_name == QStringLiteral("Input Profiles"))
        return StormLang(QStringLiteral("Профили ввода"), QStringLiteral("Input Profiles"), QStringLiteral("Eingabeprofile"), QStringLiteral("Profils d'entrée"), QStringLiteral("输入配置"), QStringLiteral("入力プロファイル"), QStringLiteral("ملفات التحكم"), QStringLiteral("Perfiles de entrada"));
    if (accessible_name == QStringLiteral("Add-Ons"))
        return StormLang(QStringLiteral("Дополнения"), QStringLiteral("Add-Ons"), QStringLiteral("Add-Ons"), QStringLiteral("Extensions"), QStringLiteral("附加组件"), QStringLiteral("アドオン"), QStringLiteral("الإضافات"), QStringLiteral("Complementos"));
    if (accessible_name == QStringLiteral("GameBanana Mods"))
        return StormLang(QStringLiteral("Моды GameBanana"), QStringLiteral("GameBanana Mods"), QStringLiteral("GameBanana-Mods"), QStringLiteral("Mods GameBanana"), QStringLiteral("GameBanana 模组"), QStringLiteral("GameBanana Mod"), QStringLiteral("تعديلات GameBanana"), QStringLiteral("Mods de GameBanana"));
    if (accessible_name == QStringLiteral("Amiibo"))
        return StormLang(QStringLiteral("Amiibo"), QStringLiteral("Amiibo"), QStringLiteral("Amiibo"), QStringLiteral("Amiibo"), QStringLiteral("Amiibo"), QStringLiteral("Amiibo"), QStringLiteral("Amiibo"), QStringLiteral("Amiibo"));
    if (accessible_name == QStringLiteral("Cheats"))
        return StormLang(QStringLiteral("Читы"), QStringLiteral("Cheats"), QStringLiteral("Cheats"), QStringLiteral("Triche"), QStringLiteral("作弊码"), QStringLiteral("チート"), QStringLiteral("الغش"), QStringLiteral("Trucos"));
    return accessible_name;
}
#include "storm_switch/hotkeys.h"

ConfigureDialog::ConfigureDialog(QWidget* parent, HotkeyRegistry& registry_,
                                 InputCommon::InputSubsystem* input_subsystem,
                                 std::vector<VkDeviceInfo::Record>& vk_device_records,
                                 Core::System& system_, bool enable_web_config)
    : QDialog(parent), ui{std::make_unique<Ui::ConfigureDialog>()}, registry(registry_),
      system{system_},
      builder{std::make_unique<ConfigurationShared::Builder>(this, !system_.IsPoweredOn())},
      vk_records{vk_device_records},
      m_input_subsystem{input_subsystem},
      m_enable_web_config{enable_web_config} {
    Settings::SetConfiguringGlobal(true);
    setUpdatesEnabled(false);

    ui->setupUi(this);
    setProperty("_stormCustomConfigDialog", true);
    setProperty("_stormNoControllerNav", true);
    ui->tabWidget->setIconSize(QSize(20, 20));
    ui->selectorList->setIconSize(QSize(20, 20));

    // Construct ONLY Category 0 (General, UI, Debug) eagerly for instant dialog open;
    // Categories 1..5 (System, Graphics, Audio, Controls, Network/Web) hydrate lazily on demand.
    EnsureCategoryConstructed(0);

    SetConfiguration();
    PopulateSelectionList();
    UpdateSelectorWidth();
    ui->verticalLayout->setContentsMargins(10, 8, 10, 8);
    ui->verticalLayout->setSpacing(6);

    // Unified compact top toolbar: [Quick Search] + [Profiles] + [Auto-Config] in ONE row!
    auto* top_toolbar = new QWidget(this);
    auto* qa_lay = new QHBoxLayout(top_toolbar);
    qa_lay->setContentsMargins(0, 0, 0, 2);
    qa_lay->setSpacing(8);

    m_search_edit = new QLineEdit(top_toolbar);
    m_search_edit->setObjectName(QStringLiteral("SettingsSearchEdit"));
    m_search_edit->setProperty("stormSearchBox", true);
    m_search_edit->setClearButtonEnabled(true);
    m_search_edit->setMinimumHeight(30);
    m_search_edit->setPlaceholderText(StormLang(
        QStringLiteral("Быстрый поиск настройки (например: Vulkan, FSR, звук, память, кадры)..."),
        QStringLiteral("Quick search settings (e.g. Vulkan, FSR, audio, memory, frame)..."),
        QStringLiteral("Einstellungen schnell suchen (z. B. Vulkan, FSR, Audio, Speicher, FPS)..."),
        QStringLiteral("Recherche rapide des paramètres (ex. Vulkan, FSR, audio, mémoire, FPS)..."),
        QStringLiteral("快速搜索设置（例如：Vulkan、FSR、音频、内存、帧率）..."),
        QStringLiteral("設定をクイック検索（例：Vulkan、FSR、オーディオ、メモリ、フレーム）..."),
        QStringLiteral("بحث سريع في الإعدادات (مثل: Vulkan، FSR، الصوت، الذاكرة، الإطارات)..."),
        QStringLiteral("Búsqueda rápida de ajustes (ej.: Vulkan, FSR, audio, memoria, FPS)...")
    ));
    qa_lay->addWidget(m_search_edit, 1);

    m_open_profiles_btn = new QPushButton(StormLangStorm11(
        QStringLiteral("Профили настроек"), QStringLiteral("Settings Profiles"),
        QStringLiteral("Einstellungsprofile"), QStringLiteral("Profils de paramètres"),
        QStringLiteral("设置配置文件"), QStringLiteral("설정 프로필"),
        QStringLiteral("設定プロファイル"), QStringLiteral("Perfiles de ajustes"),
        QStringLiteral("Profili impostazioni"), QStringLiteral("Perfis de configuração"),
        QStringLiteral("सेटिंग्स प्रोफाइल")), top_toolbar);
    m_open_profiles_btn->setObjectName(QStringLiteral("StormQuickProfilesBtn"));
    m_open_profiles_btn->setIcon(StormIcons::Get(StormIcons::IconId::PresetProfiles, 16));
    m_open_profiles_btn->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
    m_open_profiles_btn->setCursor(Qt::PointingHandCursor);
    connect(m_open_profiles_btn, &QPushButton::clicked, this, [this]() {
        SettingsProfilesDialog dlg(this, const_cast<Core::System*>(&system));
        dlg.exec();
        SetConfiguration();
        ConfigurationShared::ReloadAllActiveWidgets();
        ConfigurationShared::NotifyGlobalSettingChanged();
    });
    qa_lay->addWidget(m_open_profiles_btn, 0);

    m_open_autoconfig_btn = new QPushButton(StormLangStorm11(
        QStringLiteral("Авто-настройка"), QStringLiteral("Auto-Config"),
        QStringLiteral("Auto-Konfiguration"), QStringLiteral("Configuration auto"),
        QStringLiteral("自动配置"), QStringLiteral("자동 구성"),
        QStringLiteral("自動設定"), QStringLiteral("Auto-configuración"),
        QStringLiteral("Auto-configurazione"), QStringLiteral("Auto-configuração"),
        QStringLiteral("ऑटो-कॉन्फ़िग")), top_toolbar);
    m_open_autoconfig_btn->setObjectName(QStringLiteral("StormQuickAutoConfigBtn"));
    m_open_autoconfig_btn->setIcon(StormIcons::Get(StormIcons::IconId::AutoTuneWand, 16));
    m_open_autoconfig_btn->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
    m_open_autoconfig_btn->setCursor(Qt::PointingHandCursor);
    connect(m_open_autoconfig_btn, &QPushButton::clicked, this, [this]() {
        GameFixDialog dlg(this, 0, QString(), true, const_cast<Core::System&>(system));
        dlg.Execute();
        SetConfiguration();
        ConfigurationShared::ReloadAllActiveWidgets();
        ConfigurationShared::NotifyGlobalSettingChanged();
    });
    qa_lay->addWidget(m_open_autoconfig_btn, 0);

    ui->verticalLayout->insertWidget(0, top_toolbar);

    m_search_results_list = new QListWidget(this);
    m_search_results_list->setObjectName(QStringLiteral("SettingsSearchResultsList"));
    m_search_results_list->setVisible(false);
    m_search_results_list->setMaximumHeight(210);
    m_search_results_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_search_results_list->setCursor(Qt::PointingHandCursor);
    ui->verticalLayout->insertWidget(1, m_search_results_list);
    m_search_edit->installEventFilter(this);

    m_search_debounce_timer = new QTimer(this);
    m_search_debounce_timer->setSingleShot(true);
    m_search_debounce_timer->setInterval(110);
    connect(m_search_debounce_timer, &QTimer::timeout, this, &ConfigureDialog::RunSearchFilter);

    connect(m_search_edit, &QLineEdit::textChanged, this, &ConfigureDialog::OnSearchTextChanged);
    connect(m_search_results_list, &QListWidget::itemClicked, this, &ConfigureDialog::ActivateSearchResult);
    connect(m_search_results_list, &QListWidget::itemActivated, this, &ConfigureDialog::ActivateSearchResult);

    connect(ui->tabWidget, &QTabWidget::currentChanged, this, [this](int index) {
        if (index != -1 && debug_tab_tab) {
            debug_tab_tab->SetCurrentIndex(0);
        }
    });
    connect(ui->selectorList, &QListWidget::itemSelectionChanged, this,
            &ConfigureDialog::UpdateVisibleTabs);

    if (system.IsPoweredOn()) {
        QPushButton* apply_button = ui->buttonBox->addButton(QDialogButtonBox::Apply);
        connect(apply_button, &QAbstractButton::clicked, this,
                &ConfigureDialog::HandleApplyButtonClicked);
    }

    m_restore_defaults_btn = ui->buttonBox->addButton(StormLangStorm11(
        QStringLiteral("Сбросить настройки"), QStringLiteral("Restore Defaults"),
        QStringLiteral("Standardeinstellungen"), QStringLiteral("Paramètres par défaut"),
        QStringLiteral("恢复默认设置"), QStringLiteral("기본값 복원"),
        QStringLiteral("デフォルトに戻す"), QStringLiteral("Restaurar valores"),
        QStringLiteral("Ripristina predefiniti"), QStringLiteral("Restaurar padrões"),
        QStringLiteral("डिफ़ॉल्ट पुनर्स्थापित करें")
    ), QDialogButtonBox::ActionRole);
    m_restore_defaults_btn->setObjectName(QStringLiteral("RestoreDefaultsButton"));
    m_restore_defaults_btn->setIcon(StormIcons::Get(StormIcons::IconId::Refresh, 16));
    m_restore_defaults_btn->setCursor(Qt::PointingHandCursor);
    connect(m_restore_defaults_btn, &QPushButton::clicked, this, &ConfigureDialog::OnRestoreDefaultsClicked);

    if (auto* cancel_btn = ui->buttonBox->button(QDialogButtonBox::Cancel)) {
        cancel_btn->setProperty("isCancelButton", true);
        cancel_btn->setText(StormCancelText());
        cancel_btn->setCursor(Qt::PointingHandCursor);
    }

    ApplyDesignTheme();

    ui->tabWidget->setMinimumSize(320, 200);
    ui->tabWidget->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    for (auto* sa : findChildren<QScrollArea*>()) {
        sa->setWidgetResizable(true);
        sa->setFrameShape(QFrame::NoFrame);
        sa->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        sa->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        sa->setSizeAdjustPolicy(QAbstractScrollArea::AdjustIgnored);
        sa->setMinimumSize(200, 160);
    }

    ui->selectorList->setCurrentRow(0);

    // Selects the leftmost button on the bottom bar (Cancel as of writing)
    ui->buttonBox->setFocus();

    ConfigurationShared::RegisterReloadCallback(reinterpret_cast<uintptr_t>(this), [this]() {
        if (graphics_tab) {
            graphics_tab->SetConfiguration();
        }
    });

    RetranslateUI();
    setUpdatesEnabled(true);

    setSizeGripEnabled(true);
    QScreen* scr = (parentWidget() && parentWidget()->screen()) ? parentWidget()->screen()
                   : (screen() ? screen() : QGuiApplication::primaryScreen());
    if (scr) {
        const QRect avail = scr->availableGeometry();
        const int max_w = std::max(640, avail.width() - 48);
        const int max_h = std::max(420, avail.height() - 56);
        setMinimumSize(std::min(720, max_w), std::min(440, max_h));
        setMaximumSize(max_w, max_h);

        QWidget* main_win = parentWidget() ? parentWidget()->window() : nullptr;
        const QRect host_rect = (main_win && main_win->isVisible() && !main_win->isMinimized())
                                    ? QRect(main_win->x(), main_win->y(), main_win->width(), main_win->height())
                                    : avail;
        // STORM PRISM Law 80 / DEF-030: exact 90% width x 90% height of main window.
        const int target_w = std::clamp(qRound(host_rect.width() * 0.90), std::min(640, max_w), max_w);
        const int target_h = std::clamp(qRound(host_rect.height() * 0.90), std::min(420, max_h), max_h);
        setMinimumSize(std::min(640, target_w), std::min(420, target_h));
        resize(target_w, target_h);
        move(host_rect.x() + (host_rect.width() - target_w) / 2,
             host_rect.y() + (host_rect.height() - target_h) / 2);
    } else {
        resize(1280, 540);
    }

    StormUI::StructureEngine::ModernizeForm(this);
    StormUI::StructureEngine::InstallEscDismiss(this);

    SetupConflictBanner();
    ConfigurationShared::RegisterGlobalSettingChangeCallback(reinterpret_cast<uintptr_t>(this), [this]() {
        CheckConflicts();
    });
    CheckConflicts();
}

void ConfigureDialog::FinalizeLazyTab(QWidget* tab) {
    if (!tab) return;
    for (auto* sa : tab->findChildren<QScrollArea*>()) {
        sa->setWidgetResizable(true);
        sa->setFrameShape(QFrame::NoFrame);
        sa->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        sa->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        sa->setSizeAdjustPolicy(QAbstractScrollArea::AdjustIgnored);
        sa->setMinimumSize(200, 160);
    }
    StormUI::StructureEngine::ModernizeForm(tab);
    m_search_index_dirty = true;
    const QString active_fnt = property("_stormConfigFont").toString();
    if (!active_fnt.isEmpty()) {
        StormDesign::PropagateFontToWidgetTree(tab, active_fnt);
    }
    for (auto* gb : tab->findChildren<QGroupBox*>()) {
        if (!gb->title().isEmpty()) {
            QFont f = gb->font();
            f.setBold(true);
            const QFontMetrics fm(f);
            const int extra = gb->isCheckable() ? 58 : 38;
            const int needed = fm.horizontalAdvance(gb->title()) + extra;
            if (gb->minimumWidth() < needed) {
                gb->setMinimumWidth(needed);
            }
        }
    }
}

void ConfigureDialog::EnsureCategoryConstructed(int category_index) {
    switch (category_index) {
    case 0:
        if (!general_tab) {
            general_tab = std::make_unique<ConfigureGeneral>(system, nullptr, *builder, this);
            general_tab->SetResetCallback([this] { this->close(); });
            connect(general_tab.get(), &ConfigureGeneral::ExternalContentDirsChanged, this,
                    &ConfigureDialog::ExternalContentDirsChanged);
            FinalizeLazyTab(general_tab.get());
        }
        if (!ui_tab) {
            ui_tab = std::make_unique<ConfigureUi>(system, this);
            connect(ui_tab.get(), &ConfigureUi::LanguageChanged, this, &ConfigureDialog::OnLanguageChanged);
            connect(ui_tab.get(), &ConfigureUi::ThemeChanged, this, &ConfigureDialog::OnThemeChanged);
            connect(ui_tab.get(), &ConfigureUi::FontChanged, this, [this](const QString&) {
                ApplyDesignTheme();
            });
            FinalizeLazyTab(ui_tab.get());
        }
        if (!debug_tab_tab) {
            debug_tab_tab = std::make_unique<ConfigureDebugTab>(system, this);
            FinalizeLazyTab(debug_tab_tab.get());
        }
        break;
    case 1:
        if (!system_tab) {
            system_tab = std::make_unique<ConfigureSystem>(system, nullptr, *builder, this);
            FinalizeLazyTab(system_tab.get());
        }
        if (!cpu_tab) {
            cpu_tab = std::make_unique<ConfigureCpu>(system, nullptr, *builder, this);
            FinalizeLazyTab(cpu_tab.get());
        }
        if (!filesystem_tab) {
            filesystem_tab = std::make_unique<ConfigureFilesystem>(this);
            FinalizeLazyTab(filesystem_tab.get());
        }
        if (!profile_tab) {
            profile_tab = std::make_unique<ConfigureProfileManager>(system, this);
            FinalizeLazyTab(profile_tab.get());
        }
        if (!applets_tab) {
            applets_tab = std::make_unique<ConfigureApplets>(system, nullptr, *builder, this);
            FinalizeLazyTab(applets_tab.get());
        }
        break;
    case 2:
        if (!graphics_advanced_tab) {
            graphics_advanced_tab =
                std::make_unique<ConfigureGraphicsAdvanced>(system, nullptr, *builder, this);
            FinalizeLazyTab(graphics_advanced_tab.get());
        }
        if (!graphics_extensions_tab) {
            graphics_extensions_tab =
                std::make_unique<ConfigureGraphicsExtensions>(system, nullptr, *builder, this);
            FinalizeLazyTab(graphics_extensions_tab.get());
        }
        if (!graphics_tab) {
            graphics_tab = std::make_unique<ConfigureGraphics>(
                system, vk_records,
                [this]() {
                    if (graphics_advanced_tab) {
                        graphics_advanced_tab->ExposeComputeOption();
                    }
                },
                [this](Settings::AspectRatio ratio, Settings::ResolutionSetup setup) {
                    if (ui_tab) {
                        ui_tab->UpdateScreenshotInfo(ratio, setup);
                    }
                },
                nullptr, *builder, this);
            FinalizeLazyTab(graphics_tab.get());
        }
        break;
    case 3:
        if (!audio_tab) {
            audio_tab = std::make_unique<ConfigureAudio>(system, nullptr, *builder, this);
            FinalizeLazyTab(audio_tab.get());
        }
        break;
    case 4:
        if (!hotkeys_tab) {
            hotkeys_tab = std::make_unique<ConfigureHotkeys>(system.HIDCore(), this);
            hotkeys_tab->Populate(registry);
            FinalizeLazyTab(hotkeys_tab.get());
        }
        if (!input_tab) {
            input_tab = std::make_unique<ConfigureInput>(system, this);
            input_tab->Initialize(m_input_subsystem);
            FinalizeLazyTab(input_tab.get());
        }
        break;
    case 5:
        if (!network_tab) {
            network_tab = std::make_unique<ConfigureNetwork>(system, this);
            FinalizeLazyTab(network_tab.get());
        }
        if (!web_tab) {
            web_tab = std::make_unique<ConfigureWeb>(this);
            web_tab->SetWebServiceConfigEnabled(m_enable_web_config);
            FinalizeLazyTab(web_tab.get());
        }
        break;
    default:
        break;
    }
}

void ConfigureDialog::EnsureAllCategoriesConstructed() {
    for (int cat = 0; cat < 6; ++cat) {
        EnsureCategoryConstructed(cat);
    }
}

QList<QWidget*> ConfigureDialog::GetTabsForCategory(int category_index) const {
    switch (category_index) {
    case 0:
        return {general_tab.get(), ui_tab.get(), debug_tab_tab.get()};
    case 1:
        return {system_tab.get(), cpu_tab.get(), filesystem_tab.get(), profile_tab.get(), applets_tab.get()};
    case 2:
        return {graphics_tab.get(), graphics_advanced_tab.get(), graphics_extensions_tab.get()};
    case 3:
        return {audio_tab.get()};
    case 4: {
        QList<QWidget*> subtabs = input_tab ? input_tab->GetSubTabs() : QList<QWidget*>{};
        if (hotkeys_tab) {
            subtabs.append(hotkeys_tab.get());
        }
        return subtabs;
    }
    case 5:
        return {network_tab.get(), web_tab.get()};
    default:
        return {};
    }
}

ConfigureDialog::~ConfigureDialog() {
    ConfigurationShared::UnregisterGlobalSettingChangeCallback(reinterpret_cast<uintptr_t>(this));
    ConfigurationShared::UnregisterReloadCallback(reinterpret_cast<uintptr_t>(this));
}

void ConfigureDialog::ReloadAllTabs() {
    static bool s_in_reload = false;
    if (s_in_reload) {
        return;
    }
    s_in_reload = true;
    ConfigurationShared::ReloadAllActiveWidgets();
    if (general_tab) general_tab->SetConfiguration();
    if (system_tab) system_tab->SetConfiguration();
    if (applets_tab) applets_tab->SetConfiguration();
    if (cpu_tab) cpu_tab->SetConfiguration();
    if (graphics_tab) graphics_tab->SetConfiguration();
    if (graphics_advanced_tab) graphics_advanced_tab->SetConfiguration();
    if (graphics_extensions_tab) graphics_extensions_tab->SetConfiguration();
    if (debug_tab_tab) debug_tab_tab->SetConfiguration();
    if (audio_tab) audio_tab->SetConfiguration();
    s_in_reload = false;
}

void ConfigureDialog::SetConfiguration() {
    ReloadAllTabs();
}

void ConfigureDialog::ApplyConfiguration() {
    if (general_tab) general_tab->ApplyConfiguration();
    if (system_tab) system_tab->ApplyConfiguration();
    if (profile_tab) profile_tab->ApplyConfiguration();
    if (filesystem_tab) filesystem_tab->ApplyConfiguration();
    if (applets_tab) applets_tab->ApplyConfiguration();
    if (ui_tab) ui_tab->ApplyConfiguration();
    if (cpu_tab) cpu_tab->ApplyConfiguration();
    if (graphics_tab) graphics_tab->ApplyConfiguration();
    if (graphics_advanced_tab) graphics_advanced_tab->ApplyConfiguration();
    if (graphics_extensions_tab) graphics_extensions_tab->ApplyConfiguration();
    if (audio_tab) audio_tab->ApplyConfiguration();
    if (input_tab) input_tab->ApplyConfiguration();
    if (hotkeys_tab) hotkeys_tab->ApplyConfiguration(registry);
    if (network_tab) network_tab->ApplyConfiguration();
    if (debug_tab_tab) debug_tab_tab->ApplyConfiguration();
    if (web_tab) web_tab->ApplyConfiguration();
    system.ApplySettings();
    Settings::LogSettings();
}

void ConfigureDialog::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        RetranslateUI();
    }

    QDialog::changeEvent(event);
}

void ConfigureDialog::RetranslateUI() {
    const int old_row = ui->selectorList->currentRow();
    const int old_index = ui->tabWidget->currentIndex();

    ui->retranslateUi(this);

    if (m_search_edit) {
        m_search_edit->setPlaceholderText(StormLang(
            QStringLiteral("Быстрый поиск настройки (например: Vulkan, FSR, звук, память, кадры)..."),
            QStringLiteral("Quick search settings (e.g. Vulkan, FSR, audio, memory, frame)..."),
            QStringLiteral("Einstellungen schnell suchen (z. B. Vulkan, FSR, Audio, Speicher, FPS)..."),
            QStringLiteral("Recherche rapide des paramètres (ex. Vulkan, FSR, audio, mémoire, FPS)..."),
            QStringLiteral("快速搜索设置（例如：Vulkan、FSR、音频、内存、帧率）..."),
            QStringLiteral("設定をクイック検索（例：Vulkan、FSR、オーディオ、メモリ、フレーム）..."),
            QStringLiteral("بحث سريع في الإعدادات (مثل: Vulkan، FSR، الصوت، الذاكرة، الإطارات)..."),
            QStringLiteral("Búsqueda rápida de ajustes (ej.: Vulkan, FSR, audio, memoria, FPS)...")
        ));
    }

    if (m_open_profiles_btn) {
        m_open_profiles_btn->setText(StormLangStorm11(
            QStringLiteral("Профили настроек"), QStringLiteral("Settings Profiles"),
            QStringLiteral("Einstellungsprofile"), QStringLiteral("Profils de paramètres"),
            QStringLiteral("设置配置文件"), QStringLiteral("설정 프로필"),
            QStringLiteral("設定プロファイル"), QStringLiteral("Perfiles de ajustes"),
            QStringLiteral("Profili impostazioni"), QStringLiteral("Perfis de configuração"),
            QStringLiteral("सेटिंग्स प्रोफाइल")));
    }
    if (m_open_autoconfig_btn) {
        m_open_autoconfig_btn->setText(StormLangStorm11(
            QStringLiteral("Авто-настройка"), QStringLiteral("Auto-Config"),
            QStringLiteral("Auto-Konfiguration"), QStringLiteral("Configuration auto"),
            QStringLiteral("自动配置"), QStringLiteral("자동 구성"),
            QStringLiteral("自動設定"), QStringLiteral("Auto-configuración"),
            QStringLiteral("Auto-configurazione"), QStringLiteral("Auto-configuração"),
            QStringLiteral("ऑटो-कॉन्फ़िग")));
    }
    if (m_restore_defaults_btn) {
        m_restore_defaults_btn->setText(StormLangStorm11(
            QStringLiteral("Сбросить настройки"), QStringLiteral("Restore Defaults"),
            QStringLiteral("Standardeinstellungen"), QStringLiteral("Paramètres par défaut"),
            QStringLiteral("恢复默认设置"), QStringLiteral("기본값 복원"),
            QStringLiteral("デフォルトに戻す"), QStringLiteral("Restaurar valores"),
            QStringLiteral("Ripristina predefiniti"), QStringLiteral("Restaurar padrões"),
            QStringLiteral("डिफ़ॉल्ट पुनर्स्थापित करें")
        ));
        m_restore_defaults_btn->setToolTip(StormLang(
            QStringLiteral("Сбросить все параметры эмуляции на стандартные значения"),
            QStringLiteral("Restore all emulation settings to default values"),
            QStringLiteral("Alle Emulationseinstellungen auf Standardwerte zurücksetzen"),
            QStringLiteral("Restaurer tous les paramètres d'émulation aux valeurs par défaut"),
            QStringLiteral("将所有模拟设置恢复为默认值"),
            QStringLiteral("すべてのエミュレーション設定をデフォルトに戻す")
        ));
    }
    m_search_index_dirty = true;

    if (ui->label) {
        ui->label->setText(StormLang(
            QStringLiteral("Некоторые параметры доступны только когда игра не запущена."),
            QStringLiteral("Some settings are only available when a game is not running."),
            QStringLiteral("Einige Einstellungen sind nur verfügbar, wenn kein Spiel ausgeführt wird."),
            QStringLiteral("Certains paramètres ne sont disponibles que lorsqu'aucun jeu n'est lancé."),
            QStringLiteral("某些设置仅在游戏未运行时可用。"),
            QStringLiteral("一部の設定はゲームが実行されていない場合にのみ利用可能です。")
        ));
    }

    if (builder) {
        builder->ReloadTranslations();
    }

    ConfigurationShared::RetranslateAllActiveWidgets();

    for (auto* tab : tab_group) {
        if (tab) {
            QEvent event(QEvent::LanguageChange);
            QCoreApplication::sendEvent(tab, &event);
        }
    }
    if (ui_tab) {
        ui_tab->RetranslateUI();
    }
    QEvent lang_event(QEvent::LanguageChange);
    for (QWidget* t : {static_cast<QWidget*>(general_tab.get()), static_cast<QWidget*>(system_tab.get()),
                       static_cast<QWidget*>(applets_tab.get()), static_cast<QWidget*>(filesystem_tab.get()),
                       static_cast<QWidget*>(graphics_tab.get()), static_cast<QWidget*>(graphics_advanced_tab.get()),
                       static_cast<QWidget*>(graphics_extensions_tab.get()), static_cast<QWidget*>(audio_tab.get()),
                       static_cast<QWidget*>(cpu_tab.get()), static_cast<QWidget*>(debug_tab_tab.get()),
                       static_cast<QWidget*>(web_tab.get()), static_cast<QWidget*>(profile_tab.get()),
                       static_cast<QWidget*>(network_tab.get())}) {
        if (t) {
            QCoreApplication::sendEvent(t, &lang_event);
        }
    }

    PopulateSelectionList();
    ui->selectorList->setCurrentRow(old_row);

    UpdateVisibleTabs();
    ui->tabWidget->setCurrentIndex(old_index);

    for (auto* gb : findChildren<QGroupBox*>()) {
        if (!gb->title().isEmpty()) {
            QFont f = gb->font();
            f.setBold(true);
            const QFontMetrics fm(f);
            const int extra = gb->isCheckable() ? 58 : 38;
            const int needed = fm.horizontalAdvance(gb->title()) + extra;
            if (gb->minimumWidth() < needed) {
                gb->setMinimumWidth(needed);
            }
        }
    }
    StormDesign::EnsureDialogButtonsFit(this);
}

void ConfigureDialog::HandleApplyButtonClicked() {
    UISettings::values.configuration_applied = true;
    ApplyConfiguration();
    emit ConfigurationApplied();
}

Q_DECLARE_METATYPE(QList<QWidget*>);

void ConfigureDialog::PopulateSelectionList() {
    struct SidebarCategory {
        int id;
        QString label;
        StormIcons::IconId icon_id;
    };
    const std::array<SidebarCategory, 6> items{{
        {0, StormLangStorm11(QStringLiteral("Общие"), QStringLiteral("General"), QStringLiteral("Allgemein"), QStringLiteral("Général"), QStringLiteral("通用"), QStringLiteral("일반"), QStringLiteral("全般"), QStringLiteral("General"), QStringLiteral("Generale"), QStringLiteral("Geral"), QStringLiteral("सामान्य")),
         StormIcons::IconId::CatGeneral},
        {1, StormLangStorm11(QStringLiteral("Система"), QStringLiteral("System"), QStringLiteral("System"), QStringLiteral("Système"), QStringLiteral("系统"), QStringLiteral("시스템"), QStringLiteral("システム"), QStringLiteral("Sistema"), QStringLiteral("Sistema"), QStringLiteral("Sistema"), QStringLiteral("सिस्टम")),
         StormIcons::IconId::CatSystem},
        {2, StormLangStorm11(QStringLiteral("Графика"), QStringLiteral("Graphics"), QStringLiteral("Grafik"), QStringLiteral("Graphismes"), QStringLiteral("图形"), QStringLiteral("그래픽"), QStringLiteral("グラフィックス"), QStringLiteral("Gráficos"), QStringLiteral("Grafica"), QStringLiteral("Gráficos"), QStringLiteral("ग्राफिक्स")),
         StormIcons::IconId::CatGraphics},
        {3, StormLangStorm11(QStringLiteral("Звук"), QStringLiteral("Audio"), QStringLiteral("Audio"), QStringLiteral("Audio"), QStringLiteral("音频"), QStringLiteral("오디오"), QStringLiteral("オーディオ"), QStringLiteral("Audio"), QStringLiteral("Audio"), QStringLiteral("Áudio"), QStringLiteral("ऑडियो")),
         StormIcons::IconId::CatAudio},
        {4, StormLangStorm11(QStringLiteral("Управление"), QStringLiteral("Controls"), QStringLiteral("Steuerung"), QStringLiteral("Commandes"), QStringLiteral("控制"), QStringLiteral("컨트롤"), QStringLiteral("操作"), QStringLiteral("Controles"), QStringLiteral("Controlli"), QStringLiteral("Controles"), QStringLiteral("नियंत्रण")),
         StormIcons::IconId::CatControls},
        {5, StormLangStorm11(QStringLiteral("Сеть и веб"), QStringLiteral("Network and Web"), QStringLiteral("Netzwerk und Web"), QStringLiteral("Réseau et Web"), QStringLiteral("网络与 Web"), QStringLiteral("네트워크 및 웹"), QStringLiteral("ネットワークとWeb"), QStringLiteral("Red y Web"), QStringLiteral("Rete e Web"), QStringLiteral("Rede e Web"), QStringLiteral("नेटवर्क और वेब")),
         StormIcons::IconId::SecNetwork},
    }};

    QFont tab_font = ui->tabWidget->tabBar()->font();
    tab_font.setBold(true);
    ui->tabWidget->tabBar()->setFont(tab_font);
    ui->tabWidget->setIconSize(QSize(20, 20));

    QFont list_font = ui->selectorList->font();
    list_font.setPointSize(10);
    list_font.setBold(true);
    ui->selectorList->setFont(list_font);
    ui->selectorList->setIconSize(QSize(20, 20));

    [[maybe_unused]] const QSignalBlocker blocker(ui->selectorList);
    ui->selectorList->clear();
    for (const auto& entry : items) {
        auto* const item = new QListWidgetItem(StormIcons::Get(entry.icon_id, 20), entry.label);
        item->setFont(list_font);
        item->setData(Qt::UserRole, QVariant::fromValue(GetTabsForCategory(entry.id)));
        item->setData(Qt::UserRole + 10, entry.label);
        item->setData(Qt::UserRole + 11, entry.id);

        ui->selectorList->addItem(item);
    }
    UpdateSelectorWidth();
}

void ConfigureDialog::UpdateSelectorWidth() {
    if (!ui || !ui->selectorList) {
        return;
    }
    ui->selectorList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    const QString active_fnt = StormDesign::ResolveActiveUiFontFamily();
    QFont list_font = active_fnt.isEmpty() ? ui->selectorList->font() : QFont(active_fnt, 10, QFont::Bold);
    list_font.setPointSize(10);
    list_font.setBold(true);
    ui->selectorList->setFont(list_font);
    ui->selectorList->setIconSize(QSize(20, 20));

    const QFontMetrics fm(list_font);
    // icon (18) + icon gap (10) + list & item horizontal padding (48)
    constexpr int kSidebarChromePad = 18 + 10 + 48;
    int max_item_w = 188;
    for (int i = 0; i < ui->selectorList->count(); ++i) {
        if (auto* item = ui->selectorList->item(i)) {
            item->setFont(list_font);
            const QString raw_label = item->data(Qt::UserRole + 10).toString();
            const QString text = raw_label.isEmpty() ? item->text() : raw_label;
            max_item_w = (std::max)(max_item_w, fm.horizontalAdvance(text) + kSidebarChromePad);
        }
    }
    ui->selectorList->setFixedWidth(max_item_w);
}

void ConfigureDialog::OnLanguageChanged(const QString& locale) {
    if (m_is_changing_language) {
        return;
    }
    m_is_changing_language = true;
    emit LanguageChanged(locale);
    //  Reloading the game list is needed to force retranslation.
    UISettings::values.is_game_list_reload_pending = true;
    RetranslateUI();
    UpdateSelectorWidth();
    m_is_changing_language = false;
}

void ConfigureDialog::ApplyDesignTheme() {
    if (!isVisible()) {
        DoApplyDesignTheme();
        return;
    }
    if (m_theme_update_pending) {
        return;
    }
    m_theme_update_pending = true;
    QTimer::singleShot(0, this, [this]() {
        m_theme_update_pending = false;
        DoApplyDesignTheme();
    });
}

void ConfigureDialog::DoApplyDesignTheme() {
    const QString active_fnt = StormDesign::ResolveActiveUiFontFamily();
    const auto pal = StormTheme::GetThemePalette();
    const QString theme_sig = QStringLiteral("%1|%2|%3|%4|%5|%6|%7|%8").arg(
        QString::fromStdString(StormDesign::GetActiveDesignId()),
        pal.bg, pal.surface, pal.card, pal.accent, pal.border, pal.textPrimary, active_fnt);
    if (property("_stormConfigThemeSig").toString() == theme_sig) {
        return;
    }
    const QString prev_font = property("_stormConfigFont").toString();
    const bool font_changed = prev_font != active_fnt;
    setProperty("_stormConfigThemeSig", theme_sig);
    setProperty("_stormConfigFont", active_fnt);

    setUpdatesEnabled(false);
    if (font_changed) {
        QFont base_fnt(active_fnt, 9);
        setFont(base_fnt);
        if (ui->tabWidget && ui->tabWidget->tabBar()) {
            QFont tab_fnt(active_fnt, 9, QFont::Bold);
            ui->tabWidget->tabBar()->setFont(tab_fnt);
        }
        UpdateSelectorWidth();
        if (!prev_font.isEmpty()) {
            // Flush Qt6 QStyleSheetStyle font cache only when switching away from a previous font.
            setStyleSheet(QString());
        }
        StormDesign::PropagateFontToWidgetTree(this, active_fnt);
    }

    // A-10: BuildConfigDialogStylesheet already bundles RestoreDefaultsButton, SettingsSearchEdit,
    // SettingsSearchResultsList, StormQuick*Btn, ConflictBanner*, StormSectionBadge, and Cancel.
    StormDesign::SetStyleSheetIfChanged(this, StormDesign::BuildConfigDialogStylesheet(pal, false));

    for (const QString& btn_name : {QStringLiteral("StormQuickProfilesBtn"), QStringLiteral("StormQuickAutoConfigBtn")}) {
        if (auto* qb = findChild<QPushButton*>(btn_name)) {
            qb->adjustSize();
            qb->updateGeometry();
        }
    }

    if (auto* cancel_btn = ui->buttonBox->button(QDialogButtonBox::Cancel)) {
        StormDesign::ApplyDynamicProperty(cancel_btn, "isCancelButton", true);
        const QString cancel_text = StormCancelText();
        if (cancel_btn->text() != cancel_text) {
            cancel_btn->setText(cancel_text);
        }
        cancel_btn->setCursor(Qt::PointingHandCursor);
    }

    StormDesign::EnsureDialogButtonsFit(this);
    setUpdatesEnabled(true);
}

void ConfigureDialog::OnThemeChanged(const QString& theme) {
    ApplyDesignTheme();
    emit ThemeChanged(theme);
}

void ConfigureDialog::UpdateVisibleTabs() {
    QListWidgetItem* current_item = ui->selectorList->currentItem();
    if (!current_item) {
        const auto items = ui->selectorList->selectedItems();
        if (!items.isEmpty()) {
            current_item = items[0];
        }
    }
    if (!current_item) {
        return;
    }

    const bool was_updates_enabled = updatesEnabled();
    if (was_updates_enabled) {
        setUpdatesEnabled(false);
    }

    const int cat_id = current_item->data(Qt::UserRole + 11).toInt();
    EnsureCategoryConstructed(cat_id);
    const QList<QWidget*> tabs = GetTabsForCategory(cat_id);
    current_item->setData(Qt::UserRole, QVariant::fromValue(tabs));

    const QSize saved_size = size();
    [[maybe_unused]] const QSignalBlocker blocker(ui->tabWidget);

    // Check if current tabs match the requested list to avoid destructive clear() on active widgets
    bool tabs_match = (ui->tabWidget->count() == tabs.size());
    if (tabs_match) {
        for (int i = 0; i < tabs.size(); ++i) {
            if (ui->tabWidget->widget(i) != tabs[i]) {
                tabs_match = false;
                break;
            }
        }
    }

    if (tabs_match) {
        for (int i = 0; i < tabs.size(); ++i) {
            ui->tabWidget->setTabText(i, GetLocalizedTabText(tabs[i]->accessibleName()));
            ui->tabWidget->setTabIcon(i, GetIconForTab(tabs[i]->accessibleName()));
        }
        CheckConflicts();
        if (was_updates_enabled) {
            setUpdatesEnabled(true);
        }
        return;
    }

    ui->tabWidget->clear();

    for (auto* const tab : tabs) {
        if (!tab) continue;
        LOG_DEBUG(Frontend, "{}", tab->accessibleName().toStdString());
        tab->setMinimumSize(200, 160);
        ui->tabWidget->addTab(tab, GetIconForTab(tab->accessibleName()),
                              GetLocalizedTabText(tab->accessibleName()));
    }
    if (ui->tabWidget->count() > 0) {
        ui->tabWidget->setCurrentIndex(0);
    }

    CheckConflicts();
    if (isVisible() && saved_size.isValid()) {
        resize(saved_size);
    }
    if (was_updates_enabled) {
        setUpdatesEnabled(true);
    }
}

void ConfigureDialog::OnRestoreDefaultsClicked() {
    QMessageBox ask_box(this);
    ask_box.setWindowTitle(StormLang(
        QStringLiteral("Сброс настроек"),
        QStringLiteral("Reset Settings"),
        QStringLiteral("Einstellungen zurücksetzen"),
        QStringLiteral("Réinitialiser les paramètres"),
        QStringLiteral("重置设置"),
        QStringLiteral("設定のリセット")
    ));
    ask_box.setText(StormLang(
        QStringLiteral("<b>Вы уверены, что хотите сбросить все параметры эмуляции на стандартные значения?</b><br><br>Параметры графики, процессора, звука и системы будут возвращены к исходным настройкам по умолчанию."),
        QStringLiteral("<b>Are you sure you want to restore all emulation settings to default values?</b><br><br>Graphics, CPU, audio, and system settings will be restored to clean factory defaults."),
        QStringLiteral("<b>Möchten Sie wirklich alle Emulationseinstellungen auf die Standardwerte zurücksetzen?</b><br><br>Grafik-, CPU-, Audio- und Systemeinstellungen werden auf die Standardwerte zurückgesetzt."),
        QStringLiteral("<b>Êtes-vous sûr de vouloir restaurer tous les paramètres d'émulation aux valeurs par défaut ?</b><br><br>Les paramètres graphiques, processeur, audio et système seront réinitialisés."),
        QStringLiteral("<b>您确定要将所有模拟设置恢复为默认值吗？</b><br><br>图形、CPU、音频和系统设置将恢复为出厂默认值。"),
        QStringLiteral("<b>すべてのエミュレーション設定をデフォルト値に戻してもよろしいですか？</b><br><br>グラフィックス、CPU、オーディオ、システム設定が初期設定に戻ります。")
    ));
    ask_box.setIcon(QMessageBox::Question);
    auto* yes_btn = ask_box.addButton(StormLang(
        QStringLiteral("Сбросить"),
        QStringLiteral("Reset"),
        QStringLiteral("Zurücksetzen"),
        QStringLiteral("Réinitialiser"),
        QStringLiteral("重置"),
        QStringLiteral("リセット")
    ), QMessageBox::YesRole);
    ask_box.addButton(StormLang(
        QStringLiteral("Отмена"),
        QStringLiteral("Cancel"),
        QStringLiteral("Abbrechen"),
        QStringLiteral("Annuler"),
        QStringLiteral("取消"),
        QStringLiteral("キャンセル")
    ), QMessageBox::NoRole);
    ask_box.setDefaultButton(yes_btn);
    ask_box.exec();

    if (ask_box.clickedButton() != yes_btn) {
        return;
    }

    static const std::vector<Settings::Category> emulation_categories = {
        Settings::Category::Audio,
        Settings::Category::Core,
        Settings::Category::Cpu,
        Settings::Category::CpuDebug,
        Settings::Category::CpuUnsafe,
        Settings::Category::Overlay,
        Settings::Category::Renderer,
        Settings::Category::RendererAdvanced,
        Settings::Category::RendererHacks,
        Settings::Category::RendererExtensions,
        Settings::Category::RendererDebug,
        Settings::Category::System,
        Settings::Category::SystemAudio,
        Settings::Category::Network,
        Settings::Category::Debugging,
        Settings::Category::DebuggingGraphics,
        Settings::Category::Services,
    };

#undef LoadString
    for (auto cat : emulation_categories) {
        auto it = Settings::values.linkage.by_category.find(cat);
        if (it != Settings::values.linkage.by_category.end()) {
            for (const auto& setting : it->second) {
                (setting->LoadString)(setting->DefaultToString());
                if (setting->Switchable()) {
                    setting->SetGlobal(true);
                }
            }
        }
    }

    Settings::UpdateGPUAccuracy();
    if (system.IsPoweredOn()) {
        Settings::RequestResolutionUpdate();
    } else {
        Settings::UpdateRescalingInfo();
    }

    ReloadAllTabs();

    QMessageBox info_box(this);
    info_box.setWindowTitle(StormLang(
        QStringLiteral("Настройки сброшены"),
        QStringLiteral("Settings Reset"),
        QStringLiteral("Einstellungen zurückgesetzt"),
        QStringLiteral("Paramètres réinitialisés"),
        QStringLiteral("设置已重置"),
        QStringLiteral("設定がリセットされました")
    ));
    info_box.setText(StormLang(
        QStringLiteral("Все параметры эмуляции успешно возвращены к значениям по умолчанию."),
        QStringLiteral("All emulation settings have been successfully restored to defaults."),
        QStringLiteral("Alle Emulationseinstellungen wurden erfolgreich auf die Standardwerte zurückgesetzt."),
        QStringLiteral("Tous les paramètres d'émulation ont été restaurés avec succès aux valeurs par défaut."),
        QStringLiteral("所有模拟设置已成功恢复为默认值。"),
        QStringLiteral("すべてのエミュレーション設定が正常にデフォルトに戻されました。")
    ));
    info_box.setIcon(QMessageBox::Information);
    info_box.exec();
}

bool ConfigureDialog::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_search_edit && event->type() == QEvent::KeyPress) {
        auto* key_event = static_cast<QKeyEvent*>(event);
        if (m_search_results_list && m_search_results_list->isVisible() &&
            m_search_results_list->count() > 0) {
            if (key_event->key() == Qt::Key_Down) {
                int next_row = std::min(m_search_results_list->currentRow() + 1,
                                        m_search_results_list->count() - 1);
                m_search_results_list->setCurrentRow(next_row);
                ActivateSearchResult(m_search_results_list->item(next_row));
                return true;
            }
            if (key_event->key() == Qt::Key_Up) {
                int prev_row = std::max(m_search_results_list->currentRow() - 1, 0);
                m_search_results_list->setCurrentRow(prev_row);
                ActivateSearchResult(m_search_results_list->item(prev_row));
                return true;
            }
            if (key_event->key() == Qt::Key_Return || key_event->key() == Qt::Key_Enter) {
                auto* cur_item = m_search_results_list->currentItem();
                if (!cur_item && m_search_results_list->count() > 0) {
                    cur_item = m_search_results_list->item(0);
                }
                if (cur_item) {
                    ActivateSearchResult(cur_item);
                    m_search_results_list->setVisible(false);
                }
                return true;
            }
            if (key_event->key() == Qt::Key_Escape) {
                m_search_edit->clear();
                return true;
            }
        }
    }
    return QDialog::eventFilter(watched, event);
}

void ConfigureDialog::ClearSearchHighlight() {
    if (m_highlighted_widget) {
        m_highlighted_widget->setStyleSheet(m_highlighted_prev_style);
        m_highlighted_widget = nullptr;
        m_highlighted_prev_style.clear();
    }
}

void ConfigureDialog::ActivateSearchResult(QListWidgetItem* item) {
    if (!item) {
        return;
    }
    const int cat_row = item->data(Qt::UserRole).toInt();
    const int tab_idx = item->data(Qt::UserRole + 1).toInt();
    auto* target_widget = reinterpret_cast<QWidget*>(item->data(Qt::UserRole + 2).value<quintptr>());

    if (cat_row >= 0 && cat_row < ui->selectorList->count()) {
        if (ui->selectorList->currentRow() != cat_row) {
            ui->selectorList->setCurrentRow(cat_row);
            UpdateVisibleTabs();
        }
        if (tab_idx >= 0 && tab_idx < ui->tabWidget->count()) {
            ui->tabWidget->setCurrentIndex(tab_idx);
        }
    }

    ClearSearchHighlight();
    if (target_widget) {
        target_widget->setVisible(true);
        m_highlighted_widget = target_widget;
        m_highlighted_prev_style = target_widget->styleSheet();
        const auto pal = StormTheme::GetThemePalette();
        const QColor acc(pal.accent);
        target_widget->setStyleSheet(
            m_highlighted_prev_style +
            QStringLiteral(" background-color: rgba(%2, %3, %4, 0.14); border: none; border-radius: 6px; /* %1 */")
                .arg(pal.accent).arg(acc.red()).arg(acc.green()).arg(acc.blue()));

        QWidget* p = target_widget->parentWidget();
        while (p && p != this) {
            if (auto* scroll = qobject_cast<QScrollArea*>(p)) {
                QTimer::singleShot(0, this, [scroll, target_widget]() {
                    scroll->ensureWidgetVisible(target_widget, 24, 48);
                });
                break;
            }
            p = p->parentWidget();
        }
    }
}

void ConfigureDialog::OnSearchTextChanged(const QString& text) {
    if (text.trimmed().length() < 2) {
        if (m_search_debounce_timer) {
            m_search_debounce_timer->stop();
        }
        RunSearchFilter();
    } else if (m_search_debounce_timer) {
        m_search_debounce_timer->start();
    } else {
        RunSearchFilter();
    }
}

void ConfigureDialog::RebuildSearchIndex() {
    m_search_index.clear();
    m_search_index_dirty = false;

    auto extract_widget_summary = [](QWidget* w, QString& out_title, QString& out_value, QString& out_search_blob) {
        QStringList titles;
        QStringList values;
        QStringList blobs;

        if (!w->toolTip().isEmpty()) {
            blobs << w->toolTip();
        }
        if (auto* gb = qobject_cast<QGroupBox*>(w)) {
            if (!gb->title().isEmpty()) {
                titles << gb->title();
                blobs << gb->title();
            }
        }
        for (const auto* lbl : w->findChildren<QLabel*>()) {
            const QString t = lbl->text().trimmed();
            if (!t.isEmpty() && t.length() < 120) {
                titles << t;
                blobs << t;
            }
            if (!lbl->toolTip().isEmpty()) {
                blobs << lbl->toolTip();
            }
        }
        for (const auto* cb : w->findChildren<QCheckBox*>()) {
            const QString t = cb->text().trimmed();
            if (!t.isEmpty()) {
                titles << t;
                blobs << t;
            }
            values << (cb->isChecked() ? QStringLiteral("✓") : QStringLiteral("-"));
            if (!cb->toolTip().isEmpty()) {
                blobs << cb->toolTip();
            }
        }
        for (const auto* combo : w->findChildren<QComboBox*>()) {
            if (!combo->currentText().isEmpty()) {
                values << combo->currentText().trimmed();
            }
            for (int i = 0; i < combo->count(); ++i) {
                blobs << combo->itemText(i);
            }
        }
        titles.removeDuplicates();
        values.removeDuplicates();
        out_title = titles.isEmpty() ? w->accessibleName() : titles.first();
        out_value = values.join(QStringLiteral(", "));
        out_search_blob = blobs.join(QLatin1Char(' '));
    };

    for (int row = 0; row < ui->selectorList->count(); ++row) {
        auto* cat_item = ui->selectorList->item(row);
        const QString cat_name = cat_item->data(Qt::UserRole + 10).toString();
        const int cat_id = cat_item->data(Qt::UserRole + 11).toInt();
        const QList<QWidget*> tabs = GetTabsForCategory(cat_id);

        for (int t_idx = 0; t_idx < tabs.size(); ++t_idx) {
            QWidget* tab = tabs[t_idx];
            if (!tab) {
                continue;
            }
            const QString tab_name = GetLocalizedTabText(tab->accessibleName());
            auto add_entry = [&](QWidget* w, bool is_shared, bool fallback_title) -> bool {
                QString title, value, blob;
                extract_widget_summary(w, title, value, blob);
                if (title.isEmpty()) {
                    if (!fallback_title) return false;
                    title = tab_name;
                }
                const QString full_blob = cat_name + QLatin1Char(' ') + tab_name + QLatin1Char(' ') + blob;
                m_search_index.push_back(SearchEntry{row, t_idx, is_shared, cat_name, tab_name,
                                                     std::move(title), std::move(value), w->toolTip(),
                                                     full_blob, w});
                return true;
            };
            const auto shared_widgets = tab->findChildren<ConfigurationShared::Widget*>();
            if (!shared_widgets.isEmpty()) {
                for (auto* sw : shared_widgets) {
                    add_entry(sw, true, false);
                }
            } else {
                bool added_sub = false;
                for (auto* gb : tab->findChildren<QGroupBox*>()) {
                    added_sub |= add_entry(gb, false, false);
                }
                if (!added_sub) {
                    add_entry(tab, false, true);
                }
            }
        }
    }
}

void ConfigureDialog::RunSearchFilter() {
    const QString query = m_search_edit ? m_search_edit->text().trimmed() : QString{};
    const bool has_query = query.length() >= 2;
    const QStringList tokens = query.split(QLatin1Char(' '), Qt::SkipEmptyParts);

    const bool was_updates_enabled = updatesEnabled();
    if (was_updates_enabled) {
        setUpdatesEnabled(false);
    }

    if (has_query) {
        EnsureAllCategoriesConstructed();
        if (m_search_index_dirty || m_search_index.empty()) {
            RebuildSearchIndex();
        }
    }

    ClearSearchHighlight();

    auto matches_all_tokens = [&](const QString& haystack) -> bool {
        if (!has_query) {
            return true;
        }
        for (const QString& tok : tokens) {
            if (!haystack.contains(tok, Qt::CaseInsensitive)) {
                return false;
            }
        }
        return true;
    };

    if (!has_query) {
        for (const auto& entry : m_search_index) {
            if (entry.is_shared && entry.widget) {
                entry.widget->setVisible(true);
            }
        }
        for (int r = 0; r < ui->selectorList->count(); ++r) {
            auto* cat_item = ui->selectorList->item(r);
            const QString orig = cat_item->data(Qt::UserRole + 10).toString();
            if (!orig.isEmpty()) {
                cat_item->setText(orig);
            }
        }
        m_search_results_list->clear();
        m_search_results_list->setVisible(false);
        if (graphics_tab) {
            graphics_tab->SetConfiguration();
        }
        if (was_updates_enabled) {
            setUpdatesEnabled(true);
        }
        return;
    }

    struct SearchCandidate {
        int score;
        int cat_row;
        int tab_idx;
        QString display_text;
        QString tooltip;
        QWidget* widget;
    };
    std::vector<SearchCandidate> candidates;
    candidates.reserve(64);

    for (const auto& entry : m_search_index) {
        const bool match = matches_all_tokens(entry.full_blob);
        if (entry.is_shared && entry.widget) {
            entry.widget->setVisible(match);
        }
        if (match && !entry.title.isEmpty()) {
            int score = entry.is_shared ? 10 : 15;
            if (entry.title.startsWith(query, Qt::CaseInsensitive)) {
                score = entry.is_shared ? 100 : 95;
            } else if (entry.title.contains(query, Qt::CaseInsensitive)) {
                score = entry.is_shared ? 70 : 65;
            } else if (entry.value.contains(query, Qt::CaseInsensitive)) {
                score = 50;
            }
            const QString disp = entry.value.isEmpty()
                ? QStringLiteral("- [%1 > %2]  %3").arg(entry.cat_name, entry.tab_name, entry.title)
                : QStringLiteral("- [%1 > %2]  %3  -  %4").arg(entry.cat_name, entry.tab_name, entry.title, entry.value);
            candidates.push_back({score, entry.cat_row, entry.tab_idx, disp, entry.tooltip, entry.widget});
        }
    }

    std::vector<int> cat_match_counts(ui->selectorList->count(), 0);
    for (const auto& c : candidates) {
        if (c.cat_row >= 0 && c.cat_row < static_cast<int>(cat_match_counts.size())) {
            cat_match_counts[c.cat_row]++;
        }
    }
    for (int r = 0; r < ui->selectorList->count(); ++r) {
        auto* item = ui->selectorList->item(r);
        const QString orig_name = item->data(Qt::UserRole + 10).isValid()
            ? item->data(Qt::UserRole + 10).toString()
            : item->text();
        const int cnt = cat_match_counts[r];
        item->setText(cnt > 0 ? QStringLiteral("%1 (%2)").arg(orig_name).arg(cnt) : orig_name);
    }

    std::stable_sort(candidates.begin(), candidates.end(), [](const SearchCandidate& a, const SearchCandidate& b) {
        return a.score > b.score;
    });

    m_search_results_list->clear();
    QSet<QString> seen_displays;
    const int max_results = 35;
    for (const auto& c : candidates) {
        if (seen_displays.contains(c.display_text)) {
            continue;
        }
        seen_displays.insert(c.display_text);
        auto* item = new QListWidgetItem(c.display_text, m_search_results_list);
        item->setData(Qt::UserRole, c.cat_row);
        item->setData(Qt::UserRole + 1, c.tab_idx);
        item->setData(Qt::UserRole + 2, QVariant::fromValue(reinterpret_cast<quintptr>(c.widget)));
        if (!c.tooltip.isEmpty()) {
            item->setToolTip(c.tooltip);
        }
        if (m_search_results_list->count() >= max_results) {
            break;
        }
    }

    if (m_search_results_list->count() > 0) {
        m_search_results_list->setVisible(true);
        m_search_results_list->setCurrentRow(0);
        const int row_h = std::max(28, m_search_results_list->sizeHintForRow(0));
        const int list_h = std::clamp(m_search_results_list->count() * row_h + 12, 42, 195);
        m_search_results_list->setFixedHeight(list_h);
    } else {
        auto* empty_item = new QListWidgetItem(
            StormLang(QStringLiteral("Ничего не найдено по запросу «%1»"),
                      QStringLiteral("No settings found for '%1'"),
                      QStringLiteral("Keine Einstellungen für „%1“ gefunden"),
                      QStringLiteral("Aucun paramètre trouvé pour « %1 »"),
                      QStringLiteral("未找到与“%1”相关的设置"),
                      QStringLiteral("「%1」に一致する設定が見つかりません")).arg(query),
            m_search_results_list);
        empty_item->setData(Qt::UserRole, -1);
        m_search_results_list->setFixedHeight(40);
        m_search_results_list->setVisible(true);
    }
    if (was_updates_enabled) {
        setUpdatesEnabled(true);
    }
}


void ConfigureDialog::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        reject();
        return;
    }
    QDialog::keyPressEvent(event);
}

void ConfigureDialog::SetupConflictBanner() {
    m_conflict_banner = new QWidget(this);
    m_conflict_banner->setObjectName(QStringLiteral("ConflictBanner"));
    m_conflict_banner->setAttribute(Qt::WA_StyledBackground, true);
    m_conflict_banner->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    m_conflict_banner->setMinimumHeight(46);
    auto* banner_layout = new QHBoxLayout(m_conflict_banner);
    banner_layout->setContentsMargins(12, 8, 12, 8);
    banner_layout->setSpacing(12);
    m_conflict_label = new QLabel(m_conflict_banner);
    m_conflict_label->setObjectName(QStringLiteral("ConflictBannerLabel"));
    m_conflict_label->setWordWrap(true);
    m_conflict_label->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_conflict_fix_btn = new QPushButton(StormLang(QStringLiteral("Исправить"), QStringLiteral("Fix")), m_conflict_banner);
    m_conflict_fix_btn->setObjectName(QStringLiteral("ConflictBannerFixBtn"));
    m_conflict_fix_btn->setCursor(Qt::PointingHandCursor);
    m_conflict_fix_btn->setMinimumHeight(28);
    StormDesign::EnsureButtonTextFit(m_conflict_fix_btn);

    banner_layout->addWidget(m_conflict_label, 1, Qt::AlignVCenter);
    banner_layout->addWidget(m_conflict_fix_btn, 0, Qt::AlignVCenter);

    m_conflict_banner->setVisible(false);

    if (ui->verticalLayout) {
        ui->verticalLayout->insertWidget(std::max(0, ui->verticalLayout->count() - 1), m_conflict_banner);
    }

    connect(m_conflict_fix_btn, &QPushButton::clicked, this, [this]() {
        if (m_conflict_current_fix) {
            m_conflict_current_fix();
            ConfigurationShared::ReloadAllActiveWidgets();
            CheckConflicts();
        }
    });
}

void ConfigureDialog::CheckConflicts() {
    if (!m_conflict_banner || !m_conflict_label) return;
    int active_cat = 0;
    if (ui && ui->selectorList) {
        QListWidgetItem* cur = ui->selectorList->currentItem();
        if (!cur && !ui->selectorList->selectedItems().isEmpty()) cur = ui->selectorList->selectedItems().first();
        if (cur) active_cat = cur->data(Qt::UserRole + 11).toInt();
    }
    const bool allow_banner = (active_cat == 0 || active_cat == 1 || active_cat == 2);
    const auto conflicts = ConfigurationShared::SettingConflicts::DetectConflicts(false, 0);
    if (conflicts.empty() || !allow_banner) {
        m_conflict_banner->setVisible(false);
        if (conflicts.empty()) m_conflict_current_fix = nullptr;
    } else {
        const auto& c = conflicts.front();
        const bool is_ru = UISettings::values.language.GetValue().rfind("ru", 0) == 0;
        m_conflict_label->setText(QStringLiteral("<b>%1:</b> %2")
            .arg(c.LocalizedTitle(is_ru))
            .arg(c.LocalizedMessage(is_ru)));
        m_conflict_current_fix = c.apply_fix;
        m_conflict_banner->setVisible(true);
    }
}

void ConfigureDialog::SetCategory(int category_index, int tab_index) {
    if (category_index >= 0 && category_index < ui->selectorList->count()) {
        ui->selectorList->setCurrentRow(category_index);
        UpdateVisibleTabs();
        if (tab_index >= 0 && tab_index < ui->tabWidget->count()) {
            ui->tabWidget->setCurrentIndex(tab_index);
        }
    }
}
