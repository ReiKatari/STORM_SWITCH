#include "video_core/frame_gen/lossless_dll.h"
// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2016 Citra Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <functional>
#include <vector>
#include <QBoxLayout>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QGroupBox>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPixmap>
#include <QPushButton>
#include <QApplication>
#include <QDialog>
#include <QFrame>
#include <QHeaderView>
#include <QKeyEvent>
#include <QListWidget>
#include <QScreen>
#include <QSettings>
#include <QSlider>
#include <QStringLiteral>
#include <QtCore/qobjectdefs.h>
#include <qabstractbutton.h>
#include <qcoreevent.h>
#include <qglobal.h>
#include <vulkan/vulkan_core.h>

#include "common/common_types.h"
#include "common/settings.h"
#include "common/settings_enums.h"
#include "core/core.h"
#include "qt_common/config/uisettings.h"
#include "qt_common/util/vk.h"
#include "ui_configure_graphics.h"
#include "storm_switch/configuration/configuration_shared.h"
#include <QFileDialog>
#include <QMessageBox>
#include <filesystem>
#include "common/fs/fs_paths.h"
#include "common/fs/path_util.h"
#include "storm_switch/common/storm_theme.h"
#include "storm_switch/configuration/configure_graphics.h"
#include "storm_switch/post_processing_dialog.h"
#include "storm_switch/settings_profiles_dialog.h"
#include "storm_switch/game_fix_dialog.h"
#include "storm_switch/configuration/retroarch_shader_catalog.h"
#include "storm_switch/common/storm_lang.h"
#include "storm_switch/configuration/shared_widget.h"


namespace {

class SearchableRetroArchCombo : public QComboBox {
public:
    explicit SearchableRetroArchCombo(QWidget* parent = nullptr) : QComboBox(parent) {
        setMinimumHeight(32);
        setMinimumWidth(0);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        setMinimumContentsLength(8);
    }

    void showPopup() override {
        hidePopup();
        const int cur_idx = std::max(0, currentIndex());
        StormShaders::ShowSearchableShaderPopup(this, cur_idx, [this](int chosen_idx) {
            if (chosen_idx >= 0 && chosen_idx < count()) {
                setCurrentIndex(chosen_idx);
                emit activated(chosen_idx);
            }
        });
    }
};

} // anonymous namespace

ConfigureGraphics::ConfigureGraphics(
    const Core::System& system_, std::vector<VkDeviceInfo::Record>& records_,
    const std::function<void()>& expose_compute_option_,
    const std::function<void(Settings::AspectRatio, Settings::ResolutionSetup)>&
        update_aspect_ratio_,
    std::shared_ptr<std::vector<ConfigurationShared::Tab*>> group_,
    const ConfigurationShared::Builder& builder, QWidget* parent)
    : ConfigurationShared::Tab(group_, parent), ui{std::make_unique<Ui::ConfigureGraphics>()},
      records{records_}, expose_compute_option{expose_compute_option_},
      update_aspect_ratio{update_aspect_ratio_}, system{system_},
      combobox_translations{builder.ComboboxTranslations()} {
    vulkan_device = Settings::values.vulkan_device.GetValue();
    RetrieveVulkanDevices();

    ui->setupUi(this);

    Setup(builder);

    for (const auto& device : vulkan_devices) {
        vulkan_device_combobox->addItem(device);
    }

    UpdateBackgroundColorButton(QColor::fromRgb(Settings::values.bg_red.GetValue(),
                                                Settings::values.bg_green.GetValue(),
                                                Settings::values.bg_blue.GetValue()));
    UpdateAPILayout();
    PopulateVSyncModeSelection(true); //< must happen after UpdateAPILayout

    connect(api_combobox, qOverload<int>(&QComboBox::activated), this, [this] {
        UpdateAPILayout();
        PopulateVSyncModeSelection(false);
        ConfigurationShared::NotifyGlobalSettingChanged();
    });
    connect(vulkan_device_combobox, qOverload<int>(&QComboBox::activated), this,
            [this](int device) {
                UpdateDeviceSelection(device);
                PopulateVSyncModeSelection(false);
            });
    connect(ui->bg_button, &QPushButton::clicked, this, [this] {
        const QColor new_bg_color = QColorDialog::getColor(bg_color);
        if (!new_bg_color.isValid()) {
            return;
        }
        UpdateBackgroundColorButton(new_bg_color);
    });

    const auto update_screenshot_info = [this]() {
        if (!aspect_ratio_combobox || !resolution_combobox || !update_aspect_ratio) {
            return;
        }
        const auto it_aspect = combobox_translations.find(
            Settings::EnumMetadata<Settings::AspectRatio>::Index());
        const auto it_res = combobox_translations.find(
            Settings::EnumMetadata<Settings::ResolutionSetup>::Index());
        if (it_aspect == combobox_translations.end() || it_res == combobox_translations.end()) {
            return;
        }
        const auto ratio_index = aspect_ratio_combobox->currentIndex();
        const auto res_index = resolution_combobox->currentIndex();
        if (ratio_index < 0 || static_cast<size_t>(ratio_index) >= it_aspect->second.size() ||
            res_index < 0 || static_cast<size_t>(res_index) >= it_res->second.size()) {
            return;
        }
        const auto ratio =
            static_cast<Settings::AspectRatio>(it_aspect->second[ratio_index].first);
        const auto setup =
            static_cast<Settings::ResolutionSetup>(it_res->second[res_index].first);

        update_aspect_ratio(ratio, setup);
    };

    connect(aspect_ratio_combobox, QOverload<int>::of(&QComboBox::currentIndexChanged),
            update_screenshot_info);
    connect(resolution_combobox, QOverload<int>::of(&QComboBox::currentIndexChanged),
            update_screenshot_info);

    api_combobox->setEnabled(!UISettings::values.has_broken_vulkan && api_combobox->isEnabled());
    ui->api_widget->setEnabled(
        (!UISettings::values.has_broken_vulkan || Settings::IsConfiguringGlobal()) &&
        ui->api_widget->isEnabled());

    if (Settings::IsConfiguringGlobal()) {
        ui->bg_widget->setEnabled(Settings::values.bg_red.UsingGlobal());
    }
    RetranslateUI();

    SetupPerformancePresets();
    ConfigurationShared::RegisterReloadCallback(reinterpret_cast<uintptr_t>(this), [this]() {
        UpdatePresetSelection();
    });
}

void ConfigureGraphics::PopulateVSyncModeSelection(bool use_setting) {
    if (!vsync_mode_combobox) {
        return;
    }
    const Settings::RendererBackend backend{GetCurrentGraphicsBackend()};
    if (backend == Settings::RendererBackend::Null) {
        vsync_mode_combobox->setEnabled(false);
        return;
    }
    vsync_mode_combobox->setEnabled(true);

    const int current_index = vsync_mode_combobox->currentIndex();
    const auto current_mode =
        current_index < 0 || static_cast<size_t>(current_index) >= vsync_mode_combobox_enum_map.size() || use_setting
            ? VSyncSettingToMode(Settings::values.vsync_mode.GetValue())
            : vsync_mode_combobox_enum_map[current_index];
    int index{};
    const int device{vulkan_device_combobox ? vulkan_device_combobox->currentIndex() : -1};

    const auto& present_modes =
        backend == Settings::RendererBackend::Vulkan && device > -1 && static_cast<size_t>(device) < device_present_modes.size()
            ? device_present_modes[device]
            : default_present_modes;

    const bool blocked = vsync_mode_combobox->blockSignals(true);
    vsync_mode_combobox->clear();
    vsync_mode_combobox_enum_map.clear();
    vsync_mode_combobox_enum_map.reserve(present_modes.size());
    int matched_index = -1;
    int fifo_index = -1;
    for (const auto present_mode : present_modes) {
        const auto mode_name = TranslateVSyncMode(present_mode, backend);
        if (mode_name.isEmpty()) {
            continue;
        }

        vsync_mode_combobox->insertItem(index, mode_name);
        vsync_mode_combobox_enum_map.push_back(present_mode);
        if (present_mode == current_mode) {
            matched_index = index;
        }
        if (present_mode == VK_PRESENT_MODE_FIFO_KHR) {
            fifo_index = index;
        }
        index++;
    }
    if (matched_index >= 0) {
        vsync_mode_combobox->setCurrentIndex(matched_index);
    } else if (fifo_index >= 0) {
        // E-09: Deterministic fallback to FIFO when a previously saved mode (e.g. Mailbox)
        // is unsupported by the selected Vulkan driver.
        vsync_mode_combobox->setCurrentIndex(fifo_index);
    } else if (vsync_mode_combobox->count() > 0) {
        vsync_mode_combobox->setCurrentIndex(0);
    }
    vsync_mode_combobox->blockSignals(blocked);

    const s32 active_raw = Settings::values.active_present_mode.load(std::memory_order_relaxed);
    if (backend == Settings::RendererBackend::Vulkan && active_raw >= 0 &&
        active_raw <= static_cast<s32>(Settings::VSyncMode::FifoRelaxed)) {
        const auto active_mode = VSyncSettingToMode(static_cast<Settings::VSyncMode>(active_raw));
        const QString active_label = TranslateVSyncMode(active_mode, backend);
        vsync_mode_combobox->setToolTip(StormLang(
            QStringLiteral("Фактический режим Vulkan swapchain: %1"),
            QStringLiteral("Active Vulkan swapchain mode: %1"),
            QStringLiteral("Aktiver Vulkan-Swapchain-Modus: %1"),
            QStringLiteral("Mode swapchain Vulkan actif : %1"),
            QStringLiteral("当前 Vulkan 交换链模式：%1"),
            QStringLiteral("現在の Vulkan スワップチェーンモード: %1")).arg(active_label));
    } else {
        vsync_mode_combobox->setToolTip(QString{});
    }

    if (!Settings::IsConfiguringGlobal() && vsync_restore_global_button) {
        vsync_restore_global_button->setVisible(!Settings::values.vsync_mode.UsingGlobal());

        const Settings::VSyncMode global_vsync_mode = Settings::values.vsync_mode.GetValue(true);
        vsync_restore_global_button->setEnabled(
            ((backend == Settings::RendererBackend::OpenGL_GLSL ||
              backend == Settings::RendererBackend::OpenGL_GLASM ||
              backend == Settings::RendererBackend::OpenGL_SPIRV) &&
             (global_vsync_mode == Settings::VSyncMode::Immediate ||
              global_vsync_mode == Settings::VSyncMode::Fifo)) ||
            backend == Settings::RendererBackend::Vulkan);
    }
}

void ConfigureGraphics::UpdateVsyncSetting() const {
    const Settings::RendererBackend backend{GetCurrentGraphicsBackend()};
    if (backend == Settings::RendererBackend::Null || !vsync_mode_combobox) {
        return;
    }

    const int current_index = vsync_mode_combobox->currentIndex();
    if (current_index < 0 || static_cast<size_t>(current_index) >= vsync_mode_combobox_enum_map.size()) {
        return;
    }

    const auto mode = vsync_mode_combobox_enum_map[current_index];
    const auto vsync_mode = PresentModeToSetting(mode);
    if (Settings::IsConfiguringGlobal()) {
        Settings::values.vsync_mode.SetGlobal(true);
    }
    Settings::values.vsync_mode.SetValue(vsync_mode);
}

void ConfigureGraphics::UpdateDriverDetails(int device) {
    if (!m_driver_details_widget || !m_driver_details_label) return;
    const bool is_vulkan = GetCurrentGraphicsBackend() == Settings::RendererBackend::Vulkan;
    m_driver_details_widget->setVisible(is_vulkan);
    if (!is_vulkan) return;

    if (device < 0 || static_cast<size_t>(device) >= records.size()) {
        m_driver_details_label->setText(StormLang(
            QStringLiteral("<b>Драйвер:</b> Системный Vulkan"),
            QStringLiteral("<b>Driver:</b> System Vulkan")));
        return;
    }

    const auto& rec = records[device];
    std::string cur_lang = UISettings::values.language.GetValue();
    if (cur_lang.empty()) {
        cur_lang = QLocale::system().name().toStdString();
    }

    const QString orig_family = QString::fromStdString(rec.driver_family.empty() ? "Mesa / Generic" : rec.driver_family);
    const QString family_tr = StormLookupMultiLang(orig_family, cur_lang);
    QString family = !family_tr.isEmpty() ? family_tr : orig_family;
    if (family == orig_family && cur_lang.rfind("ru", 0) == 0) {
        if (orig_family.contains(QStringLiteral("NVIDIA"), Qt::CaseInsensitive)) family = QStringLiteral("Проприетарный драйвер NVIDIA");
        else if (orig_family.contains(QStringLiteral("AMD"), Qt::CaseInsensitive)) family = QStringLiteral("Проприетарный драйвер AMD Adrenalin");
        else if (orig_family.contains(QStringLiteral("Intel"), Qt::CaseInsensitive)) family = QStringLiteral("Драйвер Intel Arc / Iris");
        else if (orig_family.contains(QStringLiteral("Turnip"), Qt::CaseInsensitive)) family = QStringLiteral("Открытый драйвер Mesa Turnip (Adreno)");
        else if (orig_family.contains(QStringLiteral("PanVK"), Qt::CaseInsensitive)) family = QStringLiteral("Открытый драйвер Mesa PanVK (Mali / Immortalis)");
        else if (orig_family.contains(QStringLiteral("RADV"), Qt::CaseInsensitive)) family = QStringLiteral("Открытый драйвер Mesa RADV (AMD RDNA)");
        else if (orig_family.contains(QStringLiteral("ANV"), Qt::CaseInsensitive)) family = QStringLiteral("Открытый драйвер Mesa ANV (Intel)");
        else if (orig_family.contains(QStringLiteral("NVK"), Qt::CaseInsensitive)) family = QStringLiteral("Открытый драйвер Mesa NVK (NVIDIA)");
    }

    QString ver = QString::fromStdString(rec.driver_version);
    QString vk_ver = QString::fromStdString(rec.vulkan_version);

    QString exts_str;
    if (!rec.key_extensions.empty()) {
        QStringList ext_list;
        for (const auto& ext : rec.key_extensions) {
            const QString orig_ext = QString::fromStdString(ext);
            const QString ext_tr = StormLookupMultiLang(orig_ext, cur_lang);
            QString final_ext = !ext_tr.isEmpty() ? ext_tr : orig_ext;
            if (final_ext == orig_ext && cur_lang.rfind("ru", 0) == 0) {
                if (orig_ext == QStringLiteral("Dynamic Rendering")) final_ext = QStringLiteral("Динамический рендеринг");
                else if (orig_ext == QStringLiteral("Descriptor Indexing")) final_ext = QStringLiteral("Индексация дескрипторов");
                else if (orig_ext == QStringLiteral("Timeline Semaphore")) final_ext = QStringLiteral("Семафоры временной шкалы");
                else if (orig_ext == QStringLiteral("Synchronization2")) final_ext = QStringLiteral("Синхронизация 2.0");
                else if (orig_ext == QStringLiteral("Extended Dynamic State")) final_ext = QStringLiteral("Расширенное динамическое состояние (EDS)");
                else if (orig_ext == QStringLiteral("Maintenance4")) final_ext = QStringLiteral("Оптимизация конвейера (Maintenance4)");
                else if (orig_ext == QStringLiteral("Maintenance5")) final_ext = QStringLiteral("Оптимизация конвейера (Maintenance5)");
                else if (orig_ext == QStringLiteral("Custom Border Color")) final_ext = QStringLiteral("Пользовательский цвет границ");
                else if (orig_ext == QStringLiteral("Robustness2")) final_ext = QStringLiteral("Защита памяти ГПУ (Robustness2)");
                else if (orig_ext == QStringLiteral("Transform Feedback")) final_ext = QStringLiteral("Обратная связь трансформации");
                else if (orig_ext == QStringLiteral("Float16/Int8")) final_ext = QStringLiteral("Поддержка Float16 / Int8");
                else if (orig_ext == QStringLiteral("Fragment Shader Barycentric")) final_ext = QStringLiteral("Барицентрические координаты фрагментного шейдера");
            }
            ext_list.append(final_ext);
        }
        exts_str = ext_list.join(QStringLiteral(", "));
    } else {
        exts_str = StormLang(
            QStringLiteral("Базовый набор расширений"),
            QStringLiteral("Core Vulkan extensions"));
    }

    QString text = QStringLiteral(
        "<div style='line-height: 135%;'>"
        "<b>%1:</b> <span style='color: %8; font-weight: bold;'>%2</span><br>"
        "<b>%3:</b> %4 (Vulkan API %5)<br>"
        "<b>%6:</b> <span style='color: #98c379;'>%7</span>"
        "</div>"
    ).arg(
        StormLang(QStringLiteral("Семейство драйвера"), QStringLiteral("Driver Family")),
        family,
        StormLang(QStringLiteral("Версия"), QStringLiteral("Version")),
        ver,
        vk_ver,
        StormLang(QStringLiteral("Ключевые расширения"), QStringLiteral("Key Extensions")),
        exts_str,
        StormTheme::GetThemePalette().accent
    );

    m_driver_details_label->setText(text);
}

void ConfigureGraphics::UpdateDeviceSelection(int device) {
    if (device == -1) {
        return;
    }
    if (GetCurrentGraphicsBackend() == Settings::RendererBackend::Vulkan) {
        vulkan_device = device;
    }
    UpdateDriverDetails(device);
}

ConfigureGraphics::~ConfigureGraphics() {
    ConfigurationShared::UnregisterReloadCallback(reinterpret_cast<uintptr_t>(this));
}

void ConfigureGraphics::UpdateDepth3DState() {
    bool enabled = Settings::values.depth_3d_mode.GetValue() != Settings::Depth3DMode::Off;
    if (depth_3d_mode_combobox && depth_3d_mode_combobox->currentIndex() >= 0) {
        const QVariant item_data = depth_3d_mode_combobox->currentData();
        const u32 val = item_data.isValid() ? item_data.toUInt()
                                            : static_cast<u32>(depth_3d_mode_combobox->currentIndex());
        enabled = (val != static_cast<u32>(Settings::Depth3DMode::Off));
    }
    if (depth_3d_strength_widget) depth_3d_strength_widget->setEnabled(enabled);
    if (depth_3d_convergence_widget) depth_3d_convergence_widget->setEnabled(enabled);
    if (depth_3d_swap_eyes_widget) depth_3d_swap_eyes_widget->setEnabled(enabled);
}

void ConfigureGraphics::UpdateFsrSliderState() {
    if (!scaling_filter_combobox || !fsr_sharpening_widget) {
        return;
    }
    bool is_fsr = false;
    const int current = scaling_filter_combobox->currentIndex();
    if (current >= 0) {
        const QVariant item_data = scaling_filter_combobox->itemData(current);
        if (item_data.isValid()) {
            const auto filter = static_cast<Settings::ScalingFilter>(item_data.toUInt());
            is_fsr = (filter == Settings::ScalingFilter::Fsr || filter == Settings::ScalingFilter::Fsr3 ||
                      filter == Settings::ScalingFilter::Fsr31);
        } else {
            const auto it = combobox_translations.find(Settings::EnumMetadata<Settings::ScalingFilter>::Index());
            if (it != combobox_translations.end() && static_cast<size_t>(current) < it->second.size()) {
                const auto filter = static_cast<Settings::ScalingFilter>(it->second[current].first);
                is_fsr = (filter == Settings::ScalingFilter::Fsr || filter == Settings::ScalingFilter::Fsr3 ||
                          filter == Settings::ScalingFilter::Fsr31);
            }
        }
    }
    // Issue #120 / GH-139: Independent sharpening slider & FSR2 quality mode are available across scaling filters.
    fsr_sharpening_widget->setVisible(true);
    fsr_sharpening_widget->setEnabled(true);
    if (fsr2_quality_widget) {
        fsr2_quality_widget->setVisible(true);
        fsr2_quality_widget->setEnabled(true);
    }
}

void ConfigureGraphics::SetConfiguration() {
    UpdatePresetSelection();
    UpdateFsrSliderState();
    if (api_combobox) {
        const auto backend = Settings::values.renderer_backend.GetValue();
        const int index = FindIndex(Settings::EnumMetadata<Settings::RendererBackend>::Index(), static_cast<int>(backend));
        if (index >= 0 && index < api_combobox->count()) {
            const bool blocked = api_combobox->blockSignals(true);
            api_combobox->setCurrentIndex(index);
            api_combobox->blockSignals(blocked);
        }
    }
    auto* shader_combo = findChild<QComboBox*>(QStringLiteral("retroarchShaderCombo"));
    if (shader_combo && shader_combo->count() > 0) {
        const int saved_idx = std::clamp(Settings::values.post_processing_shader.GetValue(), 0, shader_combo->count() - 1);
        const bool blocked = shader_combo->blockSignals(true);
        shader_combo->setCurrentIndex(saved_idx);
        shader_combo->blockSignals(blocked);
    }
    UpdateAPILayout();
    PopulateVSyncModeSelection(true);
    UpdatePostProcessingStatus();
}

void ConfigureGraphics::Setup(const ConfigurationShared::Builder& builder) {
    QLayout* api_layout = ui->api_widget->layout();
    QWidget* api_grid_widget = new QWidget(this);
    QVBoxLayout* api_grid_layout = new QVBoxLayout(api_grid_widget);
    api_grid_layout->setContentsMargins(0, 0, 0, 0);
    api_grid_layout->setSpacing(6);
    api_layout->addWidget(api_grid_widget);

    // 1-Click Performance Presets Bar
    const auto presets_pal = StormTheme::GetThemePalette();
    const QColor presets_acc(presets_pal.accent);
    auto* presets_frame = new QFrame(api_grid_widget);
    presets_frame->setStyleSheet(QStringLiteral(
        "QFrame {"
        "    background-color: %1;"
        "    border: none;"
        "    border-radius: 8px;"
        "}"
    ).arg(presets_pal.card));
    auto* presets_vbox = new QVBoxLayout(presets_frame);
    presets_vbox->setContentsMargins(10, 8, 10, 8);
    presets_vbox->setSpacing(8);

    auto* presets_title = new QLabel(StormLang(
        QStringLiteral("<b>Быстрые профили графики и производительности (в 1 клик):</b>"),
        QStringLiteral("<b>1-Click Graphics and Performance Presets:</b>")), presets_frame);
    presets_title->setObjectName(QStringLiteral("presetsTitleLabel"));
    presets_title->setWordWrap(false);
    presets_title->setStyleSheet(QStringLiteral("color: %1; font-size: 11.5px; border: none; background: transparent;").arg(presets_pal.accent));
    presets_vbox->addWidget(presets_title);

    auto* presets_hbox = new QHBoxLayout();
    presets_hbox->setSpacing(8);

    const auto make_preset_btn = [&](const QString& obj_name, const QString& text, const QString& tip, auto apply_fn) {
        auto* btn = new QPushButton(text, presets_frame);
        btn->setObjectName(obj_name);
        btn->setToolTip(tip);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setStyleSheet(QStringLiteral(
            "QPushButton {"
            "    background: %1;"
            "    color: %2;"
            "    font-weight: 600;"
            "    font-size: 11.5px;"
            "    padding: 6px 12px;"
            "    border-radius: 6px;"
            "    border: none;"
            "}"
            "QPushButton:hover {"
            "    background: %3;"
            "    color: %4;"
            "    border: none;"
            "}"
            "QPushButton:pressed {"
            "    background: %5;"
            "    border: none;"
            "}"
        ).arg(presets_pal.cardAlt, presets_pal.textPrimary, presets_pal.surface, presets_pal.accent, presets_pal.bg));
        connect(btn, &QPushButton::clicked, this, [this, apply_fn]() {
            apply_fn();
            Settings::UpdateGPUAccuracy();
            if (system.IsPoweredOn()) {
                Settings::RequestResolutionUpdate();
            } else {
                Settings::UpdateRescalingInfo();
            }
            SetConfiguration();
            ConfigurationShared::ReloadAllActiveWidgets();
            ConfigurationShared::NotifyGlobalSettingChanged();
        });
        presets_hbox->addWidget(btn);
    };

    const auto set_preset = [](auto& setting, auto val) {
        setting.SetGlobal(Settings::IsConfiguringGlobal());
        setting.SetValue(val);
    };

    make_preset_btn(
        QStringLiteral("presetBtnMaxFps"),
        StormLang(QStringLiteral("Максимум FPS"), QStringLiteral("Maximum FPS")),
        StormLang(QStringLiteral("Максимальная скорость: точность ГП «Низкая», асинхронные шейдеры"),
                  QStringLiteral("Maximum speed: Low GPU accuracy, async shaders")),
        [set_preset]() {
            set_preset(Settings::values.gpu_accuracy, Settings::GpuAccuracy::Low);
            set_preset(Settings::values.astc_recompression, Settings::AstcRecompression::Uncompressed);
            set_preset(Settings::values.use_asynchronous_shaders, true);
            set_preset(Settings::values.async_presentation, true);
            set_preset(Settings::values.use_reactive_flushing, false);
            set_preset(Settings::values.storm_lowend_turbo, true);
        });

    make_preset_btn(
        QStringLiteral("presetBtnBalanced"),
        StormLang(QStringLiteral("Сбалансированный"), QStringLiteral("Balanced")),
        StormLang(QStringLiteral("Рекомендуемый баланс качества и 60 FPS для большинства игр Switch"),
                  QStringLiteral("Recommended balance of quality and 60 FPS for most Switch games")),
        [set_preset]() {
            set_preset(Settings::values.gpu_accuracy, Settings::GpuAccuracy::Normal);
            set_preset(Settings::values.resolution_setup, Settings::ResolutionSetup::Res1X);
            set_preset(Settings::values.astc_recompression, Settings::AstcRecompression::Uncompressed);
            set_preset(Settings::values.use_asynchronous_shaders, true);
            set_preset(Settings::values.async_presentation, true);
            set_preset(Settings::values.use_reactive_flushing, true);
            set_preset(Settings::values.anti_aliasing, Settings::AntiAliasing::Fxaa);
            set_preset(Settings::values.scaling_filter, Settings::ScalingFilter::Fsr);
            set_preset(Settings::values.storm_lowend_turbo, false);
        });

    make_preset_btn(
        QStringLiteral("presetBtnUltra"),
        StormLang(QStringLiteral("Ультра 2K/4K"), QStringLiteral("Ultra 2K/4K")),
        StormLang(QStringLiteral("Максимальная графика: 2X разрешение, SMAA, анизотропная фильтрация 16x"),
                  QStringLiteral("Ultra graphics: 2X resolution, SMAA, 16x anisotropic filtering")),
        [set_preset]() {
            set_preset(Settings::values.gpu_accuracy, Settings::GpuAccuracy::High);
            set_preset(Settings::values.resolution_setup, Settings::ResolutionSetup::Res2X);
            set_preset(Settings::values.scaling_filter, Settings::ScalingFilter::Fsr);
            set_preset(Settings::values.anti_aliasing, Settings::AntiAliasing::Smaa);
            set_preset(Settings::values.max_anisotropy, Settings::AnisotropyMode::X16);
            set_preset(Settings::values.astc_recompression, Settings::AstcRecompression::Uncompressed);
            set_preset(Settings::values.use_reactive_flushing, true);
            set_preset(Settings::values.storm_lowend_turbo, false);
        });

    make_preset_btn(
        QStringLiteral("presetBtnEco"),
        StormLang(QStringLiteral("Тихий / Эко-режим"), QStringLiteral("Quiet / Eco Mode")),
        StormLang(QStringLiteral("Для тихой работы и ноутбуков: экономия видеопамяти и термоконтроль"),
                  QStringLiteral("For quiet operation and laptops: VRAM saving and thermal control")),
        [set_preset]() {
            set_preset(Settings::values.gpu_accuracy, Settings::GpuAccuracy::Low);
            set_preset(Settings::values.resolution_setup, Settings::ResolutionSetup::Res1X);
            set_preset(Settings::values.astc_recompression, Settings::AstcRecompression::Bc3);
            set_preset(Settings::values.eco_thermal_mode, true);
            set_preset(Settings::values.eco_frame_pacing, true);
            set_preset(Settings::values.smart_shader_throttle, true);
            set_preset(Settings::values.storm_lowend_turbo, true);
        });

    presets_vbox->addLayout(presets_hbox);
    api_grid_layout->addWidget(presets_frame);

    QLayout& graphics_layout = *ui->graphics_widget->layout();

    std::map<u32, QWidget*> hold_graphics;
    std::map<u32, QWidget*> hold_frame_gen;
    std::map<u32, QWidget*> hold_depth_3d;
    std::vector<QWidget*> hold_api;

    const auto is_depth_3d_setting = [](u32 id) {
        return id == Settings::values.depth_3d_mode.Id() ||
               id == Settings::values.depth_3d_strength.Id() ||
               id == Settings::values.depth_3d_convergence.Id() ||
               id == Settings::values.depth_3d_swap_eyes.Id();
    };

    const auto is_frame_gen_setting = [](u32 id) {
        return id == Settings::values.frame_gen.Id() ||
               id == Settings::values.frame_gen_multiplier.Id() ||
               id == Settings::values.frame_gen_target_rate.Id() ||
               id == Settings::values.frame_gen_flow_scale_auto.Id() ||
               id == Settings::values.frame_gen_flow_scale.Id() ||
               id == Settings::values.frame_gen_queue_target.Id() ||
               id == Settings::values.frame_gen_fp16.Id() ||
               id == Settings::values.frame_gen_dump_flow.Id();
    };

    const auto is_post_proc_setting = [](u32 id) {
        return id == Settings::values.post_proc_enabled.Id() ||
               id == Settings::values.post_proc_sharpening.Id() ||
               id == Settings::values.post_proc_vibrance.Id() ||
               id == Settings::values.post_proc_saturation.Id() ||
               id == Settings::values.post_proc_contrast.Id() ||
               id == Settings::values.post_proc_brightness.Id() ||
               id == Settings::values.post_proc_gamma.Id() ||
               id == Settings::values.post_proc_bloom.Id() ||
               id == Settings::values.post_proc_hdr_tonemap.Id() ||
               id == Settings::values.post_proc_temperature.Id() ||
               id == Settings::values.post_proc_vignette.Id() ||
               id == Settings::values.post_proc_deband.Id() ||
               id == Settings::values.post_proc_scanlines.Id();
    };

    for (const auto setting : Settings::values.linkage.by_category[Settings::Category::Renderer]) {
        if (setting->Id() == Settings::values.post_processing_shader.Id() ||
            is_post_proc_setting(setting->Id())) {
            continue;
        }
        ConfigurationShared::Widget* widget = [&]() {
            if (setting->Id() == Settings::values.fsr_sharpening_slider.Id()) {
                // FSR needs a reversed slider and a 0.5 multiplier
                return builder.BuildWidget(
                    setting, apply_funcs, ConfigurationShared::RequestType::ReverseSlider, true,
                    0.5f, nullptr, tr("%", "FSR/SGSR sharpening percentage (e.g. 50%)"));
            } else if (setting->Id() == Settings::values.depth_3d_strength.Id() ||
                       setting->Id() == Settings::values.depth_3d_convergence.Id()) {
                return builder.BuildWidget(
                    setting, apply_funcs, ConfigurationShared::RequestType::Slider, true,
                    1.0f, nullptr, QStringLiteral("%"));
            } else if (setting->Id() == Settings::values.frame_skip.Id()) {
                return builder.BuildWidget(setting, apply_funcs, ConfigurationShared::RequestType::SpinBox);
            } else {
                return builder.BuildWidget(setting, apply_funcs);
            }
        }();

        if (widget == nullptr) {
            continue;
        }
        if (!widget->Valid()) {
            widget->deleteLater();
            continue;
        }

        if (setting->Id() == Settings::values.gpu_accuracy.Id()) {
            widget->setToolTip(StormLang(
                QStringLiteral("Точность вычислений GPU (в Ryujinx: GPU Buffer Reads).\n«Нормальный/Быстрый» - расслабленная синхронизация буферов для максимального FPS.\n«Высокий» - попиксельная точность FP32 и строгие барьеры обратной связи буферов, исправляет темные текстуры и графические артефакты."),
                QStringLiteral("GPU Calculation Accuracy (Ryujinx equivalent: GPU Buffer Reads).\n'Normal/Fast' uses relaxed buffer synchronization for higher framerates.\n'High' enforces strict FP32 precision and memory feedback barriers, fixing missing lighting and black textures.")));
        } else if (setting->Id() == Settings::values.use_asynchronous_gpu_emulation.Id()) {
            widget->setToolTip(StormLang(
                QStringLiteral("Асинхронная эмуляция GPU (в Ryujinx: Multi-Thread Rendering).\nВыносит команды рендеринга видеоядра в отдельный поток процессора, кардинально повышая производительность на многоядерных ЦП."),
                QStringLiteral("Asynchronous GPU Emulation (Ryujinx equivalent: Multi-Thread Rendering).\nOffloads GPU command processing to a dedicated CPU thread, dramatically improving framerate on multi-core processors.")));
        } else if (setting->Id() == Settings::values.frame_skip.Id()) {
            widget->setObjectName(QStringLiteral("frameSkipSettingWidget"));
        }

        if (setting->Id() == Settings::values.renderer_backend.Id()) {
            // Add the renderer combobox now so it's at the top
            api_grid_layout->addWidget(widget);
            api_combobox = widget->combobox;
            api_restore_global_button = widget->restore_button;
            if (!Settings::IsConfiguringGlobal()) {
                api_restore_global_button->connect(api_restore_global_button,
                                                   &QAbstractButton::clicked,
                                                   [this](bool) { UpdateAPILayout(); });
                // Detach API's restore button and place it where we want
                // Lets us put it on the side, and it will automatically scale if there's a
                // second combobox (vulkan_device)
                widget->layout()->removeWidget(api_restore_global_button);
                api_layout->addWidget(api_restore_global_button);
            }
        } else if (setting->Id() == Settings::values.vulkan_device.Id()) {
            // Keep track of vulkan_device's combobox so we can populate it
            hold_api.push_back(widget);
            vulkan_device_combobox = widget->combobox;
            vulkan_device_widget = widget;
        } else if (setting->Id() == Settings::values.vsync_mode.Id()) {
            // Keep track of vsync_mode's combobox so we can populate it
            vsync_mode_combobox = widget->combobox;
            vsync_mode_combobox->connect(
                vsync_mode_combobox, QOverload<int>::of(&QComboBox::currentIndexChanged),
                [this](int) {
                    if (vsync_mode_combobox && vsync_mode_combobox->currentIndex() >= 0 &&
                        static_cast<size_t>(vsync_mode_combobox->currentIndex()) <
                            vsync_mode_combobox_enum_map.size()) {
                        if (Settings::IsConfiguringGlobal() && Settings::values.vsync_mode.UsingGlobal()) {
                            UpdateVsyncSetting();
                            ConfigurationShared::NotifyGlobalSettingChanged();
                        }
                    }
                });

            // Since vsync is populated at runtime, we have to manually set up the button for
            // restoring the global setting.
            if (!Settings::IsConfiguringGlobal()) {
                QPushButton* restore_button =
                    ConfigurationShared::Widget::CreateRestoreGlobalButton(
                        Settings::values.vsync_mode.UsingGlobal(), widget);
                restore_button->setEnabled(true);
                widget->layout()->addWidget(restore_button);

                restore_button->connect(restore_button, &QAbstractButton::clicked,
                                        [restore_button, this](bool) {
                                            Settings::values.vsync_mode.SetGlobal(true);
                                            PopulateVSyncModeSelection(true);

                                            restore_button->setVisible(false);
                                        });

                std::function<void()> set_non_global = [restore_button, this]() {
                    Settings::values.vsync_mode.SetGlobal(false);
                    UpdateVsyncSetting();
                    restore_button->setVisible(true);
                };
                widget->combobox->connect(widget->combobox,
                                          QOverload<int>::of(&QComboBox::activated),
                                          [set_non_global]() { set_non_global(); });
                vsync_restore_global_button = restore_button;
            }
            hold_graphics.emplace(setting->Id(), widget);
        } else if (setting->Id() == Settings::values.aspect_ratio.Id()) {
            // Keep track of the aspect ratio combobox to update other UI tabs that need it
            aspect_ratio_combobox = widget->combobox;
            hold_graphics.emplace(setting->Id(), widget);
        } else if (setting->Id() == Settings::values.resolution_setup.Id()) {
            // Keep track of the resolution combobox to update other UI tabs that need it
            resolution_combobox = widget->combobox;
            hold_graphics.emplace(setting->Id(), widget);
        } else if (setting->Id() == Settings::values.scaling_filter.Id()) {
            scaling_filter_combobox = widget->combobox;
            hold_graphics.emplace(setting->Id(), widget);
        } else if (setting->Id() == Settings::values.fsr2_quality_mode.Id()) {
            fsr2_quality_widget = widget;
            hold_graphics.emplace(setting->Id(), widget);
        } else if (setting->Id() == Settings::values.fsr_sharpening_slider.Id()) {
            fsr_sharpening_widget = widget;
            hold_graphics.emplace(setting->Id(), widget);
        } else if (is_depth_3d_setting(setting->Id())) {
            if (setting->Id() == Settings::values.depth_3d_mode.Id()) {
                depth_3d_mode_combobox = widget->combobox;
            } else if (setting->Id() == Settings::values.depth_3d_strength.Id()) {
                depth_3d_strength_widget = widget;
            } else if (setting->Id() == Settings::values.depth_3d_convergence.Id()) {
                depth_3d_convergence_widget = widget;
            } else if (setting->Id() == Settings::values.depth_3d_swap_eyes.Id()) {
                depth_3d_swap_eyes_widget = widget;
            }
            hold_depth_3d.emplace(setting->Id(), widget);
        } else if (is_frame_gen_setting(setting->Id())) {
            hold_frame_gen.emplace(setting->Id(), widget);
        } else {
            hold_graphics.emplace(setting->Id(), widget);
        }
    }

    for (const auto& [id, widget] : hold_graphics) {
        auto* w = qobject_cast<ConfigurationShared::Widget*>(widget);
        if (w && w->IsInputOrSelectionControl()) {
            graphics_layout.addWidget(widget);
        }
    }

    if (scaling_filter_combobox) {
        connect(scaling_filter_combobox, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this](int) { UpdateFsrSliderState(); });
    }
    UpdateFsrSliderState();

    // Add RetroArch Shaders Selector Row with grouped categories & fast search at top of dropdown
    {
        auto* shader_row = new QWidget(ui->graphics_widget);
        shader_row->setObjectName(QStringLiteral("StormSettingRow"));
        shader_row->setMinimumHeight(38);
        shader_row->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
        auto* shader_row_layout = new QHBoxLayout(shader_row);
        shader_row_layout->setContentsMargins(2, 3, 4, 3);

        auto* shader_label = new QLabel(shader_row);
        shader_label->setObjectName(QStringLiteral("retroarchShaderLabel"));
        shader_label->setMinimumWidth(0);
        shader_label->setMinimumHeight(24);
        shader_label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        shader_label->setAttribute(Qt::WA_TranslucentBackground, true);
        shader_label->setStyleSheet(QStringLiteral("background: transparent; background-color: transparent;"));

        auto* shader_combo = new SearchableRetroArchCombo(shader_row);
        shader_combo->setObjectName(QStringLiteral("retroarchShaderCombo"));

        for (const auto& entry : StormShaders::GetRetroArchShaderCatalog()) {
            shader_combo->addItem(
                StormShaders::GetLocalizedName(entry),
                QString::fromUtf8(entry.id));
        }

        const int saved_idx = std::clamp(Settings::values.post_processing_shader.GetValue(), 0, shader_combo->count() - 1);
        shader_combo->setCurrentIndex(saved_idx);

        QPushButton* shader_restore_btn = nullptr;
        if (!Settings::IsConfiguringGlobal()) {
            shader_restore_btn = ConfigurationShared::Widget::CreateRestoreGlobalButton(
                Settings::values.post_processing_shader.UsingGlobal(), shader_row);
            connect(shader_restore_btn, &QAbstractButton::clicked, this, [shader_combo, shader_restore_btn](bool) {
                Settings::values.post_processing_shader.SetGlobal(true);
                const int global_idx = std::clamp(Settings::values.post_processing_shader.GetValue(true),
                                                  0, shader_combo->count() - 1);
                const QSignalBlocker blocker(shader_combo);
                shader_combo->setCurrentIndex(global_idx);
                shader_restore_btn->setEnabled(false);
                shader_restore_btn->setVisible(false);
            });
            connect(shader_combo, QOverload<int>::of(&QComboBox::activated), this, [shader_restore_btn](int) {
                if (shader_restore_btn) {
                    shader_restore_btn->setEnabled(true);
                    shader_restore_btn->setVisible(true);
                }
            });
        }

        connect(shader_combo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [](int idx) {
            if (idx < 0) return;
            if (Settings::IsConfiguringGlobal()) {
                ConfigurationShared::NotifyGlobalSettingChanged();
            }
        });

        apply_funcs.push_back([shader_combo, shader_restore_btn](bool) {
            if (!shader_combo || shader_combo->currentIndex() < 0) {
                return;
            }
            if (Settings::IsConfiguringGlobal()) {
                StormShaders::ApplyShaderByIndex(shader_combo->currentIndex());
            } else if (shader_restore_btn) {
                const bool using_global = !shader_restore_btn->isEnabled();
                Settings::values.post_processing_shader.SetGlobal(using_global);
                if (!using_global) {
                    Settings::values.post_processing_shader.SetValue(shader_combo->currentIndex());
                }
            }
        });

        shader_row_layout->addWidget(shader_label, 1);
        shader_row_layout->addWidget(shader_combo, 1);
        if (shader_restore_btn) {
            shader_row_layout->addWidget(shader_restore_btn);
        }
        graphics_layout.addWidget(shader_row);
    }

    // Unified Single-Pass Stackable Post-Processing Manager row (Issue #114)
    {
        auto* pp_row = new QWidget(ui->graphics_widget);
        pp_row->setObjectName(QStringLiteral("StormSettingRow"));
        pp_row->setMinimumHeight(38);
        pp_row->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
        auto* pp_layout = new QHBoxLayout(pp_row);
        pp_layout->setContentsMargins(2, 3, 4, 3);
        pp_layout->setSpacing(8);

        post_proc_manager_label = new QLabel(tr("Post-Processing Effects:"), pp_row);
        post_proc_manager_label->setObjectName(QStringLiteral("postProcManagerLabel"));
        post_proc_manager_label->setMinimumHeight(24);
        post_proc_manager_label->setAttribute(Qt::WA_TranslucentBackground, true);

        post_proc_status_label = new QLabel(pp_row);
        post_proc_status_label->setObjectName(QStringLiteral("postProcStatusBadge"));
        post_proc_status_label->setMinimumHeight(24);

        post_proc_manager_btn = new QPushButton(tr("Manage Effects..."), pp_row);
        post_proc_manager_btn->setObjectName(QStringLiteral("postProcManagerBtn"));
        post_proc_manager_btn->setCursor(Qt::PointingHandCursor);
        StormDesign::ApplyDynamicProperty(post_proc_manager_btn, "stormVariant",
                                          QStringLiteral("primary"));
        connect(post_proc_manager_btn, &QPushButton::clicked, this, [this]() {
            PostProcessingDialog dlg(this, !Settings::IsConfiguringGlobal());
            connect(&dlg, &PostProcessingDialog::SettingsChanged, this, [this]() {
                UpdatePostProcessingStatus();
                if (Settings::IsConfiguringGlobal()) {
                    ConfigurationShared::NotifyGlobalSettingChanged();
                }
            });
            dlg.exec();
            UpdatePostProcessingStatus();
        });

        pp_layout->addWidget(post_proc_manager_label, 1);
        pp_layout->addWidget(post_proc_status_label);
        pp_layout->addWidget(post_proc_manager_btn);
        graphics_layout.addWidget(pp_row);
        UpdatePostProcessingStatus();
    }
    for (const auto& [id, widget] : hold_graphics) {
        auto* w = qobject_cast<ConfigurationShared::Widget*>(widget);
        if (!w || !w->IsInputOrSelectionControl()) {
            graphics_layout.addWidget(widget);
        }
    }

    graphics_layout.setSpacing(6);
    if (ui->verticalLayout_4) {
        ui->verticalLayout_4->setSpacing(8);
    }
    if (ui->verticalLayout_2) {
        ui->verticalLayout_2->setSpacing(10);
    }
    if (ui->bg_widget) {
        ui->bg_widget->setMinimumHeight(38);
    }
    if (ui->bg_button) {
        ui->bg_button->setMinimumHeight(32);
    }
    if (ui->scrollArea) {
        ui->scrollArea->setWidgetResizable(true);
        ui->scrollArea->setFrameShape(QFrame::NoFrame);
        ui->scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        ui->scrollArea->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        ui->scrollArea->setSizeAdjustPolicy(QAbstractScrollArea::AdjustIgnored);
        ui->scrollArea->setMinimumSize(240, 180);
    }

    if (!hold_frame_gen.empty()) {
        auto* fg_group = new QGroupBox(ui->scrollAreaWidgetContents ? ui->scrollAreaWidgetContents : this);
        fg_group->setObjectName(QStringLiteral("frameGenGroupBox"));
        fg_group->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
        auto get_fg_title = []() {
            std::string lang = UISettings::values.language.GetValue();
            if (lang.empty()) {
                lang = QLocale::system().name().toStdString();
            }
            if (lang.rfind("ru", 0) == 0) return QStringLiteral("Генерация кадров (Lossless Scaling / LSFG)");
            if (lang.rfind("zh", 0) == 0) return QStringLiteral("帧生成 (Lossless Scaling / LSFG)");
            if (lang.rfind("ja", 0) == 0) return QStringLiteral("フレーム生成 (Lossless Scaling / LSFG)");
            if (lang.rfind("ko", 0) == 0) return QStringLiteral("프레임 생성 (Lossless Scaling / LSFG)");
            if (lang.rfind("de", 0) == 0) return QStringLiteral("Frame-Generierung (Lossless Scaling / LSFG)");
            if (lang.rfind("fr", 0) == 0) return QStringLiteral("Génération d'images (Lossless Scaling / LSFG)");
            if (lang.rfind("es", 0) == 0) return QStringLiteral("Generación de fotogramas (Lossless Scaling / LSFG)");
            if (lang.rfind("it", 0) == 0) return QStringLiteral("Generazione di fotogrammi (Lossless Scaling / LSFG)");
            if (lang.rfind("pt", 0) == 0) return QStringLiteral("Geração de quadros (Lossless Scaling / LSFG)");
            if (lang.rfind("ar", 0) == 0) return QStringLiteral("توليد الإطارات (Lossless Scaling / LSFG)");
            return QStringLiteral("Frame Generation (Lossless Scaling / LSFG)");
        };
        fg_group->setTitle(get_fg_title());
        auto* fg_layout = new QVBoxLayout(fg_group);
        fg_layout->setContentsMargins(10, 16, 10, 10);
        fg_layout->setSpacing(6);

        // Lossless.dll detection & status badge
        const auto pal = StormTheme::GetThemePalette();
        const auto lossless_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::LosslessDir);
        const auto lossless_file = lossless_dir / "Lossless.dll";

        bool lossless_installed =
            (VideoCore::FrameGen::ValidateLosslessDll(lossless_file) == VideoCore::FrameGen::LosslessStatus::Ok) ||
            (VideoCore::FrameGen::GetInstalledLosslessStatus() == VideoCore::FrameGen::LosslessStatus::Ok);

        bool steam_detected = false;
        std::filesystem::path steam_lossless_path;
        if (!lossless_installed) {
            static const std::filesystem::path cached_steam_path = []() -> std::filesystem::path {
                for (const char* p : {
                         "C:/Program Files (x86)/Steam/steamapps/common/Lossless Scaling/Lossless.dll",
                         "C:/Program Files/Steam/steamapps/common/Lossless Scaling/Lossless.dll",
                         "D:/Steam/steamapps/common/Lossless Scaling/Lossless.dll",
                         "D:/SteamLibrary/steamapps/common/Lossless Scaling/Lossless.dll",
                         "E:/SteamLibrary/steamapps/common/Lossless Scaling/Lossless.dll",
                         "F:/SteamLibrary/steamapps/common/Lossless Scaling/Lossless.dll"}) {
                    std::error_code ec_sp;
                    if (std::filesystem::exists(p, ec_sp)) return std::filesystem::path(p);
                }
                return {};
            }();
            steam_detected = !cached_steam_path.empty();
            steam_lossless_path = cached_steam_path;
        }

        auto* badge_layout = new QHBoxLayout();
        badge_layout->setContentsMargins(4, 4, 4, 4);
        badge_layout->setSpacing(8);

        auto* status_badge = new QLabel(fg_group);
        status_badge->setObjectName(QStringLiteral("losslessStatusBadge"));
        auto* locate_btn = new QPushButton(StormLang(
            QStringLiteral("Указать Lossless.dll..."),
            QStringLiteral("Locate Lossless.dll..."),
            QStringLiteral("Lossless.dll auswählen..."),
            QStringLiteral("Localiser Lossless.dll..."),
            QStringLiteral("指定 Lossless.dll..."),
            QStringLiteral("Lossless.dll を指定..."),
            QStringLiteral("Lossless.dll 지정...")), fg_group);
        locate_btn->setObjectName(QStringLiteral("losslessLocateBtn"));

        locate_btn->setCursor(Qt::PointingHandCursor);
        locate_btn->setStyleSheet(QStringLiteral(
            "QPushButton { background: %1; border: 1px solid %2; border-radius: 6px; padding: 5px 12px; color: %3; font-size: 11.5px; font-weight: 600; min-height: 22px; }"
            "QPushButton:hover { background: %4; border: 1px solid %5; color: %5; }"
        ).arg(pal.surface, pal.border, pal.textPrimary, pal.cardAlt, pal.accent));

        auto update_badge_state = [status_badge, pal](bool installed, bool steam_found) {
            if (installed) {
                status_badge->setProperty("losslessState", 2);
                status_badge->setStyleSheet(QStringLiteral(
                    "QLabel { background: rgba(16, 185, 129, 0.15); border: 1px solid #10B981; color: #10B981; border-radius: 6px; padding: 6px 10px; font-weight: 600; font-size: 11.5px; }"
                ));
                status_badge->setText(StormLang(
                    QStringLiteral("[!] Lossless.dll подключён (активно аппаратное LSFG-ускорение)"),
                    QStringLiteral("[!] Lossless.dll linked (hardware LSFG acceleration active)"),
                    QStringLiteral("[!] Lossless.dll verknüpft (Hardware-LSFG-Beschleunigung aktiv)"),
                    QStringLiteral("[!] Lossless.dll lié (accélération matérielle LSFG active)"),
                    QStringLiteral("[!] 已连接 Lossless.dll（硬件 LSFG 加速已启用）"),
                    QStringLiteral("[!] Lossless.dll がリンクされました（ハードウェア LSFG 加速が有効）"),
                    QStringLiteral("[!] Lossless.dll 연결됨 (하드웨어 LSFG 가속 활성화)")));
            } else if (steam_found) {
                status_badge->setProperty("losslessState", 1);
                status_badge->setStyleSheet(QStringLiteral(
                    "QLabel { background: rgba(16, 185, 129, 0.15); border: 1px solid #10B981; color: #10B981; border-radius: 6px; padding: 6px 10px; font-weight: 600; font-size: 11.5px; }"
                ));
                status_badge->setText(StormLang(
                    QStringLiteral("Lossless.dll обнаружен в Steam (Lossless Scaling)"),
                    QStringLiteral("Lossless.dll detected in Steam (Lossless Scaling)"),
                    QStringLiteral("Lossless.dll in Steam erkannt (Lossless Scaling)"),
                    QStringLiteral("Lossless.dll détecté dans Steam (Lossless Scaling)"),
                    QStringLiteral("在 Steam 中检测到 Lossless.dll（Lossless Scaling）"),
                    QStringLiteral("Steam で Lossless.dll が検出されました（Lossless Scaling）"),
                    QStringLiteral("Steam에서 Lossless.dll 감지됨 (Lossless Scaling)")));
            } else {
                status_badge->setProperty("losslessState", 0);
                const QColor acc_c(pal.accent);
                const QString acc_bg = QStringLiteral("rgba(%1, %2, %3, 0.10)").arg(acc_c.red()).arg(acc_c.green()).arg(acc_c.blue());
                status_badge->setStyleSheet(QStringLiteral(
                    "QLabel { background: %1; border: 1px solid %2; color: %3; border-radius: 6px; padding: 6px 10px; font-size: 11.5px; }"
                ).arg(acc_bg, pal.accent, pal.textPrimary));
                status_badge->setText(StormLang(
                    QStringLiteral("Встроенная Vulkan-интерполяция активна (опционально: подключить Lossless.dll)"),
                    QStringLiteral("Built-in Vulkan interpolation active (optional: link Lossless.dll)"),
                    QStringLiteral("Integrierte Vulkan-Interpolation aktiv (optional: Lossless.dll verknüpfen)"),
                    QStringLiteral("Interpolation Vulkan intégrée active (optionnel: lier Lossless.dll)"),
                    QStringLiteral("内置 Vulkan 插帧已激活（可选：连接 Lossless.dll）"),
                    QStringLiteral("組み込み Vulkan 補間がアクティブ（オプション: Lossless.dll をリンク）"),
                    QStringLiteral("기본 내장 Vulkan 보간 활성화 (선택 사항: Lossless.dll 연결)")));
            }
        };

        update_badge_state(lossless_installed, steam_detected);

        QObject::connect(locate_btn, &QPushButton::clicked, this, [this, lossless_dir, lossless_file, update_badge_state]() {
            const QString selected_file = QFileDialog::getOpenFileName(
                this,
                StormLang(QStringLiteral("Укажите Lossless.dll"), QStringLiteral("Locate Lossless.dll")),
                QString(),
                QStringLiteral("Dynamic Link Library (*.dll);;All Files (*.*)"));

            if (!selected_file.isEmpty()) {
                std::error_code ec;
                std::filesystem::create_directories(lossless_dir, ec);
                std::filesystem::copy_file(
                    std::filesystem::path(selected_file.toStdWString()),
                    lossless_file,
                    std::filesystem::copy_options::overwrite_existing,
                    ec);

                if (!ec) {
                    update_badge_state(true, false);
                    QMessageBox::information(
                        this,
                        StormLang(QStringLiteral("Генерация кадров LSFG"), QStringLiteral("LSFG Frame Generation")),
                        StormLang(
                            QStringLiteral("Lossless.dll успешно подключён и скопирован в каталог эмулятора!"),
                            QStringLiteral("Lossless.dll successfully linked and copied to emulator directory!")));
                } else {
                    QMessageBox::warning(
                        this,
                        StormLang(QStringLiteral("Ошибка"), QStringLiteral("Error")),
                        StormLang(
                            QStringLiteral("Не удалось скопировать Lossless.dll: ") + QString::fromStdString(ec.message()),
                            QStringLiteral("Failed to copy Lossless.dll: ") + QString::fromStdString(ec.message())));
                }
            }
        });

        badge_layout->addWidget(status_badge, 1);
        badge_layout->addWidget(locate_btn);

        const std::vector<u32> fg_order = {
            Settings::values.frame_gen.Id(),
            Settings::values.frame_gen_multiplier.Id(),
            Settings::values.frame_gen_target_rate.Id(),
            Settings::values.frame_gen_queue_target.Id(),
            Settings::values.frame_gen_flow_scale_auto.Id(),
            Settings::values.frame_gen_flow_scale.Id(),
            Settings::values.frame_gen_fp16.Id(),
            Settings::values.frame_gen_dump_flow.Id(),
        };
        for (const u32 fg_id : fg_order) {
            auto it = hold_frame_gen.find(fg_id);
            if (it != hold_frame_gen.end()) {
                fg_layout->addWidget(it->second);
                if (fg_id == Settings::values.frame_gen.Id()) {
                    fg_layout->addLayout(badge_layout);
                }
            }
        }
        for (const auto& [id, widget] : hold_frame_gen) {
            if (std::find(fg_order.begin(), fg_order.end(), id) == fg_order.end()) {
                fg_layout->addWidget(widget);
            }
        }
        if (ui->verticalLayout_2) {
            ui->verticalLayout_2->addWidget(fg_group);
        } else {
            graphics_layout.addWidget(fg_group);
        }
    }

    if (!hold_depth_3d.empty()) {
        depth_3d_group = new QGroupBox(ui->scrollAreaWidgetContents ? ui->scrollAreaWidgetContents : this);
        depth_3d_group->setObjectName(QStringLiteral("depth3dGroupBox"));
        depth_3d_group->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
        auto* d3d_layout = new QVBoxLayout(depth_3d_group);
        d3d_layout->setSpacing(6);
        d3d_layout->setContentsMargins(12, 16, 12, 12);

        const std::array<u32, 4> d3d_order = {
            Settings::values.depth_3d_mode.Id(),
            Settings::values.depth_3d_strength.Id(),
            Settings::values.depth_3d_convergence.Id(),
            Settings::values.depth_3d_swap_eyes.Id(),
        };
        for (const u32 id : d3d_order) {
            if (auto it = hold_depth_3d.find(id); it != hold_depth_3d.end()) {
                d3d_layout->addWidget(it->second);
            }
        }
        depth_3d_hint_label = new QLabel(depth_3d_group);
        depth_3d_hint_label->setWordWrap(true);
        depth_3d_hint_label->setStyleSheet(QStringLiteral(
            "QLabel { background: rgba(139, 92, 246, 0.10); border: 1px solid rgba(139, 92, 246, 0.38); "
            "border-radius: 6px; padding: 6px 10px; font-size: 11.5px; }"));
        d3d_layout->addWidget(depth_3d_hint_label);

        if (depth_3d_mode_combobox) {
            connect(depth_3d_mode_combobox, QOverload<int>::of(&QComboBox::currentIndexChanged),
                    this, [this](int) { UpdateDepth3DState(); });
        }
        UpdateDepth3DState();

        if (ui->verticalLayout_2) {
            ui->verticalLayout_2->addWidget(depth_3d_group);
        } else {
            graphics_layout.addWidget(depth_3d_group);
        }
    }

    UpdateResolutionItems();

    for (auto widget : hold_api) {
        api_grid_layout->addWidget(widget);
    }

    // Active Vulkan Driver Family & Extensions Banner
    {
        m_driver_details_widget = new QWidget(ui->groupBox_2);
        m_driver_details_widget->setObjectName(QStringLiteral("VulkanDriverDetailsWidget"));
        auto* driver_layout = new QVBoxLayout(m_driver_details_widget);
        driver_layout->setContentsMargins(8, 6, 8, 6);
        driver_layout->setSpacing(4);

        m_driver_details_label = new QLabel(m_driver_details_widget);
        m_driver_details_label->setTextFormat(Qt::RichText);
        m_driver_details_label->setWordWrap(true);
        driver_layout->addWidget(m_driver_details_label);

        m_driver_details_widget->setStyleSheet(QStringLiteral(
            "QWidget#VulkanDriverDetailsWidget { background: rgba(0, 180, 255, 0.08); "
            "border: 1px solid rgba(0, 180, 255, 0.35); border-radius: 8px; margin-top: 4px; }"));

        api_grid_layout->addWidget(m_driver_details_widget);
    }

    // Background color is too specific to build into the new system, so we manage it here
    // (3 settings, all collected into a single widget with a QColor to manage on top)
    if (Settings::IsConfiguringGlobal()) {
        apply_funcs.push_back([this](bool powered_on) {
            Settings::values.bg_red.SetValue(static_cast<u8>(bg_color.red()));
            Settings::values.bg_green.SetValue(static_cast<u8>(bg_color.green()));
            Settings::values.bg_blue.SetValue(static_cast<u8>(bg_color.blue()));
        });
    } else {
        QPushButton* bg_restore_button = ConfigurationShared::Widget::CreateRestoreGlobalButton(
            Settings::values.bg_red.UsingGlobal(), ui->bg_widget);
        ui->bg_widget->layout()->addWidget(bg_restore_button);

        bg_restore_button->connect(bg_restore_button, &QAbstractButton::clicked,
                                   [bg_restore_button, this](bool) {
                                       const int r = Settings::values.bg_red.GetValue(true);
                                       const int g = Settings::values.bg_green.GetValue(true);
                                       const int b = Settings::values.bg_blue.GetValue(true);
                                       UpdateBackgroundColorButton(QColor::fromRgb(r, g, b));

                                       bg_restore_button->setVisible(false);
                                       bg_restore_button->setEnabled(false);
                                   });

        ui->bg_button->connect(ui->bg_button, &QAbstractButton::clicked, [bg_restore_button](bool) {
            bg_restore_button->setVisible(true);
            bg_restore_button->setEnabled(true);
        });

        apply_funcs.push_back([bg_restore_button, this](bool powered_on) {
            const bool using_global = !bg_restore_button->isEnabled();
            Settings::values.bg_red.SetGlobal(using_global);
            Settings::values.bg_green.SetGlobal(using_global);
            Settings::values.bg_blue.SetGlobal(using_global);
            if (!using_global) {
                Settings::values.bg_red.SetValue(static_cast<u8>(bg_color.red()));
                Settings::values.bg_green.SetValue(static_cast<u8>(bg_color.green()));
                Settings::values.bg_blue.SetValue(static_cast<u8>(bg_color.blue()));
            }
        });
    }
}

const QString ConfigureGraphics::TranslateVSyncMode(VkPresentModeKHR mode,
                                                    Settings::RendererBackend backend) const {
    const bool is_ogl = (backend == Settings::RendererBackend::OpenGL_GLSL ||
                         backend == Settings::RendererBackend::OpenGL_GLASM ||
                         backend == Settings::RendererBackend::OpenGL_SPIRV);
    switch (mode) {
    case VK_PRESENT_MODE_IMMEDIATE_KHR:
        return is_ogl
                   ? StormLang(QStringLiteral("Выключено"), QStringLiteral("Off"),
                               QStringLiteral("Aus"), QStringLiteral("Désactivé"),
                               QStringLiteral("关闭"), QStringLiteral("オフ"),
                               QStringLiteral("إيقاف"), QStringLiteral("Desactivado"))
                   : StormLang(QStringLiteral("Immediate (VSync Выключено)"), QStringLiteral("Immediate (VSync Off)"),
                               QStringLiteral("Immediate (VSync Aus)"), QStringLiteral("Immediate (VSync Désactivé)"),
                               QStringLiteral("Immediate (垂直同步关闭)"), QStringLiteral("Immediate (VSync オフ)"),
                               QStringLiteral("Immediate (إيقاف VSync)"), QStringLiteral("Immediate (VSync Desactivado)"));
    case VK_PRESENT_MODE_MAILBOX_KHR:
        return StormLang(QStringLiteral("Mailbox (Минимальная задержка)"), QStringLiteral("Mailbox (Low Latency)"),
                         QStringLiteral("Mailbox (Geringe Latenz)"), QStringLiteral("Mailbox (Faible latence)"),
                         QStringLiteral("Mailbox (低延迟)"), QStringLiteral("Mailbox (低遅延)"),
                         QStringLiteral("Mailbox (زمن استجابة منخفض)"), QStringLiteral("Mailbox (Baja latencia)"));
    case VK_PRESENT_MODE_FIFO_KHR:
        return is_ogl
                   ? StormLang(QStringLiteral("Включено"), QStringLiteral("On"),
                               QStringLiteral("Ein"), QStringLiteral("Activé"),
                               QStringLiteral("开启"), QStringLiteral("オン"),
                               QStringLiteral("تشغيل"), QStringLiteral("Activado"))
                   : StormLang(QStringLiteral("FIFO (VSync, рекомендуется)"), QStringLiteral("FIFO (Recommended)"),
                               QStringLiteral("FIFO (VSync, empfohlen)"), QStringLiteral("FIFO (VSync, recommandé)"),
                               QStringLiteral("FIFO (垂直同步，推荐)"), QStringLiteral("FIFO (VSync、推奨)"),
                               QStringLiteral("FIFO (موصى به)"), QStringLiteral("FIFO (VSync, recomendado)"));
    case VK_PRESENT_MODE_FIFO_RELAXED_KHR:
        return StormLang(QStringLiteral("FIFO Relaxed (Адаптивный VSync)"), QStringLiteral("FIFO Relaxed"),
                         QStringLiteral("FIFO Relaxed (Adaptives VSync)"), QStringLiteral("FIFO Relaxed (VSync adaptatif)"),
                         QStringLiteral("FIFO Relaxed (自适应垂直同步)"), QStringLiteral("FIFO Relaxed (適応型 VSync)"),
                         QStringLiteral("FIFO Relaxed (مزامنة متكيفة)"), QStringLiteral("FIFO Relaxed (VSync adaptativo)"));
    default:
        return {};
    }
}

int ConfigureGraphics::FindIndex(u32 enumeration, int value) const {
    const auto it = combobox_translations.find(enumeration);
    if (it != combobox_translations.end()) {
        for (u32 i = 0; i < it->second.size(); i++) {
            if (it->second[i].first == u32(value)) {
                return i;
            }
        }
    }
    return -1;
}

void ConfigureGraphics::ApplyConfiguration() {
    const bool powered_on = system.IsPoweredOn();
    for (const auto& func : apply_funcs) {
        func(powered_on);
    }

    UpdateVsyncSetting();
    if (Settings::IsConfiguringGlobal() || !Settings::values.frame_gen.UsingGlobal()) {
        Settings::values.enable_frame_interpolation.SetGlobal(Settings::IsConfiguringGlobal());
        Settings::values.enable_frame_interpolation.SetValue(Settings::values.frame_gen.GetValue());
    }

    if (Settings::IsConfiguringGlobal()) {
        Settings::values.vulkan_device.SetGlobal(true);
    } else if (api_restore_global_button && !api_restore_global_button->isEnabled()) {
        Settings::values.vulkan_device.SetGlobal(true);
    }
    auto const index = Settings::EnumMetadata<Settings::RendererBackend>::Index();
    if (Settings::IsConfiguringGlobal() ||
        (!Settings::IsConfiguringGlobal() && api_restore_global_button && api_restore_global_button->isEnabled())) {
        Settings::RendererBackend backend = Settings::values.renderer_backend.GetValue();
        const auto it = combobox_translations.find(index);
        if (it != combobox_translations.end() && api_combobox && api_combobox->currentIndex() >= 0 &&
            static_cast<size_t>(api_combobox->currentIndex()) < it->second.size()) {
            backend = Settings::RendererBackend(it->second[api_combobox->currentIndex()].first);
        }
        Settings::values.renderer_backend.SetGlobal(Settings::IsConfiguringGlobal());
        Settings::values.renderer_backend.SetValue(backend);
        switch (backend) {
        case Settings::RendererBackend::Vulkan:
            Settings::values.vulkan_device.SetGlobal(Settings::IsConfiguringGlobal());
            if (vulkan_device_combobox && vulkan_device_combobox->currentIndex() >= 0) {
                Settings::values.vulkan_device.SetValue(vulkan_device_combobox->currentIndex());
            }
            break;
        case Settings::RendererBackend::OpenGL_GLSL:
        case Settings::RendererBackend::OpenGL_SPIRV:
        case Settings::RendererBackend::OpenGL_GLASM:
        case Settings::RendererBackend::Null:
            break;
        }
    }
}

void ConfigureGraphics::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        RetranslateUI();
    }

    QWidget::changeEvent(event);
}

void ConfigureGraphics::RetranslateUI() {
    ui->retranslateUi(this);
    ui->groupBox_2->setTitle(StormLang(
        QStringLiteral("Настройки API"), QStringLiteral("API Settings"),
        QStringLiteral("API-Einstellungen"), QStringLiteral("Paramètres de l'API"),
        QStringLiteral("API 设置"), QStringLiteral("API 設定"),
        QStringLiteral("إعدادات API"), QStringLiteral("Configuración de API")));
    if (depth_3d_group) {
        depth_3d_group->setTitle(StormLang11(
            QStringLiteral("Эффект 3D-глубины"), QStringLiteral("3D Depth Effect"),
            QStringLiteral("3D-Tiefeneffekt"), QStringLiteral("Effet de profondeur 3D"),
            QStringLiteral("Efecto de profundidad 3D"), QStringLiteral("Effetto profondità 3D"),
            QStringLiteral("Efeito de profundidade 3D"), QStringLiteral("3D 景深效果"),
            QStringLiteral("3D奥行き効果"), QStringLiteral("3D 깊이 효과"),
            QStringLiteral("تأثير العمق ثلاثي الأبعاد"), QStringLiteral("3D गहराई प्रभाव")));
    }
    if (depth_3d_hint_label) {
        depth_3d_hint_label->setText(StormLang11(
            QStringLiteral("Гироскопический 3D-параллакс использует гироскоп геймпада или движение мыши как «окно в глубину» (при Выкл нагрузка на ГП 0%)."),
            QStringLiteral("Gyroscopic 3D Parallax uses controller IMU gyro or mouse movement as a window into depth (0% GPU overhead when Off)."),
            QStringLiteral("Gyroskopisches 3D-Parallaxe nutzt Controller-Gyro oder Maus als Fenster in die Tiefe (0% GPU-Last bei Aus)."),
            QStringLiteral("Le parallaxe 3D gyroscopique utilise le gyroscope ou la souris comme fenêtre en profondeur (0% de charge GPU si désactivé)."),
            QStringLiteral("El paralaje 3D giroscópico usa el giroscopio o el ratón como ventana en profundidad (0% de carga GPU apagado)."),
            QStringLiteral("Il parallasse 3D giroscopico usa giroscopio o mouse come finestra di profondità (0% carico GPU se disattivato)."),
            QStringLiteral("O paralaxe 3D giroscópico usa giroscópio ou mouse como janela de profundidade (0% de uso da GPU quando desligado)."),
            QStringLiteral("陀螺仪 3D 视差利用手柄陀螺仪或鼠标打造景深视窗效果（关闭时零性能开销）。"),
            QStringLiteral("ジャイロ3Dパララックスはコントローラーのジャイロまたはマウスで奥行き視差を描画します（オフ時はGPU負荷0%）。"),
            QStringLiteral("자이로 3D 시차는 컨트롤러 자이로 또는 마우스로 깊이 창 효과를 구현합니다 (끄기 시 GPU 부하 0%)."),
            QStringLiteral("يستخدم المنظار ثلاثي الأبعاد الجيروسكوب أو الماوس كنافذة إلى العمق (0% عبء عند الإيقاف)."),
            QStringLiteral("जायरोस्कोपिक 3D पैरेलैक्स नियंत्रक जायरो या माउस से गहराई प्रभाव बनाता है (बंद होने पर 0% GPU भार)।")));
    }

    ui->groupBox->setTitle(StormLang(
        QStringLiteral("Настройки графики"), QStringLiteral("Graphics Settings"),
        QStringLiteral("Grafikeinstellungen"), QStringLiteral("Paramètres graphiques"),
        QStringLiteral("图形设置"), QStringLiteral("グラフィック設定"),
        QStringLiteral("إعدادات الرسوميات"), QStringLiteral("Configuración gráfica")));
    ui->label->setText(StormLang(
        QStringLiteral("Цвет фона:"), QStringLiteral("Background Color:"),
        QStringLiteral("Hintergrundfarbe:"), QStringLiteral("Couleur d'arrière-plan :"),
        QStringLiteral("背景颜色："), QStringLiteral("背景色:"),
        QStringLiteral("لون الخلفية:"), QStringLiteral("Color de fondo:")));
    const QString bg_tip = StormLang(
        QStringLiteral("Выбирает цвет фона за пределами игрового изображения (при чёрных полосах по краям экрана)."),
        QStringLiteral("Selects the background color shown behind the game image (letterbox/pillarbox borders)."),
        QStringLiteral("Wählt die Hintergrundfarbe hinter dem Spielbild (Letterbox-/Pillarbox-Ränder)."),
        QStringLiteral("Sélectionne la couleur d'arrière-plan affichée derrière l'image du jeu (bordures)."),
        QStringLiteral("选择游戏画面周围显示的背景颜色（黑边区域）。"),
        QStringLiteral("ゲーム画面の余白に表示される背景色を選択します。"),
        QStringLiteral("يحدد لون الخلفية المعروض خلف صورة اللعبة."),
        QStringLiteral("Selecciona el color de fondo mostrado detrás de la imagen del juego."));
    ui->bg_widget->setToolTip(bg_tip);
    ui->label->setToolTip(bg_tip);
    ui->bg_button->setToolTip(bg_tip);

    if (auto* presets_title = findChild<QLabel*>(QStringLiteral("presetsTitleLabel"))) {
        presets_title->setText(StormLang(
            QStringLiteral("<b>Быстрые профили графики и производительности (в 1 клик):</b>"),
            QStringLiteral("<b>1-Click Graphics and Performance Presets:</b>"),
            QStringLiteral("<b>1-Klick-Grafik- und Leistungsprofile:</b>"),
            QStringLiteral("<b>Profils graphiques et performances en 1 clic :</b>"),
            QStringLiteral("<b>一键图形与性能预设配置：</b>"),
            QStringLiteral("<b>ワンクリック描画・パフォーマンスプリセット:</b>"),
            QStringLiteral("<b>ملفات تعريف الرسوميات والأداء بنقرة واحدة:</b>"),
            QStringLiteral("<b>Perfiles de gráficos y rendimiento en 1 clic:</b>")));
    }
    if (auto* btn = findChild<QPushButton*>(QStringLiteral("presetBtnMaxFps"))) {
        btn->setText(StormLang(QStringLiteral("Максимум FPS"), QStringLiteral("Maximum FPS"),
                               QStringLiteral("Max. FPS"), QStringLiteral("FPS Max"),
                               QStringLiteral("最高帧率"), QStringLiteral("最大 FPS"),
                               QStringLiteral("أقصى إطارات"), QStringLiteral("Máx. FPS")));
        btn->setToolTip(StormLang(
            QStringLiteral("Максимальная скорость: точность ГП «Низкая», асинхронные шейдеры, быстрый таймер ГП"),
            QStringLiteral("Maximum speed: Low GPU accuracy, async shaders, fast GPU time"),
            QStringLiteral("Maximale Geschwindigkeit: Niedrige GPU-Genauigkeit, asynchrone Shader, schnelle GPU-Zeit"),
            QStringLiteral("Vitesse maximale : Précision GPU basse, shaders asynchrones, temps GPU rapide"),
            QStringLiteral("最高速度：低 GPU 精度、异步着色器、快速 GPU 时间"),
            QStringLiteral("最高速度：GPU 精度（低）、非同期シェーダー、高速 GPU 時間"),
            QStringLiteral("أقصى سرعة: دقة GPU منخفضة، تظليل غير متزامن، وقت GPU سريع"),
            QStringLiteral("Velocidad máxima: precisión GPU baja, sombreadores asíncronos, tiempo GPU rápido")));
    }
    if (auto* btn = findChild<QPushButton*>(QStringLiteral("presetBtnBalanced"))) {
        btn->setText(StormLang(QStringLiteral("Баланс (Рекомендуется)"), QStringLiteral("Balanced (Recommended)"),
                               QStringLiteral("Ausgewogen (Empfohlen)"), QStringLiteral("Équilibré (Recommandé)"),
                               QStringLiteral("平衡（推荐）"), QStringLiteral("バランス（推奨）"),
                               QStringLiteral("متوازن (موصى به)"), QStringLiteral("Equilibrado (Recomendado)")));
        btn->setToolTip(StormLang(
            QStringLiteral("Оптимальный баланс качества и FPS: точность ГП «Обычная», 1X, FXAA, FSR, асинхронная презентация"),
            QStringLiteral("Optimal quality and FPS balance: Normal GPU accuracy, 1X, FXAA, FSR, async presentation"),
            QStringLiteral("Optimale Balance aus Qualität und FPS: Normale GPU-Genauigkeit, 1X, FXAA, FSR, asynchrone Präsentation"),
            QStringLiteral("Équilibre optimal qualité et FPS : Précision GPU normale, 1X, FXAA, FSR, présentation asynchrone"),
            QStringLiteral("画质与帧率最佳平衡：普通 GPU 精度、1X、FXAA、FSR、异步呈现"),
            QStringLiteral("画質と FPS の最適バランス：GPU 精度（標準）、1X、FXAA、FSR、非同期プレゼンテーション"),
            QStringLiteral("توازن مثالي بين الجودة والإطارات: دقة GPU عادية، 1X، FXAA، FSR، عرض غير متزامن"),
            QStringLiteral("Equilibrio óptimo entre calidad y FPS: precisión GPU normal, 1X, FXAA, FSR, presentación asíncrona")));
    }
    if (auto* btn = findChild<QPushButton*>(QStringLiteral("presetBtnUltra"))) {
        btn->setText(StormLang(QStringLiteral("4K Качество"), QStringLiteral("4K Quality"),
                               QStringLiteral("4K-Qualität"), QStringLiteral("Qualité 4K"),
                               QStringLiteral("4K 极致画质"), QStringLiteral("4K 高画質"),
                               QStringLiteral("جودة 4K"), QStringLiteral("Calidad 4K")));
        btn->setToolTip(StormLang(
            QStringLiteral("Максимальное качество: 2X (4K), фильтр FSR, сглаживание SMAA, анизотропия 16x, ASTC без сжатия"),
            QStringLiteral("Ultra visual quality: 2X (4K), FSR scaling, SMAA anti-aliasing, 16x AF, Uncompressed ASTC"),
            QStringLiteral("Maximale Bildqualität: 2X (4K), FSR-Skalierung, SMAA-Kantenglättung, 16x AF, unkomprimiertes ASTC"),
            QStringLiteral("Qualité visuelle ultra : 2X (4K), mise à l'échelle FSR, anticrénelage SMAA, AF 16x, ASTC non compressé"),
            QStringLiteral("极致视觉画质：2X (4K)、FSR 缩放、SMAA 抗锯齿、16x 各向异性过滤、未压缩 ASTC"),
            QStringLiteral("最高画質：2X (4K)、FSR スケーリング、SMAA アンチエイリアス、16x 異方性フィルタリング、非圧縮 ASTC"),
            QStringLiteral("جودة بصرية فائقة: 2X (4K)، تحجيم FSR، تنعيم SMAA، تصفية 16x، ASTC غير مضغوط"),
            QStringLiteral("Calidad visual ultra: 2X (4K), escalado FSR, antialiasing SMAA, AF 16x, ASTC sin comprimir")));
    }
    if (auto* btn = findChild<QPushButton*>(QStringLiteral("presetBtnEco"))) {
        btn->setText(StormLang(QStringLiteral("Эко / Портатив"), QStringLiteral("Eco / Handheld"),
                               QStringLiteral("Eco / Handheld"), QStringLiteral("Éco / Portable"),
                               QStringLiteral("节能 / 掌机"), QStringLiteral("エコ / 携帯機"),
                               QStringLiteral("اقتصادي / محمول"), QStringLiteral("Eco / Portátil")));
        btn->setToolTip(StormLang(
            QStringLiteral("Для слабых ПК и портативных консолей: экономия видеопамяти, Турбо для слабых ПК и термоконтроль"),
            QStringLiteral("For low-end PCs and handhelds: VRAM governor, Low-End Turbo, thermal control"),
            QStringLiteral("Für schwache PCs und Handhelds: VRAM-Begrenzer, Low-End-Turbo, Temperaturregelung"),
            QStringLiteral("Pour PC modestes et consoles portables : Économie VRAM, Turbo bas de gamme, contrôle thermique"),
            QStringLiteral("适用于低配电脑与掌机：显存预算控制、低端设备加速与温度控制"),
            QStringLiteral("低スペック PC・携帯機向け：VRAM 節約、低スペック高速化、温度管理"),
            QStringLiteral("للأجهزة الضعيفة والمحمولة: توفير ذاكرة الفيديو، توربو للأجهزة الضعيفة، التحكم الحراري"),
            QStringLiteral("Para PCs de gama baja y portátiles: ahorro de VRAM, Turbo de gama baja y control térmico")));
    }

    if (auto* fg_group = findChild<QGroupBox*>(QStringLiteral("frameGenGroupBox"))) {
        fg_group->setTitle(StormLang(
            QStringLiteral("Генерация кадров (Lossless Scaling / LSFG)"),
            QStringLiteral("Frame Generation (Lossless Scaling / LSFG)"),
            QStringLiteral("Frame-Generierung (Lossless Scaling / LSFG)"),
            QStringLiteral("Génération d'images (Lossless Scaling / LSFG)"),
            QStringLiteral("帧生成 (Lossless Scaling / LSFG)"),
            QStringLiteral("フレーム生成 (Lossless Scaling / LSFG)"),
            QStringLiteral("توليد الإطارات (Lossless Scaling / LSFG)"),
            QStringLiteral("Generación de fotogramas (Lossless Scaling / LSFG)")));
    }
    if (auto* locate_btn = findChild<QPushButton*>(QStringLiteral("losslessLocateBtn"))) {
        locate_btn->setText(StormLang(
            QStringLiteral("Указать Lossless.dll..."),
            QStringLiteral("Locate Lossless.dll..."),
            QStringLiteral("Lossless.dll auswählen..."),
            QStringLiteral("Localiser Lossless.dll..."),
            QStringLiteral("指定 Lossless.dll..."),
            QStringLiteral("Lossless.dll を指定..."),
            QStringLiteral("Lossless.dll 지정...")));
    }
    if (auto* status_badge = findChild<QLabel*>(QStringLiteral("losslessStatusBadge"))) {
        const int state = status_badge->property("losslessState").toInt();
        if (state == 2) {
            status_badge->setText(StormLang(
                QStringLiteral("[!] Lossless.dll подключён (активно аппаратное LSFG-ускорение)"),
                QStringLiteral("[!] Lossless.dll linked (hardware LSFG acceleration active)"),
                QStringLiteral("[!] Lossless.dll verknüpft (Hardware-LSFG-Beschleunigung aktiv)"),
                QStringLiteral("[!] Lossless.dll lié (accélération matérielle LSFG active)"),
                QStringLiteral("[!] 已连接 Lossless.dll（硬件 LSFG 加速已启用）"),
                QStringLiteral("[!] Lossless.dll がリンクされました（ハードウェア LSFG 加速が有効）"),
                QStringLiteral("[!] Lossless.dll 연결됨 (하드웨어 LSFG 가속 활성화)")));
        } else if (state == 1) {
            status_badge->setText(StormLang(
                QStringLiteral("Lossless.dll обнаружен в Steam (Lossless Scaling)"),
                QStringLiteral("Lossless.dll detected in Steam (Lossless Scaling)"),
                QStringLiteral("Lossless.dll in Steam erkannt (Lossless Scaling)"),
                QStringLiteral("Lossless.dll détecté dans Steam (Lossless Scaling)"),
                QStringLiteral("在 Steam 中检测到 Lossless.dll（Lossless Scaling）"),
                QStringLiteral("Steam で Lossless.dll が検出されました（Lossless Scaling）"),
                QStringLiteral("Steam에서 Lossless.dll 감지됨 (Lossless Scaling)")));
        } else {
            status_badge->setText(StormLang(
                QStringLiteral("Встроенная Vulkan-интерполяция активна (опционально: подключить Lossless.dll)"),
                QStringLiteral("Built-in Vulkan interpolation active (optional: link Lossless.dll)"),
                QStringLiteral("Integrierte Vulkan-Interpolation aktiv (optional: Lossless.dll verknüpfen)"),
                QStringLiteral("Interpolation Vulkan intégrée active (optionnel: lier Lossless.dll)"),
                QStringLiteral("内置 Vulkan 插帧已激活（可选：连接 Lossless.dll）"),
                QStringLiteral("組み込み Vulkan 補間がアクティブ（オプション: Lossless.dll をリンク）"),
                QStringLiteral("기본 내장 Vulkan 보간 활성화 (선택 사항: Lossless.dll 연결)")));
        }
    }
    if (auto* sh_lbl = findChild<QLabel*>(QStringLiteral("retroarchShaderLabel"))) {
        sh_lbl->setText(StormLang(
            QStringLiteral("Шейдеры:"),
            QStringLiteral("Shaders:"),
            QStringLiteral("Shader:"),
            QStringLiteral("Shaders :"),
            QStringLiteral("着色器："),
            QStringLiteral("シェーダー:"),
            QStringLiteral("المظللات:"),
            QStringLiteral("Sombreadores:")));
        const QString sh_tip = StormLang(
            QStringLiteral("Выбор постобрабатывающего шейдера из полной коллекции RetroArch (ЭЛТ-мониторы CRT-Royale/Trinitron, сглаживание пиксель-арта xBRZ/ScaleFX/MMPX/HQ4x, нейросети Anime4K/NNEDI3, чёткость AMD CAS/LumaSharpen, матрицы портативных консолей LCD-Grid и киноэффекты VHS/HDR).\nВ выпадающем списке сверху доступен быстрый поиск по названию и категории."),
            QStringLiteral("Select a post-processing shader preset from the complete RetroArch collection (CRT-Royale/Trinitron, xBRZ/ScaleFX/MMPX/HQ4x pixel-art upscalers, Anime4K/NNEDI3, AMD CAS/LumaSharpen, handheld LCD grids, and VHS/HDR cinema effects).\nIncludes a fast search bar at the top of the dropdown list."),
            QStringLiteral("Wählt einen Post-Processing-Shader aus der kompletten RetroArch-Sammlung (CRT-Royale, xBRZ, ScaleFX, Anime4K, AMD CAS, LCD-Grid, VHS/HDR) mit Schnellsuche oben in der Liste."),
            QStringLiteral("Sélectionne un shader de post-traitement de la collection RetroArch (CRT-Royale, xBRZ, ScaleFX, Anime4K, AMD CAS, LCD-Grid, VHS/HDR) avec recherche rapide en haut de la liste."),
            QStringLiteral("从完整的 RetroArch 着色器集合中选择后处理预设（CRT-Royale、xBRZ、ScaleFX、Anime4K、AMD CAS、掌机 LCD 网格、VHS/HDR 电影特效），下拉列表顶部提供快速搜索。"),
            QStringLiteral("RetroArch の全シェーダーコレクション（CRT-Royale、xBRZ、ScaleFX、Anime4K、AMD CAS、携帯機 LCD グリッド、VHS/HDR 効果）から選択します。ドロップダウン上部に高速検索バーがあります。"),
            QStringLiteral("اختر مظلل معالجة لاحقة من مجموعة RetroArch الكاملة مع شريط بحث سريع أعلى القائمة المنسدلة."),
            QStringLiteral("Selecciona un sombreador de postprocesado de la colección completa de RetroArch con búsqueda rápida en la parte superior de la lista desplegable."));
        sh_lbl->setToolTip(sh_tip);
        if (auto* sh_combo = findChild<QComboBox*>(QStringLiteral("retroarchShaderCombo"))) {
            sh_combo->setToolTip(sh_tip);
            const auto& catalog = StormShaders::GetRetroArchShaderCatalog();
            for (int i = 0; i < sh_combo->count() && i < static_cast<int>(catalog.size()); ++i) {
                sh_combo->setItemText(i, StormShaders::GetLocalizedName(catalog[static_cast<std::size_t>(i)]));
            }
        }
    }
    if (auto* fs_w = findChild<QWidget*>(QStringLiteral("frameSkipSettingWidget"))) {
        const QString fs_lbl = StormLang11(QStringLiteral("Пропуск кадров:"), QStringLiteral("Frame skip:"), QStringLiteral("Bildübersprung:"), QStringLiteral("Saut d'images :"), QStringLiteral("Salto de fotogramas:"), QStringLiteral("Salto fotogrammi:"), QStringLiteral("Pulo de quadros:"), QStringLiteral("跳帧:"), QStringLiteral("フレームスキップ:"), QStringLiteral("프레임 건너뛰기:"), QStringLiteral("تخطي الإطارات:"), QStringLiteral("फ्रेम स्किप:"));
        const QString fs_tip = StormLang11(QStringLiteral("0 рисует каждый кадр. Значения 1-3 пропускают промежуточные кадры, сохраняя отрисовки с записью в память."), QStringLiteral("0 draws every frame. Values 1-3 skip intermediate frames while keeping memory-writing draws intact."), QStringLiteral("0 zeichnet jedes Bild. Werte 1-3 überspringen Zwischenbilder und erhalten speicherschreibende Zeichenvorgänge."), QStringLiteral("0 affiche chaque image. Les valeurs 1-3 ignorent les images intermédiaires tout en conservant les rendus écrivant en mémoire."), QStringLiteral("0 dibuja cada fotograma. Los valores 1-3 omiten fotogramas intermedios manteniendo los dibujados que escriben en memoria."), QStringLiteral("0 disegna ogni fotogramma. I valori 1-3 saltano i fotogrammi intermedi mantenendo i disegni che scrivono in memoria."), QStringLiteral("0 desenha cada quadro. Os valores 1-3 ignoram quadros intermediários mantendo os desenhos que gravam na memória."), QStringLiteral("0 绘制每一帧。1-3 会跳过中间帧，同时保留写入内存的绘制操作。"), QStringLiteral("0 は全フレームを描画します。1-3 はメモリ書き込みを伴う描画を維持したまま中間フレームをスキップします。"), QStringLiteral("0은 모든 프레임을 그립니다. 1-3은 메모리 기록 그리기를 유지하면서 중간 프레임을 건너뜁니다."), QStringLiteral("0 يرسم كل إطار. القيم 1-3 تتخطى الإطارات الوسيطة مع الحفاظ على عمليات الرسم التي تكتب في الذاكرة."), QStringLiteral("0 हर फ्रेम रेंडर करता है। मान 1-3 मेमोरी में लिखने वाले ड्रॉ को सुरक्षित रखते हुए बीच के फ्रेम छोड़ते हैं।"));
        if (auto* lbl = fs_w->findChild<QLabel*>()) lbl->setText(fs_lbl);
        fs_w->setToolTip(fs_tip);
    }
    PopulateVSyncModeSelection(false);
    UpdateResolutionItems();
    UpdateFsrSliderState();
    UpdatePostProcessingStatus();
    if (post_proc_manager_label) {
        post_proc_manager_label->setText(tr("Post-Processing Effects:"));
    }
    if (post_proc_manager_btn) {
        post_proc_manager_btn->setText(tr("Manage Effects..."));
        post_proc_manager_btn->setToolTip(
            tr("Open the real-time single-pass post-processing manager with 5 presets and 12 stackable effects."));
    }
}

void ConfigureGraphics::UpdatePostProcessingStatus() {
    if (!post_proc_status_label) {
        return;
    }
    const bool enabled = Settings::values.post_proc_enabled.GetValue();
    const int active = PostProcessingDialog::CountActiveEffects();
    if (!enabled) {
        post_proc_status_label->setText(tr("Disabled"));
        StormDesign::ApplyDynamicProperty(post_proc_status_label, "stormTone",
                                          QStringLiteral("warning"));
    } else {
        post_proc_status_label->setText(tr("Active (%1/12)").arg(active));
        StormDesign::ApplyDynamicProperty(post_proc_status_label, "stormTone",
                                          active > 0 ? QStringLiteral("success")
                                                     : QStringLiteral("accent"));
    }
}

void ConfigureGraphics::UpdateResolutionItems() {
    if (!resolution_combobox) {
        return;
    }
    const bool is_docked = Settings::values.use_docked_mode.GetValue() == Settings::ConsoleMode::Docked;
    const std::vector<QString> res_texts = {
        is_docked ? tr("0.25X (270p)") : tr("0.25X (180p)"),
        is_docked ? tr("0.5X (540p)") : tr("0.5X (360p)"),
        is_docked ? tr("0.75X (810p)") : tr("0.75X (540p)"),
        is_docked ? tr("1X (1080p)") : tr("1X (720p)"),
        is_docked ? tr("1.25X (1350p)") : tr("1.25X (900p)"),
        is_docked ? tr("1.5X (1620p)") : tr("1.5X (1080p)"),
        is_docked ? tr("2X (2160p / 4K)") : tr("2X (1440p / 2K)"),
        is_docked ? tr("3X (3240p / 6K)") : tr("3X (2160p / 4K)"),
        is_docked ? tr("4X (4320p / 8K)") : tr("4X (2880p)"),
        is_docked ? tr("5X (5400p)") : tr("5X (3600p)"),
        is_docked ? tr("6X (6480p)") : tr("6X (4320p)"),
        is_docked ? tr("7X (7560p)") : tr("7X (5040p)"),
        is_docked ? tr("8X (8640p)") : tr("8X (5760p)"),
    };
    for (int i = 0; i < resolution_combobox->count() && i < static_cast<int>(res_texts.size()); ++i) {
        resolution_combobox->setItemText(i, res_texts[i]);
    }
}

void ConfigureGraphics::UpdateBackgroundColorButton(QColor color) {
    bg_color = color;

    QPixmap pixmap(ui->bg_button->size());
    pixmap.fill(bg_color);

    const QIcon color_icon(pixmap);
    ui->bg_button->setIcon(color_icon);
}

void ConfigureGraphics::UpdateAPILayout() {
    bool runtime_lock = !system.IsPoweredOn();
    bool need_global = !(Settings::IsConfiguringGlobal() || api_restore_global_button->isEnabled());
    vulkan_device = Settings::values.vulkan_device.GetValue(need_global);
    vulkan_device_widget->setEnabled(!need_global && runtime_lock);

    const auto current_backend = GetCurrentGraphicsBackend();
    const bool is_vulkan = current_backend == Settings::RendererBackend::Vulkan;
    vulkan_device_widget->setVisible(is_vulkan);
    if (is_vulkan && int(vulkan_device) < vulkan_device_combobox->count()) {
        vulkan_device_combobox->setCurrentIndex(vulkan_device);
    }
    UpdateDriverDetails(vulkan_device_combobox ? vulkan_device_combobox->currentIndex() : 0);
}

void ConfigureGraphics::RetrieveVulkanDevices() {
    vulkan_devices.clear();
    vulkan_devices.reserve(records.size());
    device_present_modes.clear();
    device_present_modes.reserve(records.size());
    for (const auto& record : records) {
        vulkan_devices.push_back(QString::fromStdString(record.name));
        device_present_modes.push_back(record.vsync_support);

        if (record.has_broken_compute) {
            expose_compute_option();
        }
    }
}

Settings::RendererBackend ConfigureGraphics::GetCurrentGraphicsBackend() const {
    const auto selected_backend = [&]() {
        auto const index = Settings::EnumMetadata<Settings::RendererBackend>::Index();
        if (!Settings::IsConfiguringGlobal() && api_restore_global_button && !api_restore_global_button->isEnabled())
            return Settings::values.renderer_backend.GetValue(true);
        const auto it = combobox_translations.find(index);
        if (it != combobox_translations.end() && api_combobox && api_combobox->currentIndex() >= 0 &&
            static_cast<size_t>(api_combobox->currentIndex()) < it->second.size()) {
            return Settings::RendererBackend(it->second[api_combobox->currentIndex()].first);
        }
        return Settings::values.renderer_backend.GetValue();
    }();

    if (selected_backend == Settings::RendererBackend::Vulkan &&
        UISettings::values.has_broken_vulkan)
        return Settings::RendererBackend::OpenGL_GLSL;
    return selected_backend;
}

void ConfigureGraphics::SetupPerformancePresets() {
    // Redundant duplicate combobox removed in favor of unified 1-Click presets and SettingsProfilesDialog
    m_preset_combobox = nullptr;
}

void ConfigureGraphics::UpdatePresetSelection() {
    if (!m_preset_combobox) return;
    const bool blocked = m_preset_combobox->blockSignals(true);
    if (Settings::values.eco_thermal_mode.GetValue() &&
        Settings::values.resolution_setup.GetValue() == Settings::ResolutionSetup::Res1X &&
        Settings::values.gpu_accuracy.GetValue() == Settings::GpuAccuracy::Low) {
        m_preset_combobox->setCurrentIndex(0);
    } else if (!Settings::values.eco_thermal_mode.GetValue() &&
               Settings::values.resolution_setup.GetValue() == Settings::ResolutionSetup::Res1X &&
               Settings::values.gpu_accuracy.GetValue() == Settings::GpuAccuracy::Normal) {
        m_preset_combobox->setCurrentIndex(1);
    } else if (!Settings::values.eco_thermal_mode.GetValue() &&
               Settings::values.resolution_setup.GetValue() == Settings::ResolutionSetup::Res2X &&
               Settings::values.gpu_accuracy.GetValue() == Settings::GpuAccuracy::High) {
        m_preset_combobox->setCurrentIndex(2);
    } else {
        m_preset_combobox->setCurrentIndex(3);
    }
    m_preset_combobox->blockSignals(blocked);
}

void ConfigureGraphics::ApplyPerformancePreset(int index) {
    struct TargetPreset {
        Settings::ResolutionSetup res;
        Settings::AstcDecodeMode astc;
        Settings::AstcRecompression astc_recomp;
        bool async_shaders;
        bool eco_thermal;
        Settings::VSyncMode vsync;
        bool speed_limit_enabled;
        u16 speed_limit_val;
        Settings::GpuAccuracy accuracy;
        QString name;
    };

    TargetPreset target;
    if (index == 0) { // Battery Saver
        target = {
            Settings::ResolutionSetup::Res1X,
            Settings::AstcDecodeMode::CpuAsynchronous,
            Settings::AstcRecompression::Bc3,
            true,
            true,
            Settings::VSyncMode::Fifo,
            true,
            100,
            Settings::GpuAccuracy::Low,
            StormLang(QStringLiteral("Экономия батареи"), QStringLiteral("Battery Saver"))
        };
    } else if (index == 1) { // Balanced
        target = {
            Settings::ResolutionSetup::Res1X,
            Settings::AstcDecodeMode::Gpu,
            Settings::AstcRecompression::Uncompressed,
            true,
            false,
            Settings::VSyncMode::Fifo,
            true,
            100,
            Settings::GpuAccuracy::Normal,
            StormLang(QStringLiteral("Баланс"), QStringLiteral("Balanced"))
        };
    } else { // Maximum Quality
        target = {
            Settings::ResolutionSetup::Res2X,
            Settings::AstcDecodeMode::Gpu,
            Settings::AstcRecompression::Uncompressed,
            true,
            false,
            Settings::VSyncMode::Fifo,
            true,
            100,
            Settings::GpuAccuracy::High,
            StormLang(QStringLiteral("Максимальное качество"), QStringLiteral("Maximum Quality"))
        };
    }

    QStringList diffs;
    if (Settings::values.resolution_setup.GetValue() != target.res) {
        diffs.append(StormLang(
            QStringLiteral("• Разрешение: изменено на %1").arg(index == 2 ? QStringLiteral("2x (1440p/4K)") : QStringLiteral("1x (720p/1080p)")),
            QStringLiteral("• Resolution: changed to %1").arg(index == 2 ? QStringLiteral("2x (1440p/4K)") : QStringLiteral("1x (720p/1080p)"))));
    }
    if (Settings::values.gpu_accuracy.GetValue() != target.accuracy) {
        diffs.append(StormLang(
            QStringLiteral("• Точность GPU: изменено на %1").arg(index == 0 ? QStringLiteral("Низкая") : (index == 1 ? QStringLiteral("Обычная") : QStringLiteral("Высокая"))),
            QStringLiteral("• GPU Accuracy: changed to %1").arg(index == 0 ? QStringLiteral("Low") : (index == 1 ? QStringLiteral("Normal") : QStringLiteral("High")))));
    }
    if (Settings::values.eco_thermal_mode.GetValue() != target.eco_thermal) {
        diffs.append(StormLang(
            QStringLiteral("• Энергосбережение (Eco Thermal): %1").arg(target.eco_thermal ? QStringLiteral("Включено") : QStringLiteral("Выключено")),
            QStringLiteral("• Eco Thermal Mode: %1").arg(target.eco_thermal ? QStringLiteral("Enabled") : QStringLiteral("Disabled"))));
    }
    if (Settings::values.accelerate_astc.GetValue() != target.astc) {
        diffs.append(StormLang(
            QStringLiteral("• Декодирование ASTC: %1").arg(index == 0 ? QStringLiteral("CPU (Асинхронно)") : QStringLiteral("GPU")),
            QStringLiteral("• ASTC Decoding: %1").arg(index == 0 ? QStringLiteral("CPU (Async)") : QStringLiteral("GPU"))));
    }

    if (!diffs.isEmpty()) {
        QMessageBox msg(this);
        msg.setWindowTitle(StormLang11(
            QStringLiteral("Применить профиль?"),
            QStringLiteral("Apply Preset?"),
            QStringLiteral("Profil anwenden?"),
            QStringLiteral("Appliquer le profil ?"),
            QStringLiteral("¿Aplicar perfil?"),
            QStringLiteral("Applicare il profilo?"),
            QStringLiteral("Aplicar perfil?"),
            QStringLiteral("应用配置文件？"),
            QStringLiteral("プロファイルを適用しますか？"),
            QStringLiteral("프로필을 적용하시겠습니까?"),
            QStringLiteral("تطبيق الملف التعريفي؟"),
            QStringLiteral("प्रोफ़ाइल लागू करें?")
        ));
        msg.setText(StormLang11(
            QStringLiteral("<b>Применение профиля: %1</b><br><br>Будут изменены следующие параметры:<br>%2<br>Применить изменения?")
                .arg(target.name).arg(diffs.join(QStringLiteral("<br>"))),
            QStringLiteral("<b>Apply preset: %1</b><br><br>The following parameters will be modified:<br>%2<br>Apply changes?")
                .arg(target.name).arg(diffs.join(QStringLiteral("<br>"))),
            QStringLiteral("<b>Profil anwenden: %1</b><br><br>Die folgenden Parameter werden geändert:<br>%2<br>Änderungen anwenden?")
                .arg(target.name).arg(diffs.join(QStringLiteral("<br>"))),
            QStringLiteral("<b>Application du profil : %1</b><br><br>Les paramètres suivants seront modifiés :<br>%2<br>Appliquer les modifications ?")
                .arg(target.name).arg(diffs.join(QStringLiteral("<br>"))),
            QStringLiteral("<b>Aplicar perfil: %1</b><br><br>Se modificarán los siguientes parámetros:<br>%2<br>¿Aplicar cambios?")
                .arg(target.name).arg(diffs.join(QStringLiteral("<br>"))),
            QStringLiteral("<b>Applica profilo: %1</b><br><br>I seguenti parametri verranno modificati:<br>%2<br>Applicare le modifiche?")
                .arg(target.name).arg(diffs.join(QStringLiteral("<br>"))),
            QStringLiteral("<b>Aplicar perfil: %1</b><br><br>Os seguintes parâmetros serão modificados:<br>%2<br>Aplicar alterações?")
                .arg(target.name).arg(diffs.join(QStringLiteral("<br>"))),
            QStringLiteral("<b>应用配置文件：%1</b><br><br>将修改以下参数：<br>%2<br>应用更改？")
                .arg(target.name).arg(diffs.join(QStringLiteral("<br>"))),
            QStringLiteral("<b>プロファイル適用：%1</b><br><br>以下のパラメータが変更されます：<br>%2<br>変更を適用しますか？")
                .arg(target.name).arg(diffs.join(QStringLiteral("<br>"))),
            QStringLiteral("<b>프로필 적용: %1</b><br><br>다음 매개변수가 수정됩니다:<br>%2<br>변경사항을 적용하시겠습니까?")
                .arg(target.name).arg(diffs.join(QStringLiteral("<br>"))),
            QStringLiteral("<b>تطبيق الملف: %1</b><br><br>سيتم تعديل المعلمات التالية:<br>%2<br>هل تريد تطبيق التغييرات؟")
                .arg(target.name).arg(diffs.join(QStringLiteral("<br>"))),
            QStringLiteral("<b>प्रोफ़ाइल लागू करें: %1</b><br><br>निम्नलिखित पैरामीटर बदले जाएंगे:<br>%2<br>क्या परिवर्तन लागू करें?")
                .arg(target.name).arg(diffs.join(QStringLiteral("<br>")))
        ));
        msg.setIcon(QMessageBox::Question);
        auto* ok_btn = msg.addButton(StormLang11(
            QStringLiteral("Применить"),
            QStringLiteral("Apply"),
            QStringLiteral("Anwenden"),
            QStringLiteral("Appliquer"),
            QStringLiteral("Aplicar"),
            QStringLiteral("Applica"),
            QStringLiteral("Aplicar"),
            QStringLiteral("应用"),
            QStringLiteral("適用"),
            QStringLiteral("적용"),
            QStringLiteral("تطبيق"),
            QStringLiteral("लागू करें")
        ), QMessageBox::AcceptRole);
        const auto ok_pal = StormTheme::GetThemePalette();
        const QColor ok_acc(ok_pal.accent);
        const QColor ok_acc_dark = ok_acc.darker(130);
        const QColor ok_acc_lighter = ok_acc.lighter(125);
        ok_btn->setStyleSheet(QStringLiteral(
            "QPushButton {"
            "  min-width: 135px; min-height: 36px; padding: 6px 22px;"
            "  font-weight: 700; font-size: 12px; border-radius: 7px;"
            "  background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %1, stop:1 %2);"
            "  color: #FFFFFF; border: 1px solid %2;"
            "}"
            "QPushButton:hover {"
            "  background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %3, stop:1 %1);"
            "}"
            "QPushButton:pressed {"
            "  background: %4;"
            "}").arg(ok_acc.name(), ok_acc_dark.name(), ok_acc_lighter.name(), ok_acc.darker(150).name()));

        auto* cancel_btn = msg.addButton(StormCancelText(), QMessageBox::RejectRole);
        cancel_btn->setProperty("isCancelButton", true);
        cancel_btn->setStyleSheet(QStringLiteral(
            "QPushButton {"
            "  min-width: 135px; min-height: 36px; padding: 6px 22px;"
            "} ") + StormCancelButtonStyle());

        msg.exec();
        if (msg.clickedButton() != ok_btn) {
            UpdatePresetSelection();
            return;
        }
    }

    Settings::values.resolution_setup.SetValue(target.res);
    Settings::values.accelerate_astc.SetValue(target.astc);
    Settings::values.astc_recompression.SetValue(target.astc_recomp);
    Settings::values.use_asynchronous_shaders.SetValue(target.async_shaders);
    Settings::values.eco_thermal_mode.SetValue(target.eco_thermal);
    Settings::values.vsync_mode.SetValue(target.vsync);
    Settings::values.use_speed_limit.SetValue(target.speed_limit_enabled);
    Settings::values.speed_limit.SetValue(target.speed_limit_val);
    Settings::values.gpu_accuracy.SetValue(target.accuracy);

    ConfigurationShared::ReloadAllActiveWidgets();
    SetConfiguration();
}
