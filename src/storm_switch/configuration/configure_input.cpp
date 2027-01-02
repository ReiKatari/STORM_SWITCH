// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2016 Citra Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <memory>
#include <thread>
#include <QFontMetrics>
#include <QScrollArea>
#include <QTabBar>

#include "common/settings.h"
#include "common/settings_enums.h"
#include "core/core.h"
#include "core/hle/service/am/am.h"
#include "core/hle/service/am/applet_manager.h"
#include "core/hle/service/sm/sm.h"
#include "hid_core/frontend/emulated_controller.h"
#include "hid_core/hid_core.h"
#include "qt_common/qt_compat.h"
#include "ui_configure_input.h"
#include "ui_configure_input_advanced.h"
#include "ui_configure_input_player.h"
#include "storm_switch/configuration/configure_camera.h"
#include "storm_switch/configuration/configure_debug_controller.h"
#include "storm_switch/configuration/configure_input.h"
#include "storm_switch/configuration/configure_input_advanced.h"
#include "storm_switch/configuration/configure_input_player.h"
#include "storm_switch/configuration/configure_motion_touch.h"
#include "storm_switch/configuration/configure_mouse_panning.h"
#include "storm_switch/configuration/configure_ringcon.h"
#include "storm_switch/configuration/configure_touchscreen_advanced.h"
#include "storm_switch/configuration/configure_vibration.h"
#include "storm_switch/configuration/input_profiles.h"
#include "storm_switch/configuration/storm_ui_structure_helper.h"

namespace {
template <typename Dialog, typename... Args>
void CallConfigureDialog(ConfigureInput& parent, Args&&... args) {
    Dialog dialog(&parent, std::forward<Args>(args)...);

    const auto res = dialog.exec();
    if (res == QDialog::Accepted) {
        dialog.ApplyConfiguration();
    }
}
} // Anonymous namespace

void OnDockedModeChanged(bool last_state, bool new_state, Core::System& system) {
    if (last_state == new_state) {
        return;
    }

    if (!system.IsPoweredOn()) {
        return;
    }

    system.GetAppletManager().OperationModeChanged();
}

ConfigureInput::ConfigureInput(Core::System& system_, QWidget* parent)
    : QWidget(parent), ui(std::make_unique<Ui::ConfigureInput>()),
      profiles(std::make_unique<InputProfiles>()), system{system_} {
    ui->setupUi(this);
    ui->handheldGroup->setVisible(true);
    ui->consoleInputSettings->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    ui->buttonsBottomRightHorizontalLayout->setContentsMargins(4, 4, 4, 2);
    ui->buttonsBottomRightHorizontalLayout->setSpacing(6);
    for (auto* gb : {ui->handheldGroup, ui->vibrationGroup, ui->motionGroup}) {
        gb->setProperty("stormCompactGroup", true);
        if (auto* lay = gb->layout()) {
            lay->setContentsMargins(8, 16, 8, 6);
            lay->setSpacing(6);
        }
    }
    for (auto* btn : {ui->vibrationButton, ui->motionButton, ui->buttonRestoreDefaults,
                      ui->buttonClearAll}) {
        btn->setMinimumHeight(30);
    }
    QFont tab_font = font();
    tab_font.setBold(true);
    ui->tabWidget->tabBar()->setFont(tab_font);
}

ConfigureInput::~ConfigureInput() = default;

ConfigureInputPlayer* ConfigureInput::EnsurePlayerInitialized(std::size_t i) {
    if (i >= player_controllers.size() || !player_tabs[i]) {
        return nullptr;
    }
    if (player_controllers[i]) {
        return player_controllers[i];
    }

    auto* ctrl = new ConfigureInputPlayer(this, i, ui->consoleInputSettings, m_input_subsystem,
                                          profiles.get(), system.HIDCore(), m_is_powered_on);
    player_controllers[i] = ctrl;

    auto* tab_layout = new QVBoxLayout(player_tabs[i]);
    tab_layout->setContentsMargins(0, 0, 0, 0);
    tab_layout->setSpacing(4);
    auto* scroll_area = new QScrollArea(player_tabs[i]);
    scroll_area->setWidgetResizable(true);
    scroll_area->setFrameShape(QFrame::NoFrame);
    scroll_area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll_area->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll_area->setSizeAdjustPolicy(QAbstractScrollArea::AdjustIgnored);
    scroll_area->setWidget(ctrl);
    tab_layout->addWidget(scroll_area, 1);

    connect(ctrl, &ConfigureInputPlayer::Connected, [this, i](bool checked) {
        if (connected_controller_checkboxes[i]->isChecked() != checked) {
            PropagatePlayerNumberChanged(i, checked);
        }
    });
    connect(ctrl, &ConfigureInputPlayer::RefreshInputDevices, this,
            &ConfigureInput::UpdateAllInputDevices);
    connect(ctrl, &ConfigureInputPlayer::RefreshInputProfiles, this,
            &ConfigureInput::UpdateAllInputProfiles, Qt::QueuedConnection);

    if (i == 0) {
        connect(ctrl, &ConfigureInputPlayer::HandheldStateChanged,
                [this](bool is_handheld) { UpdateDockedState(is_handheld); });
    } else if (connected_controller_checkboxes[i]) {
        const bool cb_checked = connected_controller_checkboxes[i]->isChecked();
        if (cb_checked != initial_connected_states[i]) {
            ctrl->ConnectPlayer(cb_checked);
        }
    }

    StormUI::StructureEngine::ModernizeForm(player_tabs[i]);
    if (i == 0 && ui->consoleInputSettings && ui->tabWidget->indexOf(player_tabs[0]) < 0) {
        if (auto* vlay = qobject_cast<QVBoxLayout*>(player_tabs[0]->layout())) {
            if (ui->consoleInputSettings->parentWidget() != player_tabs[0]) {
                vlay->addWidget(ui->consoleInputSettings, 0);
            }
        }
        ui->consoleInputSettings->setVisible(true);
    }
    return ctrl;
}

bool ConfigureInput::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::Show) {
        if (watched == ui->tabAdvanced) {
            if (ui->consoleInputSettings) {
                ui->consoleInputSettings->setVisible(false);
            }
            return QWidget::eventFilter(watched, event);
        }
        for (std::size_t i = 0; i < player_tabs.size(); ++i) {
            if (watched == player_tabs[i]) {
                if (!player_controllers[i]) {
                    setUpdatesEnabled(false);
                    EnsurePlayerInitialized(i);
                    setUpdatesEnabled(true);
                }
                if (ui->consoleInputSettings) {
                    const bool embedded_externally = (ui->tabWidget->indexOf(player_tabs[i]) < 0);
                    if (embedded_externally) {
                        if (auto* vlay = qobject_cast<QVBoxLayout*>(player_tabs[i]->layout())) {
                            if (ui->consoleInputSettings->parentWidget() != player_tabs[i]) {
                                vlay->addWidget(ui->consoleInputSettings, 0);
                            }
                        }
                    }
                    ui->consoleInputSettings->setVisible(true);
                }
                break;
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

void ConfigureInput::Initialize(InputCommon::InputSubsystem* input_subsystem,
                                std::size_t max_players) {
    m_input_subsystem = input_subsystem;
    m_is_powered_on = system.IsPoweredOn();
    auto& hid_core = system.HIDCore();

    player_tabs = {
        ui->tabPlayer1, ui->tabPlayer2, ui->tabPlayer3, ui->tabPlayer4,
        ui->tabPlayer5, ui->tabPlayer6, ui->tabPlayer7, ui->tabPlayer8,
    };

    connected_controller_checkboxes = {
        ui->checkboxPlayer1Connected, ui->checkboxPlayer2Connected, ui->checkboxPlayer3Connected,
        ui->checkboxPlayer4Connected, ui->checkboxPlayer5Connected, ui->checkboxPlayer6Connected,
        ui->checkboxPlayer7Connected, ui->checkboxPlayer8Connected,
    };

    std::array<QLabel*, 8> connected_controller_labels = {
        ui->label,   ui->label_3, ui->label_4, ui->label_5,
        ui->label_6, ui->label_7, ui->label_8, ui->label_9,
    };

    // Construct ONLY Player 1 eagerly; Players 2..8 hydrate lazily on first tab show
    EnsurePlayerInitialized(0);

    for (std::size_t i = 0; i < player_tabs.size(); ++i) {
        if (i < max_players && player_tabs[i]) {
            player_tabs[i]->installEventFilter(this);
        }
        connect(connected_controller_checkboxes[i], &QCheckBox::clicked, [this, i](bool checked) {
            const bool reconnect_first = !checked &&
                                         i < connected_controller_checkboxes.size() - 1 &&
                                         connected_controller_checkboxes[i + 1]->isChecked();
            PropagatePlayerNumberChanged(i, checked, reconnect_first);
        });
        connect(connected_controller_checkboxes[i], &QCheckBox::STATE_CHANGED,
                [this, i](int state) {
                    if (player_controllers[i]) {
                        player_controllers[i]->ConnectPlayer(state == Qt::Checked);
                    }
                });

        // Remove/hide all the elements that exceed max_players, if applicable.
        if (i >= max_players) {
            ui->tabWidget->removeTab(static_cast<int>(max_players));
            connected_controller_checkboxes[i]->hide();
            connected_controller_labels[i]->hide();
        }
    }

    advanced = new ConfigureInputAdvanced(hid_core, this);

    QHBoxLayout* advancedLayout = new QHBoxLayout(ui->tabAdvanced);
    advancedLayout->setContentsMargins(0, 0, 0, 0);
    auto* adv_scroll = new QScrollArea(ui->tabAdvanced);
    adv_scroll->setWidgetResizable(true);
    adv_scroll->setFrameShape(QFrame::NoFrame);
    adv_scroll->setWidget(advanced);
    advancedLayout->addWidget(adv_scroll);

    connect(advanced, &ConfigureInputAdvanced::CallMouseConfigDialog,
            [this, input_subsystem] {
                CallConfigureDialog<ConfigureMousePanning>(*this, input_subsystem, 0.0f, 1.0f);
            });
    connect(advanced, &ConfigureInputAdvanced::CallDebugControllerDialog,
            [this, input_subsystem, &hid_core] {
                CallConfigureDialog<ConfigureDebugController>(
                    *this, input_subsystem, profiles.get(), hid_core, m_is_powered_on);
            });
    connect(advanced, &ConfigureInputAdvanced::CallTouchscreenConfigDialog,
            [this] { CallConfigureDialog<ConfigureTouchscreenAdvanced>(*this); });
    connect(advanced, &ConfigureInputAdvanced::CallMotionTouchConfigDialog,
            [this, input_subsystem] {
                CallConfigureDialog<ConfigureMotionTouch>(*this, input_subsystem);
            });
    connect(advanced, &ConfigureInputAdvanced::CallRingControllerDialog,
            [this, input_subsystem, &hid_core] {
                CallConfigureDialog<ConfigureRingController>(*this, input_subsystem, hid_core);
            });
    connect(advanced, &ConfigureInputAdvanced::CallCameraDialog, [this, input_subsystem] {
        CallConfigureDialog<ConfigureCamera>(*this, input_subsystem);
    });

    if (ui->tabAdvanced) {
        ui->tabAdvanced->installEventFilter(this);
    }
    connect(ui->tabWidget, &QTabWidget::currentChanged, this, [this](int idx) {
        if (!ui->consoleInputSettings) {
            return;
        }
        const QWidget* cur = ui->tabWidget->widget(idx);
        const bool is_player = std::any_of(player_tabs.begin(), player_tabs.end(),
                                           [cur](QWidget* tab) { return tab && tab == cur; });
        ui->consoleInputSettings->setVisible(is_player);
    });

    connect(ui->vibrationButton, &QPushButton::clicked,
            [this, &hid_core] { CallConfigureDialog<ConfigureVibration>(*this, hid_core); });

    connect(ui->motionButton, &QPushButton::clicked, [this, input_subsystem] {
        CallConfigureDialog<ConfigureMotionTouch>(*this, input_subsystem);
    });

    connect(ui->buttonClearAll, &QPushButton::clicked, [this] { ClearAll(); });
    connect(ui->buttonRestoreDefaults, &QPushButton::clicked, [this] { RestoreDefaults(); });

    RetranslateUI();
    LoadConfiguration();
}

void ConfigureInput::PropagatePlayerNumberChanged(size_t player_index, bool checked,
                                                  bool reconnect_current) {
    connected_controller_checkboxes[player_index]->setChecked(checked);

    if (checked) {
        // Check all previous buttons when checked
        if (player_index > 0) {
            PropagatePlayerNumberChanged(player_index - 1, checked);
        }
    } else {
        // Unchecked all following buttons when unchecked
        if (player_index < connected_controller_checkboxes.size() - 1) {
            PropagatePlayerNumberChanged(player_index + 1, checked);
        }
    }

    if (reconnect_current) {
        connected_controller_checkboxes[player_index]->setCheckState(Qt::Checked);
    }
}

QList<QWidget*> ConfigureInput::GetSubTabs() const {
    return {
        ui->tabPlayer1, ui->tabPlayer2, ui->tabPlayer3, ui->tabPlayer4,  ui->tabPlayer5,
        ui->tabPlayer6, ui->tabPlayer7, ui->tabPlayer8, ui->tabAdvanced,
    };
}

void ConfigureInput::ApplyConfiguration() {
    const bool was_global = Settings::values.players.UsingGlobal();
    Settings::values.players.SetGlobal(true);
    for (std::size_t i = 0; i < player_controllers.size(); ++i) {
        if (!player_controllers[i] && connected_controller_checkboxes[i] &&
            connected_controller_checkboxes[i]->isChecked() != initial_connected_states[i]) {
            EnsurePlayerInitialized(i);
        }
        if (player_controllers[i]) {
            player_controllers[i]->ApplyConfiguration();
        }
    }

    if (advanced) {
        advanced->ApplyConfiguration();
    }

    if (ui->handheldGroup->isVisible()) {
        const bool pre_docked_mode = Settings::IsDockedMode();
        const bool docked_mode_selected = ui->radioDocked->isChecked();
        Settings::values.use_docked_mode.SetValue(
            docked_mode_selected ? Settings::ConsoleMode::Docked : Settings::ConsoleMode::Handheld);
        OnDockedModeChanged(pre_docked_mode, docked_mode_selected, system);
    }

    Settings::values.vibration_enabled.SetValue(ui->vibrationGroup->isChecked());
    Settings::values.motion_enabled.SetValue(ui->motionGroup->isChecked());
    Settings::values.players.SetGlobal(was_global);
}

void ConfigureInput::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        RetranslateUI();
    }

    QWidget::changeEvent(event);
}

void ConfigureInput::RetranslateUI() {
    ui->retranslateUi(this);

    QFont title_font = font();
    title_font.setPixelSize(12);
    title_font.setBold(true);
    const QFontMetrics title_fm(title_font);
    for (auto* box : findChildren<QGroupBox*>()) {
        if (box->title().size() > 3) {
            const int title_w =
                title_fm.horizontalAdvance(box->title()) + (box->isCheckable() ? 64 : 40);
            if (box->minimumWidth() < title_w) {
                box->setMinimumWidth(title_w);
            }
        }
    }
}

void ConfigureInput::LoadConfiguration() {
    const auto* handheld = system.HIDCore().GetEmulatedController(Core::HID::NpadIdType::Handheld);

    LoadPlayerControllerIndices();
    UpdateDockedState(handheld->IsConnected());

    ui->vibrationGroup->setChecked(Settings::values.vibration_enabled.GetValue());
    ui->motionGroup->setChecked(Settings::values.motion_enabled.GetValue());
}

void ConfigureInput::LoadPlayerControllerIndices() {
    for (std::size_t i = 0; i < connected_controller_checkboxes.size(); ++i) {
        if (i == 0) {
            auto* handheld =
                system.HIDCore().GetEmulatedController(Core::HID::NpadIdType::Handheld);
            if (handheld->IsConnected()) {
                initial_connected_states[i] = true;
                connected_controller_checkboxes[i]->setChecked(true);
                continue;
            }
        }
        const auto* controller = system.HIDCore().GetEmulatedControllerByIndex(i);
        const bool is_conn = controller->IsConnected();
        initial_connected_states[i] = is_conn;
        connected_controller_checkboxes[i]->setChecked(is_conn);
    }
}

void ConfigureInput::ClearAll() {
    ConfigureInputPlayer* player_tab = nullptr;
    for (std::size_t i = 0; i < player_tabs.size(); ++i) {
        if (player_tabs[i] &&
            (player_tabs[i]->isVisible() || ui->consoleInputSettings->parentWidget() == player_tabs[i])) {
            player_tab = EnsurePlayerInitialized(i);
            break;
        }
    }
    if (!player_tab) {
        const int idx = std::clamp(ui->tabWidget->currentIndex(), 0,
                                   static_cast<int>(player_controllers.size()) - 1);
        player_tab = EnsurePlayerInitialized(static_cast<std::size_t>(idx));
    }
    if (player_tab) {
        player_tab->ClearAll();
    }
}

void ConfigureInput::RestoreDefaults() {
    ConfigureInputPlayer* player_tab = nullptr;
    for (std::size_t i = 0; i < player_tabs.size(); ++i) {
        if (player_tabs[i] &&
            (player_tabs[i]->isVisible() || ui->consoleInputSettings->parentWidget() == player_tabs[i])) {
            player_tab = EnsurePlayerInitialized(i);
            break;
        }
    }
    if (!player_tab) {
        const int idx = std::clamp(ui->tabWidget->currentIndex(), 0,
                                   static_cast<int>(player_controllers.size()) - 1);
        player_tab = EnsurePlayerInitialized(static_cast<std::size_t>(idx));
    }
    if (player_tab) {
        player_tab->RestoreDefaults();
    }

    ui->radioDocked->setChecked(true);
    ui->radioUndocked->setChecked(false);
    ui->vibrationGroup->setChecked(true);
    ui->motionGroup->setChecked(true);
}

void ConfigureInput::UpdateDockedState(bool is_handheld) {
    // Disallow changing the console mode if the controller type is handheld.
    ui->radioDocked->setEnabled(!is_handheld);
    ui->radioUndocked->setEnabled(!is_handheld);

    ui->radioDocked->setChecked(Settings::IsDockedMode());
    ui->radioUndocked->setChecked(!Settings::IsDockedMode());

    // Also force into undocked mode if the controller type is handheld.
    if (is_handheld) {
        ui->radioUndocked->setChecked(true);
    }
}

void ConfigureInput::UpdateAllInputDevices() {
    for (const auto& player : player_controllers) {
        if (player) {
            player->UpdateInputDeviceCombobox();
        }
    }
}

void ConfigureInput::UpdateAllInputProfiles(std::size_t player_index) {
    for (std::size_t i = 0; i < player_controllers.size(); ++i) {
        if (i == player_index || !player_controllers[i]) {
            continue;
        }

        player_controllers[i]->UpdateInputProfiles();
    }
}
