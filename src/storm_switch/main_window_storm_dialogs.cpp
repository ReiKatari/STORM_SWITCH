// SPDX-FileCopyrightText: Copyright 2026 STORM TEAM
// SPDX-License-Identifier: GPL-3.0-or-later

// L-02 modular split: MainWindow dialog actions, status button refreshers, and window lifecycle events.

#include "storm_switch/main_window_internal.h"
#include "storm_switch/common/storm_icons.h"
#include "storm_switch/post_processing_dialog.h"
#include "video_core/gpu.h"
#include "video_core/renderer_base.h"

void MainWindow::OnOpenPostProcessingDialog() {
    if (m_post_processing_dialog) {
        m_post_processing_dialog->show();
        m_post_processing_dialog->raise();
        m_post_processing_dialog->activateWindow();
        return;
    }
    m_post_processing_dialog = new PostProcessingDialog(this, false);
    m_post_processing_dialog->setAttribute(Qt::WA_DeleteOnClose, true);
    connect(m_post_processing_dialog, &QObject::destroyed, this,
            [this]() { m_post_processing_dialog = nullptr; });
    m_post_processing_dialog->show();
}

void MainWindow::OnFlushMemoryCaches() {
    if (!emulation_running || !QtCommon::system || !QtCommon::system->IsPoweredOn()) {
        return;
    }
    QtCommon::system->GPU().Renderer().RequestMemoryFlush();
    if (statusBar()) {
        statusBar()->showMessage(tr("Memory flush requested."), 3000);
    }
}

void MainWindow::UpdateVSyncText() {
    if (!vsync_mode_button) return;
    const auto mode_short_label = [](Settings::VSyncMode mode) -> QString {
        switch (mode) {
        case Settings::VSyncMode::Immediate:
            return StormLangStorm11(QStringLiteral("Выключен"), QStringLiteral("Off"), QStringLiteral("Aus"), QStringLiteral("Désactivé"),
                                    QStringLiteral("关闭"), QStringLiteral("끄기"), QStringLiteral("オフ"), QStringLiteral("Desactivado"),
                                    QStringLiteral("Disattivato"), QStringLiteral("Desativado"), QStringLiteral("बंद"));
        case Settings::VSyncMode::Mailbox:     return QStringLiteral("Mailbox");
        case Settings::VSyncMode::Fifo:        return QStringLiteral("FIFO");
        case Settings::VSyncMode::FifoRelaxed: return QStringLiteral("FIFO Relaxed");
        default:                               return QStringLiteral("FIFO");
        }
    };
    const auto requested_vsync = Settings::values.vsync_mode.GetValue();
    const s32 active_raw = Settings::values.active_present_mode.load(std::memory_order_relaxed);
    const bool has_active =
        active_raw >= 0 && active_raw <= static_cast<s32>(Settings::VSyncMode::FifoRelaxed);
    const auto displayed_vsync =
        has_active ? static_cast<Settings::VSyncMode>(active_raw) : requested_vsync;
    const QString val_text = mode_short_label(displayed_vsync);
    vsync_mode_button->setIcon(StormIcons::Get(StormIcons::IconId::Frametime, 15));
    vsync_mode_button->setText(StormLangStorm11(
        QStringLiteral("VSync: %1"), QStringLiteral("VSync: %1"), QStringLiteral("VSync: %1"), QStringLiteral("VSync : %1"),
        QStringLiteral("垂直同步: %1"), QStringLiteral("수직 동기화: %1"), QStringLiteral("垂直同期: %1"), QStringLiteral("VSync: %1"),
        QStringLiteral("VSync: %1"), QStringLiteral("VSync: %1"), QStringLiteral("VSync: %1")).arg(val_text));
    if (has_active && displayed_vsync != requested_vsync) {
        vsync_mode_button->setToolTip(StormLang(
            QStringLiteral("Режим VSync: фактический %1 (запрошен %2 - недоступен на драйвере или ограничен)"),
            QStringLiteral("VSync mode: active %1 (requested %2 - unavailable on driver or overridden)"),
            QStringLiteral("VSync-Modus: aktiv %1 (angefordert %2 - vom Treiber nicht unterstützt oder überschrieben)"),
            QStringLiteral("Mode VSync : actif %1 (demandé %2 - non pris en charge par le pilote ou remplacé)"),
            QStringLiteral("垂直同步模式：实际 %1（已请求 %2 - 驱动不支持或已被覆盖）"),
            QStringLiteral("VSync モード: 実際 %1 (要求 %2 - ドライバ非対応または上書き)")
        ).arg(val_text, mode_short_label(requested_vsync)));
    } else if (has_active) {
        vsync_mode_button->setToolTip(StormLang(
            QStringLiteral("Фактический режим VSync: %1"),
            QStringLiteral("Active VSync mode: %1"),
            QStringLiteral("Aktiver VSync-Modus: %1"),
            QStringLiteral("Mode VSync actif : %1"),
            QStringLiteral("当前垂直同步模式：%1"),
            QStringLiteral("現在の VSync モード: %1")
        ).arg(val_text));
    } else {
        vsync_mode_button->setToolTip(StormLang(
            QStringLiteral("Режим VSync: %1"),
            QStringLiteral("VSync mode: %1"),
            QStringLiteral("VSync-Modus: %1"),
            QStringLiteral("Mode VSync : %1"),
            QStringLiteral("垂直同步模式：%1"),
            QStringLiteral("VSync モード: %1")
        ).arg(val_text));
    }
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::UpdateSpeedLimitText() {
    if (!speed_limit_button) return;
    speed_limit_button->setIcon(StormIcons::Get(StormIcons::IconId::SpeedLimit, 15));
    if (!Settings::values.use_speed_limit.GetValue()) {
        speed_limit_button->setText(StormLangStorm11(
            QStringLiteral("Без лимита"), QStringLiteral("Unlimited"), QStringLiteral("Unbegrenzt"), QStringLiteral("Illimitée"),
            QStringLiteral("无限制"), QStringLiteral("제한 없음"), QStringLiteral("無制限"), QStringLiteral("Sin límite"),
            QStringLiteral("Illimitata"), QStringLiteral("Ilimitada"), QStringLiteral("असीमित")));
    } else {
        speed_limit_button->setText(QStringLiteral("%1%").arg(Settings::SpeedLimit()));
    }
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::UpdateNvdecText() {
    if (!nvdec_status_button) return;
    QString val_text = StormLang(QStringLiteral("ГПУ"), QStringLiteral("GPU"));
    switch (Settings::values.nvdec_emulation.GetValue()) {
    case Settings::NvdecEmulation::Off:
        val_text = StormLangStorm11(QStringLiteral("Выключено"), QStringLiteral("Off"), QStringLiteral("Aus"), QStringLiteral("Désactivé"),
                                    QStringLiteral("关闭"), QStringLiteral("끄기"), QStringLiteral("オフ"), QStringLiteral("Desactivado"),
                                    QStringLiteral("Disattivato"), QStringLiteral("Desativado"), QStringLiteral("बंद"));
        break;
    case Settings::NvdecEmulation::Cpu:
        val_text = StormLang(QStringLiteral("ЦП"), QStringLiteral("CPU"));
        break;
    case Settings::NvdecEmulation::Gpu:
        break;
    case Settings::NvdecEmulation::Hybrid:
        val_text = StormLangStorm11(QStringLiteral("Гибрид"), QStringLiteral("Hybrid"), QStringLiteral("Hybrid"), QStringLiteral("Hybride"),
                                    QStringLiteral("混合"), QStringLiteral("하이브리드"), QStringLiteral("ハイブリッド"), QStringLiteral("Híbrido"),
                                    QStringLiteral("Ibrido"), QStringLiteral("Híbrido"), QStringLiteral("हाइब्रिड"));
        break;
    default:
        break;
    }
    nvdec_status_button->setIcon(StormIcons::Get(StormIcons::IconId::Camera, 15));
    nvdec_status_button->setText(QStringLiteral("NVDEC: %1").arg(val_text));
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::UpdateCpuAccuracyText() {
    if (!cpu_accuracy_button) return;
    QString val_text = StormLangStorm11(QStringLiteral("Авто"), QStringLiteral("Auto"), QStringLiteral("Auto"), QStringLiteral("Auto"),
                                        QStringLiteral("自动"), QStringLiteral("자동"), QStringLiteral("自動"), QStringLiteral("Auto"),
                                        QStringLiteral("Auto"), QStringLiteral("Auto"), QStringLiteral("ऑटो"));
    switch (Settings::values.cpu_accuracy.GetValue()) {
    case Settings::CpuAccuracy::Accurate:
        val_text = StormLangStorm11(QStringLiteral("Точно"), QStringLiteral("Accurate"), QStringLiteral("Genau"), QStringLiteral("Précis"),
                                    QStringLiteral("准确"), QStringLiteral("정확함"), QStringLiteral("正確"), QStringLiteral("Preciso"),
                                    QStringLiteral("Accurato"), QStringLiteral("Preciso"), QStringLiteral("सटीक"));
        break;
    case Settings::CpuAccuracy::Unsafe:
        val_text = StormLangStorm11(QStringLiteral("Небезопасно"), QStringLiteral("Unsafe"), QStringLiteral("Unsicher"), QStringLiteral("Non sécurisé"),
                                    QStringLiteral("不安全"), QStringLiteral("안전하지 않음"), QStringLiteral("非安全"), QStringLiteral("Inseguro"),
                                    QStringLiteral("Non sicuro"), QStringLiteral("Inseguro"), QStringLiteral("असुरक्षित"));
        break;
    case Settings::CpuAccuracy::Paranoid:
        val_text = StormLangStorm11(QStringLiteral("Параноид"), QStringLiteral("Paranoid"), QStringLiteral("Paranoid"), QStringLiteral("Paranoïaque"),
                                    QStringLiteral("偏执"), QStringLiteral("편집증"), QStringLiteral("パラノイド"), QStringLiteral("Paranoico"),
                                    QStringLiteral("Paranoico"), QStringLiteral("Paranoico"), QStringLiteral("पैरानॉइड"));
        break;
    case Settings::CpuAccuracy::Debugging:
        val_text = StormLangStorm11(QStringLiteral("Отладка"), QStringLiteral("Debugging"), QStringLiteral("Debugging"), QStringLiteral("Débogage"),
                                    QStringLiteral("调试"), QStringLiteral("디버깅"), QStringLiteral("デバッグ"), QStringLiteral("Depuración"),
                                    QStringLiteral("Debug"), QStringLiteral("Depuração"), QStringLiteral("डीबगिंग"));
        break;
    case Settings::CpuAccuracy::Auto:
    default:
        break;
    }
    cpu_accuracy_button->setIcon(StormIcons::Get(StormIcons::IconId::CatCpu, 15));
    cpu_accuracy_button->setText(StormLangStorm11(
        QStringLiteral("Точность ЦП: %1"), QStringLiteral("CPU accuracy: %1"), QStringLiteral("CPU-Genauigkeit: %1"), QStringLiteral("Précision CPU : %1"),
        QStringLiteral("CPU 精度: %1"), QStringLiteral("CPU 정확도: %1"), QStringLiteral("CPU 精度: %1"), QStringLiteral("Precisión CPU: %1"),
        QStringLiteral("Precisione CPU: %1"), QStringLiteral("Precisão CPU: %1"), QStringLiteral("CPU सटीकता: %1")).arg(val_text));
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::UpdateDiskCacheText() {
    if (!disk_cache_button) return;
    const bool enabled = Settings::values.use_disk_shader_cache.GetValue();
    disk_cache_button->setIcon(StormIcons::Get(StormIcons::IconId::SaveDisk, 15));
    disk_cache_button->setText(enabled
        ? StormLangStorm11(QStringLiteral("Кэш шейдеров: Включён"), QStringLiteral("Disk cache: On"), QStringLiteral("Shader-Cache: Ein"), QStringLiteral("Cache disque : Activé"),
                           QStringLiteral("着色器缓存: 开启"), QStringLiteral("디스크 캐시: 켜짐"), QStringLiteral("シェーダーキャッシュ: オン"), QStringLiteral("Caché de disco: Activada"),
                           QStringLiteral("Cache disco: Attiva"), QStringLiteral("Cache de disco: Ativo"), QStringLiteral("डिस्क कैश: चालू"))
        : StormLangStorm11(QStringLiteral("Кэш шейдеров: Выключен"), QStringLiteral("Disk cache: Off"), QStringLiteral("Shader-Cache: Aus"), QStringLiteral("Cache disque : Désactivé"),
                           QStringLiteral("着色器缓存: 关闭"), QStringLiteral("디스크 캐시: 꺼짐"), QStringLiteral("シェーダーキャッシュ: オフ"), QStringLiteral("Caché de disco: Desactivada"),
                           QStringLiteral("Cache disco: Disattiva"), QStringLiteral("Cache de disco: Desativado"), QStringLiteral("डिस्क कैश: बंद")));
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::UpdateRefreshButton() {
    if (!refresh_button) return;
    refresh_button->setIcon(StormIcons::Get(StormIcons::IconId::Refresh, 15));
    refresh_button->setText(StormLangStorm11(
        QStringLiteral("Обновить"), QStringLiteral("Refresh"), QStringLiteral("Aktualisieren"), QStringLiteral("Actualiser"),
        QStringLiteral("刷新"), QStringLiteral("새로고침"), QStringLiteral("更新"), QStringLiteral("Actualizar"),
        QStringLiteral("Aggiorna"), QStringLiteral("Atualizar"), QStringLiteral("रीफ़्रेश करें")));
    refresh_button->setToolTip(StormLang(
        QStringLiteral("Обновить список игр"),
        QStringLiteral("Refresh game list"),
        QStringLiteral("Spielliste aktualisieren"),
        QStringLiteral("Actualiser la liste des jeux"),
        QStringLiteral("刷新游戏列表"),
        QStringLiteral("ゲームリストを更新")
    ));
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::UpdateFullscreenButton() {
    if (!fullscreen_button) return;
    const bool is_full = ui->action_Fullscreen->isChecked();
    fullscreen_button->setIcon(StormIcons::Get(StormIcons::IconId::TabUi, 15));
    fullscreen_button->setText(is_full
        ? StormLangStorm11(QStringLiteral("Экран: Полный"), QStringLiteral("Screen: Fullscreen"), QStringLiteral("Bildschirm: Vollbild"), QStringLiteral("Écran : Plein écran"),
                           QStringLiteral("屏幕: 全屏"), QStringLiteral("화면: 전체 화면"), QStringLiteral("画面: フルスクリーン"), QStringLiteral("Pantalla: Completa"),
                           QStringLiteral("Schermo: Intero"), QStringLiteral("Tela: Cheia"), QStringLiteral("स्क्रीन: पूर्ण"))
        : StormLangStorm11(QStringLiteral("Экран: Окно"), QStringLiteral("Screen: Windowed"), QStringLiteral("Bildschirm: Fenster"), QStringLiteral("Écran : Fenêtre"),
                           QStringLiteral("屏幕: 窗口"), QStringLiteral("화면: 창 모드"), QStringLiteral("画面: ウィンドウ"), QStringLiteral("Pantalla: Ventana"),
                           QStringLiteral("Schermo: Finestra"), QStringLiteral("Tela: Janela"), QStringLiteral("स्क्रीन: विंडो")));
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::UpdateMuteButton() {
    if (!mute_button) return;
    const bool muted = Settings::values.audio_muted.GetValue();
    mute_button->setIcon(StormIcons::Get(muted ? StormIcons::IconId::VolumeMute : StormIcons::IconId::VolumeHigh, 15));
    mute_button->setText(muted
        ? StormLangStorm11(QStringLiteral("Звук: Выключен"), QStringLiteral("Sound: Muted"), QStringLiteral("Ton: Stumm"), QStringLiteral("Son : Muet"),
                           QStringLiteral("声音: 静音"), QStringLiteral("소리: 음소거"), QStringLiteral("サウンド: 消音"), QStringLiteral("Sonido: Silenciado"),
                           QStringLiteral("Audio: Muto"), QStringLiteral("Som: Mudo"), QStringLiteral("ध्वनि: म्यूट"))
        : StormLangStorm11(QStringLiteral("Звук: Включён"), QStringLiteral("Sound: On"), QStringLiteral("Ton: Ein"), QStringLiteral("Son : Activé"),
                           QStringLiteral("声音: 开启"), QStringLiteral("소리: 켜짐"), QStringLiteral("サウンド: オン"), QStringLiteral("Sonido: Activado"),
                           QStringLiteral("Audio: Attivo"), QStringLiteral("Som: Ativo"), QStringLiteral("ध्वनि: चालू")));
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::UpdateVolumePopupStyle() {
    if (!volume_popup) {
        return;
    }
    const QString ui_font = StormDesign::ResolveActiveUiFontFamily();
    StormDesign::PropagateFontToWidgetTree(volume_popup, ui_font);
}


void MainWindow::SetDiscordEnabled([[maybe_unused]] bool state) {
#ifdef USE_DISCORD_PRESENCE
    if (state)
        discord_rpc = std::make_unique<DiscordRPC::DiscordImpl>(*QtCommon::system);
    else
        discord_rpc = std::make_unique<DiscordRPC::NullImpl>();
#else
    discord_rpc = std::make_unique<DiscordRPC::NullImpl>();
#endif
    discord_rpc->Update();
}

void MainWindow::SetGamemodeEnabled(bool state) {
    if (emulation_running) {
        if (state)
            Common::FeralGamemode::Start();
        else
            Common::FeralGamemode::Stop();
    }
}

void MainWindow::changeEvent(QEvent* event) {
    if (event->type() == QEvent::WindowDeactivate ||
        (event->type() == QEvent::ActivationChange && !isActiveWindow())) {
        SetMouseCaptureState(false, false);
    }
    if (event->type() == QEvent::WindowStateChange) {
        if (isMinimized()) {
            SetMouseCaptureState(false, false);
            if (!emulation_running) {
                update_input_timer.stop();
            }
        } else if (isVisible()) {
            if (!update_input_timer.isActive()) {
                update_input_timer.start();
            }
        }
        QPointer<MainWindow> safe_this(this);
        QTimer::singleShot(0, this, [safe_this]() {
            if (safe_this) {
                safe_this->UpdateStatusBarResponsiveVisibility();
            }
        });
    } else if (event->type() == QEvent::LanguageChange || event->type() == QEvent::StyleChange ||
               event->type() == QEvent::FontChange || event->type() == QEvent::LayoutDirectionChange) {
        ScheduleStatusBarResponsiveUpdate();
    }
#ifdef __unix__
    // PaletteChange event appears to only reach so far into the GUI, explicitly asking to
    // UpdateUITheme is a decent work around
    if (event->type() == QEvent::PaletteChange) {
        const QPalette test_palette(qApp->palette());
        const QString current_theme = QString::fromStdString(UISettings::values.theme);
        // Keeping eye on QPalette::Window to avoid looping. QPalette::Text might be useful too
        static QColor last_window_color;
        const QColor window_color = test_palette.color(QPalette::Active, QPalette::Window);
        if (last_window_color != window_color && (current_theme == QStringLiteral("default") ||
                                                  current_theme == QStringLiteral("colorful"))) {
            UpdateUITheme();
        }
        last_window_color = window_color;
    }
#endif // __unix__
    QWidget::changeEvent(event);
}
void MainWindow::showEvent(QShowEvent* event) {
    QMainWindow::showEvent(event);
#ifdef _WIN32
    StormWin::UpdatePrimaryInstanceHwnd(reinterpret_cast<HWND>(winId()));
#endif
    if (!update_input_timer.isActive()) {
        update_input_timer.start();
    }
    UpdateStatusBarResponsiveVisibility();
    QPointer<MainWindow> safe_this(this);
    QTimer::singleShot(0, this, [safe_this]() {
        if (safe_this) {
            safe_this->UpdateStatusBarResponsiveVisibility();
        }
    });
}

void MainWindow::hideEvent(QHideEvent* event) {
    QMainWindow::hideEvent(event);
    if (!emulation_running) {
        update_input_timer.stop();
    }
}

Service::AM::FrontendAppletParameters MainWindow::ApplicationAppletParameters() {
    return Service::AM::FrontendAppletParameters{
        .applet_id = Service::AM::AppletId::Application,
        .applet_type = Service::AM::AppletType::Application,
    };
}

Service::AM::FrontendAppletParameters MainWindow::LibraryAppletParameters(
    u64 program_id, Service::AM::AppletId applet_id) {
    return Service::AM::FrontendAppletParameters{
        .program_id = program_id,
        .applet_id = applet_id,
        .applet_type = Service::AM::AppletType::LibraryApplet,
    };
}

void VolumeButton::wheelEvent(QWheelEvent* event) {

    int num_degrees = event->angleDelta().y() / 8;
    int num_steps = (num_degrees / 15) * scroll_multiplier;
    // Stated in QT docs: Most mouse types work in steps of 15 degrees, in which case the delta
    // value is a multiple of 120; i.e., 120 units * 1/8 = 15 degrees.

    if (num_steps > 0) {
        Settings::values.volume.SetValue(
            (std::min)(200, Settings::values.volume.GetValue() + num_steps));
    } else {
        Settings::values.volume.SetValue(
            (std::max)(0, Settings::values.volume.GetValue() + num_steps));
    }

    scroll_multiplier = (std::min)(MaxMultiplier, scroll_multiplier * 2);
    scroll_timer.start(100); // reset the multiplier if no scroll event occurs within 100 ms

    emit VolumeChanged();
    event->accept();
}

void VolumeButton::ResetMultiplier() {
    scroll_multiplier = 1;
}

#ifdef main
#undef main
#endif

#if !defined(QT_STATICPLUGIN) || defined(__APPLE__)
#define VMA_IMPLEMENTATION
#include "video_core/vulkan_common/vma.h"
#endif
