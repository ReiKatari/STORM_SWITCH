// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <string>
#ifdef HAS_OPENGL
#include <glad/glad.h>
#endif
#include <QtCore/qglobal.h>
#include "common/settings_enums.h"
#include "qt_common/config/uisettings.h"
#include "qt_common/abstract/frontend.h"
#if YUZU_USE_QT_MULTIMEDIA
#include <QCamera>
#include <QImageCapture>
#include <QMediaCaptureSession>
#include <QMediaDevices>
#include "input_common/drivers/camera.h"
#endif
#include <QApplication>
#include <QCursor>
#include <QEvent>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHoverEvent>
#include <QKeyEvent>
#include <QLayout>
#include <QList>
#include <QMessageBox>
#include <QScreen>
#include <QSize>
#include <QStringLiteral>
#include <QSurfaceFormat>
#include <QWindow>
#include <QtCore/qobjectdefs.h>
#ifdef HAS_OPENGL
#include <QOffscreenSurface>
#include <QOpenGLContext>
#endif
#include "common/scm_rev.h"
#include "common/settings.h"
#include "common/settings_input.h"
#include "core/core.h"
#include "core/cpu_manager.h"
#include "core/frontend/framebuffer_layout.h"
#include "core/frontend/graphics_context.h"
#include "core/hle/service/vi/conductor.h"
#include "input_common/drivers/keyboard.h"
#include "input_common/drivers/mouse.h"
#include "input_common/drivers/tas_input.h"
#include "input_common/drivers/touch_screen.h"
#include "input_common/main.h"
#include "qt_common/qt_common.h"
#include "video_core/gpu.h"
#include "video_core/renderer_base.h"
#include "storm_switch/bootmanager.h"
#include "storm_switch/common/storm_physical_key.h"
#include "storm_switch/main_window.h"
#include "qt_common/render/context.h"
#include "qt_common/render/emu_thread.h"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
namespace {
bool IsPanningModeActive() {
    const auto mode = Settings::values.mouse_mode.GetValue();
    return mode == Settings::MouseMode::MousePanning ||
           (mode == Settings::MouseMode::Off && Settings::values.mouse_panning.GetValue());
}

bool IsHidMouseModeActive() {
    const auto mode = Settings::values.mouse_mode.GetValue();
    return mode == Settings::MouseMode::HidMouse ||
           mode == Settings::MouseMode::JoyCon2Mouse ||
           (mode == Settings::MouseMode::Off && Settings::values.mouse_enabled.GetValue() &&
            !Settings::values.mouse_panning.GetValue());
}

bool IsTouchVirtualCursorActive() {
    return Settings::values.mouse_mode.GetValue() == Settings::MouseMode::TouchVirtualCursor;
}
} // namespace

class QObject;
class QPaintEngine;
class QSurface;

constexpr int default_mouse_constrain_timeout = 10;

class RenderWidget : public QWidget {
public:
    explicit RenderWidget(GRenderWindow* parent) : QWidget(parent) {
        setAttribute(Qt::WA_NativeWindow);
        setAttribute(Qt::WA_PaintOnScreen);
        if (QtCommon::GetWindowSystemType() == Core::Frontend::WindowSystemType::Wayland) {
            setAttribute(Qt::WA_DontCreateNativeAncestors);
        }
    }

    virtual ~RenderWidget() = default;

    QPaintEngine* paintEngine() const override {
        return nullptr;
    }
};

struct OpenGLRenderWidget : public RenderWidget {
    explicit OpenGLRenderWidget(GRenderWindow* parent) : RenderWidget(parent) {
        windowHandle()->setSurfaceType(QWindow::OpenGLSurface);
    }
    void SetContext(std::unique_ptr<Core::Frontend::GraphicsContext>&& context_) {
        context = std::move(context_);
    }
private:
    std::unique_ptr<Core::Frontend::GraphicsContext> context;
};

struct VulkanRenderWidget : public RenderWidget {
    explicit VulkanRenderWidget(GRenderWindow* parent) : RenderWidget(parent) {
        windowHandle()->setSurfaceType(QWindow::VulkanSurface);
    }
};

struct NullRenderWidget : public RenderWidget {
    explicit NullRenderWidget(GRenderWindow* parent) : RenderWidget(parent) {}
};

GRenderWindow::GRenderWindow(MainWindow* parent,
                             std::shared_ptr<InputCommon::InputSubsystem> input_subsystem_)
    : QWidget(parent), input_subsystem{std::move(input_subsystem_)}, main_window{parent} {
    setWindowTitle(QStringLiteral("%1 %2")
                       .arg(QString::fromUtf8(Common::g_build_name),
                            QString::fromUtf8(Common::g_build_version)));
    setAttribute(Qt::WA_AcceptTouchEvents);
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    input_subsystem->Initialize();
    this->setMouseTracking(true);

    strict_context_required = QGuiApplication::platformName() == QStringLiteral("wayland") ||
                              QGuiApplication::platformName() == QStringLiteral("wayland-egl");

    connect(this, &GRenderWindow::FirstFrameDisplayed, parent, &MainWindow::OnLoadComplete,
            Qt::QueuedConnection);
    connect(this, &GRenderWindow::ExecuteProgramSignal, parent, &MainWindow::OnExecuteProgram,
            Qt::QueuedConnection);
    connect(this, &GRenderWindow::ExitSignal, parent, &MainWindow::OnExit, Qt::QueuedConnection);
    connect(this, &GRenderWindow::TasPlaybackStateChanged, parent, &MainWindow::OnTasStateChanged);

    mouse_constrain_timer.setInterval(default_mouse_constrain_timeout);
    connect(&mouse_constrain_timer, &QTimer::timeout, this, &GRenderWindow::ConstrainMouse);
}

void GRenderWindow::ExecuteProgram(std::size_t program_index) {
    emit ExecuteProgramSignal(program_index);
}

void GRenderWindow::Exit() {
    emit ExitSignal();
}

GRenderWindow::~GRenderWindow() {
    ReleaseMouseCapture();
    if (screenshot_worker) {
        screenshot_worker->WaitForRequests();
        screenshot_worker.reset();
    }
    input_subsystem->Shutdown();
}

void GRenderWindow::OnFrameDisplayed() {
    const InputCommon::TasInput::TasState new_tas_state =
        std::get<0>(input_subsystem->GetTas()->GetStatus());

    if (!first_frame) {
        last_tas_state = new_tas_state;
        first_frame = true;
        emit FirstFrameDisplayed();
    }
    if (new_tas_state != last_tas_state) {
        last_tas_state = new_tas_state;
        emit TasPlaybackStateChanged();
    }
}

bool GRenderWindow::IsShown() const {
    return !isMinimized();
}

// On Qt 5.0+, this correctly gets the size of the framebuffer (pixels).
//
// Older versions get the window size (density independent pixels),
// and hence, do not support DPI scaling ("retina" displays).
// The result will be a viewport that is smaller than the extent of the window.
void GRenderWindow::OnFramebufferSizeChanged() {
    // Screen changes potentially incur a change in screen DPI, hence we should update the
    // framebuffer size
    const qreal pixel_ratio = windowPixelRatio();
    const u32 width = static_cast<u32>((std::max)(std::round(this->width() * pixel_ratio), qreal{1.0}));
    const u32 height = static_cast<u32>((std::max)(std::round(this->height() * pixel_ratio), qreal{1.0}));
    UpdateCurrentFramebufferLayout(width, height);
    if (QScreen* active_screen = screen() ? screen() : QGuiApplication::primaryScreen();
        active_screen != nullptr && active_screen->refreshRate() >= 30.0) {
        Service::VI::Conductor::SetActiveRefreshRateHz(static_cast<f32>(active_screen->refreshRate()));
    }
    if (QtCommon::system && QtCommon::system->IsPoweredOn()) {
        QtCommon::system->GPU().RefreshPresent();
    }
}

void GRenderWindow::BackupGeometry() {
    geometry = QWidget::saveGeometry();
}

void GRenderWindow::RestoreGeometry() {
    // We don't want to back up the geometry here (obviously)
    QWidget::restoreGeometry(geometry);
}

void GRenderWindow::restoreGeometry(const QByteArray& geometry_) {
    // Make sure users of this class don't need to deal with backing up the geometry themselves
    QWidget::restoreGeometry(geometry_);
    BackupGeometry();
}

QByteArray GRenderWindow::saveGeometry() {
    // If we are a top-level widget, store the current geometry
    // otherwise, store the last backup
    if (parent() == nullptr) {
        return QWidget::saveGeometry();
    }
    return geometry;
}

qreal GRenderWindow::windowPixelRatio() const {
    return devicePixelRatioF();
}

std::pair<u32, u32> GRenderWindow::ScaleTouch(const QPointF& pos) const {
    const qreal pixel_ratio = windowPixelRatio();
    return {static_cast<u32>((std::max)(std::round(pos.x() * pixel_ratio), qreal{0.0})),
            static_cast<u32>((std::max)(std::round(pos.y() * pixel_ratio), qreal{0.0}))};
}

void GRenderWindow::closeEvent(QCloseEvent* event) {
    emit Closed();
    QWidget::closeEvent(event);
}

void GRenderWindow::leaveEvent(QEvent* event) {
    if (mouse_captured && IsPanningModeActive() && !IsHidMouseModeActive() &&
        !IsRawInputActive() && isActiveWindow() && !QApplication::activePopupWidget() &&
        !QApplication::activeModalWidget()) {
        const QRect global_rect(mapToGlobal(QPoint(0, 0)), size());
        const QPoint position = QCursor::pos();

        const int x = qBound(global_rect.left(), position.x(), global_rect.right());
        const int y = qBound(global_rect.top(), position.y(), global_rect.bottom());
        // Only start the timer if the mouse has left the window bound.
        // The leave event is also triggered when the window loses focus.
        if (x != position.x() || y != position.y()) {
            mouse_constrain_timer.start();
        }
        event->accept();
    }
    if (Settings::values.depth_3d_mode.GetValue() == Settings::Depth3DMode::GyroParallax) {
        Settings::values.depth_3d_tilt_x.store(0.0f, std::memory_order_relaxed);
        Settings::values.depth_3d_tilt_y.store(0.0f, std::memory_order_relaxed);
    }
}

int GRenderWindow::QtKeyToSwitchKey(Qt::Key qt_key) {
    return QtKeyToSwitchKey(qt_key, Qt::NoModifier);
}

int GRenderWindow::QtKeyToSwitchKey(Qt::Key qt_key, Qt::KeyboardModifiers qt_modifiers) {
    if ((qt_modifiers & Qt::KeypadModifier) != 0) {
        switch (qt_key) {
        case Qt::Key_0:
        case Qt::Key_Insert:
            return Settings::NativeKeyboard::KP0;
        case Qt::Key_1:
        case Qt::Key_End:
            return Settings::NativeKeyboard::KP1;
        case Qt::Key_2:
        case Qt::Key_Down:
            return Settings::NativeKeyboard::KP2;
        case Qt::Key_3:
        case Qt::Key_PageDown:
            return Settings::NativeKeyboard::KP3;
        case Qt::Key_4:
        case Qt::Key_Left:
            return Settings::NativeKeyboard::KP4;
        case Qt::Key_5:
        case Qt::Key_Clear:
            return Settings::NativeKeyboard::KP5;
        case Qt::Key_6:
        case Qt::Key_Right:
            return Settings::NativeKeyboard::KP6;
        case Qt::Key_7:
        case Qt::Key_Home:
            return Settings::NativeKeyboard::KP7;
        case Qt::Key_8:
        case Qt::Key_Up:
            return Settings::NativeKeyboard::KP8;
        case Qt::Key_9:
        case Qt::Key_PageUp:
            return Settings::NativeKeyboard::KP9;
        case Qt::Key_Slash:
            return Settings::NativeKeyboard::KPSlash;
        case Qt::Key_Asterisk:
            return Settings::NativeKeyboard::KPAsterisk;
        case Qt::Key_Minus:
            return Settings::NativeKeyboard::KPMinus;
        case Qt::Key_Plus:
            return Settings::NativeKeyboard::KPPlus;
        case Qt::Key_Enter:
        case Qt::Key_Return:
            return Settings::NativeKeyboard::KPEnter;
        case Qt::Key_Period:
        case Qt::Key_Delete:
            return Settings::NativeKeyboard::KPDot;
        case Qt::Key_Comma:
            return Settings::NativeKeyboard::KPComma;
        case Qt::Key_Equal:
            return Settings::NativeKeyboard::KPEqual;
        default:
            break;
        }
    }
    static constexpr auto key_map = std::to_array<std::pair<Qt::Key, Settings::NativeKeyboard::Keys>>({
        {Qt::Key_A, Settings::NativeKeyboard::A},
        {Qt::Key_B, Settings::NativeKeyboard::B},
        {Qt::Key_C, Settings::NativeKeyboard::C},
        {Qt::Key_D, Settings::NativeKeyboard::D},
        {Qt::Key_E, Settings::NativeKeyboard::E},
        {Qt::Key_F, Settings::NativeKeyboard::F},
        {Qt::Key_G, Settings::NativeKeyboard::G},
        {Qt::Key_H, Settings::NativeKeyboard::H},
        {Qt::Key_I, Settings::NativeKeyboard::I},
        {Qt::Key_J, Settings::NativeKeyboard::J},
        {Qt::Key_K, Settings::NativeKeyboard::K},
        {Qt::Key_L, Settings::NativeKeyboard::L},
        {Qt::Key_M, Settings::NativeKeyboard::M},
        {Qt::Key_N, Settings::NativeKeyboard::N},
        {Qt::Key_O, Settings::NativeKeyboard::O},
        {Qt::Key_P, Settings::NativeKeyboard::P},
        {Qt::Key_Q, Settings::NativeKeyboard::Q},
        {Qt::Key_R, Settings::NativeKeyboard::R},
        {Qt::Key_S, Settings::NativeKeyboard::S},
        {Qt::Key_T, Settings::NativeKeyboard::T},
        {Qt::Key_U, Settings::NativeKeyboard::U},
        {Qt::Key_V, Settings::NativeKeyboard::V},
        {Qt::Key_W, Settings::NativeKeyboard::W},
        {Qt::Key_X, Settings::NativeKeyboard::X},
        {Qt::Key_Y, Settings::NativeKeyboard::Y},
        {Qt::Key_Z, Settings::NativeKeyboard::Z},
        {Qt::Key_1, Settings::NativeKeyboard::N1},
        {Qt::Key_2, Settings::NativeKeyboard::N2},
        {Qt::Key_3, Settings::NativeKeyboard::N3},
        {Qt::Key_4, Settings::NativeKeyboard::N4},
        {Qt::Key_5, Settings::NativeKeyboard::N5},
        {Qt::Key_6, Settings::NativeKeyboard::N6},
        {Qt::Key_7, Settings::NativeKeyboard::N7},
        {Qt::Key_8, Settings::NativeKeyboard::N8},
        {Qt::Key_9, Settings::NativeKeyboard::N9},
        {Qt::Key_0, Settings::NativeKeyboard::N0},
        {Qt::Key_Return, Settings::NativeKeyboard::Return},
        {Qt::Key_Enter, Settings::NativeKeyboard::KPEnter},
        {Qt::Key_Escape, Settings::NativeKeyboard::Escape},
        {Qt::Key_Backspace, Settings::NativeKeyboard::Backspace},
        {Qt::Key_Tab, Settings::NativeKeyboard::Tab},
        {Qt::Key_Space, Settings::NativeKeyboard::Space},
        {Qt::Key_Minus, Settings::NativeKeyboard::Minus},
        {Qt::Key_Equal, Settings::NativeKeyboard::Plus},
        {Qt::Key_Plus, Settings::NativeKeyboard::Plus},
        {Qt::Key_questiondown, Settings::NativeKeyboard::Plus},
        {Qt::Key_BracketLeft, Settings::NativeKeyboard::OpenBracket},
        {Qt::Key_BraceLeft, Settings::NativeKeyboard::OpenBracket},
        {Qt::Key_BracketRight, Settings::NativeKeyboard::CloseBracket},
        {Qt::Key_BraceRight, Settings::NativeKeyboard::CloseBracket},
        {Qt::Key_Backslash, Settings::NativeKeyboard::Pipe},
        {Qt::Key_Bar, Settings::NativeKeyboard::Pipe},
        {Qt::Key_QuoteLeft, Settings::NativeKeyboard::Backquote},
        {Qt::Key_AsciiTilde, Settings::NativeKeyboard::Tilde},
        {Qt::Key_Dead_Tilde, Settings::NativeKeyboard::Tilde},
        {Qt::Key_Ntilde, Settings::NativeKeyboard::Semicolon},
        {Qt::Key_Semicolon, Settings::NativeKeyboard::Semicolon},
        {Qt::Key_Apostrophe, Settings::NativeKeyboard::Quote},
        {Qt::Key_Dead_Grave, Settings::NativeKeyboard::Backquote},
        {Qt::Key_Comma, Settings::NativeKeyboard::Comma},
        {Qt::Key_Period, Settings::NativeKeyboard::Period},
        {Qt::Key_Slash, Settings::NativeKeyboard::Slash},
        {Qt::Key_Less, Settings::NativeKeyboard::Key102},
        {Qt::Key_CapsLock, Settings::NativeKeyboard::CapsLockKey},
        {Qt::Key_F1, Settings::NativeKeyboard::F1},
        {Qt::Key_F2, Settings::NativeKeyboard::F2},
        {Qt::Key_F3, Settings::NativeKeyboard::F3},
        {Qt::Key_F4, Settings::NativeKeyboard::F4},
        {Qt::Key_F5, Settings::NativeKeyboard::F5},
        {Qt::Key_F6, Settings::NativeKeyboard::F6},
        {Qt::Key_F7, Settings::NativeKeyboard::F7},
        {Qt::Key_F8, Settings::NativeKeyboard::F8},
        {Qt::Key_F9, Settings::NativeKeyboard::F9},
        {Qt::Key_F10, Settings::NativeKeyboard::F10},
        {Qt::Key_F11, Settings::NativeKeyboard::F11},
        {Qt::Key_F12, Settings::NativeKeyboard::F12},
        {Qt::Key_Print, Settings::NativeKeyboard::PrintScreen},
        {Qt::Key_ScrollLock, Settings::NativeKeyboard::ScrollLockKey},
        {Qt::Key_Pause, Settings::NativeKeyboard::Pause},
        {Qt::Key_Insert, Settings::NativeKeyboard::Insert},
        {Qt::Key_Home, Settings::NativeKeyboard::Home},
        {Qt::Key_PageUp, Settings::NativeKeyboard::PageUp},
        {Qt::Key_Delete, Settings::NativeKeyboard::Delete},
        {Qt::Key_End, Settings::NativeKeyboard::End},
        {Qt::Key_PageDown, Settings::NativeKeyboard::PageDown},
        {Qt::Key_Right, Settings::NativeKeyboard::Right},
        {Qt::Key_Left, Settings::NativeKeyboard::Left},
        {Qt::Key_Down, Settings::NativeKeyboard::Down},
        {Qt::Key_Up, Settings::NativeKeyboard::Up},
        {Qt::Key_NumLock, Settings::NativeKeyboard::NumLockKey},
        // Numpad keys are missing here
        {Qt::Key_F13, Settings::NativeKeyboard::F13},
        {Qt::Key_F14, Settings::NativeKeyboard::F14},
        {Qt::Key_F15, Settings::NativeKeyboard::F15},
        {Qt::Key_F16, Settings::NativeKeyboard::F16},
        {Qt::Key_F17, Settings::NativeKeyboard::F17},
        {Qt::Key_F18, Settings::NativeKeyboard::F18},
        {Qt::Key_F19, Settings::NativeKeyboard::F19},
        {Qt::Key_F20, Settings::NativeKeyboard::F20},
        {Qt::Key_F21, Settings::NativeKeyboard::F21},
        {Qt::Key_F22, Settings::NativeKeyboard::F22},
        {Qt::Key_F23, Settings::NativeKeyboard::F23},
        {Qt::Key_F24, Settings::NativeKeyboard::F24},
        // {Qt::..., Settings::NativeKeyboard::KPComma},
        // {Qt::..., Settings::NativeKeyboard::Ro},
        {Qt::Key_Hiragana_Katakana, Settings::NativeKeyboard::KatakanaHiragana},
        {Qt::Key_yen, Settings::NativeKeyboard::Yen},
        {Qt::Key_Henkan, Settings::NativeKeyboard::Henkan},
        {Qt::Key_Muhenkan, Settings::NativeKeyboard::Muhenkan},
        // {Qt::..., Settings::NativeKeyboard::NumPadCommaPc98},
        {Qt::Key_Hangul, Settings::NativeKeyboard::HangulEnglish},
        {Qt::Key_Hangul_Hanja, Settings::NativeKeyboard::Hanja},
        {Qt::Key_Katakana, Settings::NativeKeyboard::KatakanaKey},
        {Qt::Key_Hiragana, Settings::NativeKeyboard::HiraganaKey},
        {Qt::Key_Zenkaku_Hankaku, Settings::NativeKeyboard::ZenkakuHankaku},
        // Modifier keys are handled by the modifier property
    });
    for (const auto& [qkey, nkey] : key_map) {
        if (qt_key == qkey) {
            return nkey;
        }
    }

    return Settings::NativeKeyboard::None;
}

int GRenderWindow::QtModifierToSwitchModifier(Qt::KeyboardModifiers qt_modifiers) {
    int modifier = 0;

    if ((qt_modifiers & Qt::KeyboardModifier::ShiftModifier) != 0) {
        modifier |= 1 << Settings::NativeKeyboard::LeftShift;
    }
    if ((qt_modifiers & Qt::KeyboardModifier::ControlModifier) != 0) {
        modifier |= 1 << Settings::NativeKeyboard::LeftControl;
    }
    if ((qt_modifiers & Qt::KeyboardModifier::AltModifier) != 0) {
        modifier |= 1 << Settings::NativeKeyboard::LeftAlt;
    }
    if ((qt_modifiers & Qt::KeyboardModifier::MetaModifier) != 0) {
        modifier |= 1 << Settings::NativeKeyboard::LeftMeta;
    }

    // TODO: These keys can't be obtained with Qt::KeyboardModifier
    // (RightShift, RightControl, RightAlt, RightMeta, CapsLock, NumLock, ScrollLock,
    // Katakana, Hiragana require platform-specific nativeModifiers() handling).
    return modifier;
}

void GRenderWindow::keyPressEvent(QKeyEvent* event) {
    /**
     * This feature can be enhanced with the following functions, but they do not provide
     * cross-platform behavior.
     *
     * event->nativeVirtualKey() can distinguish between keys on the numpad.
     * event->nativeModifiers() can distinguish between left and right keys and numlock,
     * capslock, scroll lock.
     */
    if (!event->isAutoRepeat() && event->key() == Qt::Key_Escape && mouse_captured) {
        user_released_capture = true;
        if (main_window) {
            main_window->SetMouseCaptureState(false, true);
        } else {
            ReleaseMouseCapture();
        }
        event->accept();
        return;
    }
    if (!event->isAutoRepeat()) {
        const int canonical_key = StormInput::ResolveCanonicalPhysicalQtKey(event);
        const quint32 scancode = event->nativeScanCode();
        if (scancode != 0) {
            active_physical_keys[scancode] = canonical_key;
        }
        const auto modifier = QtModifierToSwitchModifier(event->modifiers());
        const auto key = QtKeyToSwitchKey(static_cast<Qt::Key>(canonical_key), event->modifiers());
        input_subsystem->GetKeyboard()->SetKeyboardModifiers(modifier);
        input_subsystem->GetKeyboard()->PressKeyboardKey(key);
        // This is used for gamepads that can have any key mapped
        input_subsystem->GetKeyboard()->PressKey(canonical_key);
    }
}

void GRenderWindow::keyReleaseEvent(QKeyEvent* event) {
    /**
     * This feature can be enhanced with the following functions, but they do not provide
     * cross-platform behavior.
     *
     * event->nativeVirtualKey() can distinguish between keys on the numpad.
     * event->nativeModifiers() can distinguish between left and right buttons and numlock,
     * capslock, scroll lock.
     */
    if (!event->isAutoRepeat()) {
        int canonical_key = Qt::Key_unknown;
        const quint32 scancode = event->nativeScanCode();
        if (scancode != 0) {
            if (const auto it = active_physical_keys.find(scancode);
                it != active_physical_keys.end()) {
                canonical_key = it->second;
                active_physical_keys.erase(it);
            }
        }
        if (canonical_key == Qt::Key_unknown) {
            canonical_key = StormInput::ResolveCanonicalPhysicalQtKey(event);
        }
        const auto modifier = QtModifierToSwitchModifier(event->modifiers());
        const auto key = QtKeyToSwitchKey(static_cast<Qt::Key>(canonical_key), event->modifiers());
        input_subsystem->GetKeyboard()->SetKeyboardModifiers(modifier);
        input_subsystem->GetKeyboard()->ReleaseKeyboardKey(key);
        // This is used for gamepads that can have any key mapped
        input_subsystem->GetKeyboard()->ReleaseKey(canonical_key);
    }
}

InputCommon::MouseButton GRenderWindow::QtButtonToMouseButton(Qt::MouseButton button) {
    switch (button) {
    case Qt::LeftButton:
        return InputCommon::MouseButton::Left;
    case Qt::RightButton:
        return InputCommon::MouseButton::Right;
    case Qt::MiddleButton:
        return InputCommon::MouseButton::Wheel;
    case Qt::BackButton:
        return InputCommon::MouseButton::Backward;
    case Qt::ForwardButton:
        return InputCommon::MouseButton::Forward;
    case Qt::TaskButton:
        return InputCommon::MouseButton::Task;
    default:
        return InputCommon::MouseButton::Extra;
    }
}

void GRenderWindow::mousePressEvent(QMouseEvent* event) {
    // Touch input is handled in TouchBeginEvent
    if (event->source() == Qt::MouseEventSynthesizedBySystem) {
        return;
    }
    if (!mouse_captured && Settings::IsAnyMouseModeActive() && main_window && isActiveWindow() &&
        !QApplication::activePopupWidget() && !QApplication::activeModalWidget() &&
        QtCommon::emu_thread != nullptr && QtCommon::emu_thread->IsRunning()) {
        const bool pan_only = IsPanningModeActive() && !IsHidMouseModeActive() &&
                              !IsTouchVirtualCursorActive();
        main_window->SetMouseCaptureState(true, true);
        if (pan_only) {
            event->accept();
            return;
        }
    }

    // Keep event->position() in DIP for mouse/panning math; only ScaleTouch converts to physical pixels.
    const QPointF dip_pos = event->position();
    const int dip_x = static_cast<int>(std::round(dip_pos.x()));
    const int dip_y = static_cast<int>(std::round(dip_pos.y()));
    const auto [x, y] = ScaleTouch(dip_pos);
    const auto [touch_x, touch_y] = MapToTouchScreen(x, y);
    const auto button = QtButtonToMouseButton(event->button());

    if (IsTouchVirtualCursorActive()) {
        input_subsystem->GetMouse()->PressTouchButton(touch_x, touch_y, button);
        if (event->button() == Qt::LeftButton) {
            input_subsystem->GetTouchScreen()->TouchPressed(touch_x, touch_y, 0);
        }
    } else if (IsHidMouseModeActive()) {
        // Strictly isolated HID mouse channel: never trigger panning PressButton or touch.
        input_subsystem->GetMouse()->PressMouseButton(button);
    } else if (IsPanningModeActive()) {
        // Strictly isolated panning channel: only send buttons while mouse is captured.
        if (mouse_captured) {
            input_subsystem->GetMouse()->PressButton(dip_x, dip_y, button);
        }
    } else if (Settings::values.touchscreen.enabled) {
        // When all mouse modes are OFF, never write Mouse::PressButton stick/button axes.
        input_subsystem->GetMouse()->PressTouchButton(touch_x, touch_y, button);
    }
    input_subsystem->GetMouse()->NotifyChanged();

    emit MouseActivity();
}

void GRenderWindow::HandlePointerMove(const QPointF& dip_pos, Qt::MouseButtons buttons) {
    const auto [x, y] = ScaleTouch(dip_pos);
    const auto [touch_x, touch_y] = MapToTouchScreen(x, y);

    if (IsTouchVirtualCursorActive()) {
        input_subsystem->GetMouse()->TouchMove(touch_x, touch_y);
        if ((buttons & Qt::LeftButton) != 0) {
            input_subsystem->GetTouchScreen()->TouchMoved(touch_x, touch_y, 0);
        }
        input_subsystem->GetMouse()->NotifyChanged();
    } else if (IsHidMouseModeActive()) {
        // Strictly isolated HID mouse channel: never call TouchMove (prevents passthrough touch conflict).
        input_subsystem->GetMouse()->MouseMove(touch_x, touch_y);
        input_subsystem->GetMouse()->NotifyChanged();

        if (Settings::values.mouse_panning.GetValue() && mouse_captured && isActiveWindow() &&
            !QApplication::activePopupWidget() && !QApplication::activeModalWidget()) {
            const auto [clamped_mouse_x, clamped_mouse_y] = ClipToTouchScreen(x, y);
            const qreal dpr = windowPixelRatio();
            const int target_dip_x = static_cast<int>(std::round(static_cast<qreal>(clamped_mouse_x) / dpr));
            const int target_dip_y = static_cast<int>(std::round(static_cast<qreal>(clamped_mouse_y) / dpr));
            if (std::abs(dip_pos.x() - target_dip_x) > 1.0 ||
                std::abs(dip_pos.y() - target_dip_y) > 1.0) {
                QCursor::setPos(mapToGlobal(QPoint{target_dip_x, target_dip_y}));
            }
        }
    } else if (IsPanningModeActive()) {
        if (!IsRawInputActive()) {
            const int center_x = width() / 2;
            const int center_y = height() / 2;
            const int pos_x = static_cast<int>(std::round(dip_pos.x()));
            const int pos_y = static_cast<int>(std::round(dip_pos.y()));
            if (pos_x == center_x && pos_y == center_y) {
                return;
            }
            input_subsystem->GetMouse()->Move(pos_x, pos_y, center_x, center_y);
            input_subsystem->GetMouse()->NotifyChanged();
            if (mouse_captured && isActiveWindow() && !QApplication::activePopupWidget() &&
                !QApplication::activeModalWidget()) {
                QCursor::setPos(mapToGlobal(QPoint{center_x, center_y}));
            }
        }
    } else if (Settings::values.touchscreen.enabled) {
        // When all mouse modes are OFF, never call Mouse::Move (prevents stray stick/motion axes).
        input_subsystem->GetMouse()->TouchMove(touch_x, touch_y);
        input_subsystem->GetMouse()->NotifyChanged();
    }

    if (Settings::values.depth_3d_mode.GetValue() == Settings::Depth3DMode::GyroParallax &&
        !IsPanningModeActive() && (buttons == Qt::NoButton)) {
        const auto now_ms = static_cast<u64>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
        const u64 last_imu_ms = Settings::values.depth_3d_last_input_ms.load(std::memory_order_relaxed);
        if (now_ms > last_imu_ms + 300ULL && width() > 0 && height() > 0) {
            const f32 nx = std::clamp((static_cast<f32>(dip_pos.x()) / static_cast<f32>(width())) * 2.0f - 1.0f, -1.0f, 1.0f);
            const f32 ny = std::clamp((static_cast<f32>(dip_pos.y()) / static_cast<f32>(height())) * 2.0f - 1.0f, -1.0f, 1.0f);
            const f32 prev_x = Settings::values.depth_3d_tilt_x.load(std::memory_order_relaxed);
            const f32 prev_y = Settings::values.depth_3d_tilt_y.load(std::memory_order_relaxed);
            Settings::values.depth_3d_tilt_x.store(prev_x * 0.72f + (nx * 0.85f) * 0.28f, std::memory_order_relaxed);
            Settings::values.depth_3d_tilt_y.store(prev_y * 0.72f + (ny * 0.85f) * 0.28f, std::memory_order_relaxed);
        }
    }

    mouse_constrain_timer.stop();
    emit MouseActivity();
}

void GRenderWindow::HandlePointerHover(const QPointF& dip_pos) {
    HandlePointerMove(dip_pos, Qt::NoButton);
}

void GRenderWindow::mouseMoveEvent(QMouseEvent* event) {
    // Touch input is handled in TouchUpdateEvent
    if (event->source() == Qt::MouseEventSynthesizedBySystem) {
        return;
    }
    HandlePointerMove(event->position(), event->buttons());
}

void GRenderWindow::mouseReleaseEvent(QMouseEvent* event) {
    // Touch input is handled in TouchEndEvent
    if (event->source() == Qt::MouseEventSynthesizedBySystem) {
        return;
    }
    const auto button = QtButtonToMouseButton(event->button());
    if (IsTouchVirtualCursorActive()) {
        input_subsystem->GetMouse()->ReleaseTouchButton(button);
        if (event->button() == Qt::LeftButton) {
            input_subsystem->GetTouchScreen()->TouchReleased(0);
        }
    } else if (IsHidMouseModeActive()) {
        input_subsystem->GetMouse()->ReleaseMouseButton(button);
    } else {
        input_subsystem->GetMouse()->ReleaseButton(button);
    }
    input_subsystem->GetMouse()->NotifyChanged();
}

void GRenderWindow::ConstrainMouse() {
    if (!mouse_captured || QtCommon::emu_thread == nullptr || !IsPanningModeActive() ||
        IsHidMouseModeActive() || IsRawInputActive() || !isActiveWindow() ||
        QApplication::activePopupWidget() != nullptr ||
        QApplication::activeModalWidget() != nullptr) {
        mouse_constrain_timer.stop();
        return;
    }

    const int center_x = width() / 2;
    const int center_y = height() / 2;
    QCursor::setPos(mapToGlobal(QPoint{center_x, center_y}));
}

void GRenderWindow::wheelEvent(QWheelEvent* event) {
    const int x = event->angleDelta().x();
    const int y = event->angleDelta().y();
    input_subsystem->GetMouse()->MouseWheelChange(x, y);
    input_subsystem->GetMouse()->NotifyChanged();
}

void GRenderWindow::TouchBeginEvent(const QTouchEvent* event) {
    QList<QTouchEvent::TouchPoint> touch_points = event->points();
    for (const auto& touch_point : touch_points) {
        const auto [x, y] = ScaleTouch(touch_point.position());
        const auto [touch_x, touch_y] = MapToTouchScreen(x, y);
        input_subsystem->GetTouchScreen()->TouchPressed(touch_x, touch_y, touch_point.id());
    }
}

void GRenderWindow::TouchUpdateEvent(const QTouchEvent* event) {
    QList<QTouchEvent::TouchPoint> touch_points = event->points();
    input_subsystem->GetTouchScreen()->ClearActiveFlag();
    for (const auto& touch_point : touch_points) {
        const auto [x, y] = ScaleTouch(touch_point.position());
        const auto [touch_x, touch_y] = MapToTouchScreen(x, y);
        input_subsystem->GetTouchScreen()->TouchMoved(touch_x, touch_y, touch_point.id());
    }
    input_subsystem->GetTouchScreen()->ReleaseInactiveTouch();
}

void GRenderWindow::TouchEndEvent() {
    input_subsystem->GetTouchScreen()->ReleaseAllTouch();
}

void GRenderWindow::InitializeCamera() {
#if YUZU_USE_QT_MULTIMEDIA
    constexpr auto camera_update_ms = std::chrono::milliseconds{50}; // (50ms, 20Hz)
    if (!Settings::values.enable_ir_sensor) {
        return;
    }

    bool camera_found = false;
    std::string current_device = Settings::values.ir_sensor_device.GetValue();
#ifdef _WIN32
    std::replace(current_device.begin(), current_device.end(), '|', '\\');
#endif
    const QList<QCameraDevice> cameras = QMediaDevices::videoInputs();
    for (const QCameraDevice& cameraDevice : cameras) {
        if (current_device == cameraDevice.id().toStdString() || current_device == "auto") {
            if (cameraDevice.videoFormats().isEmpty()) {
                LOG_ERROR(Frontend, "Camera doesn't provide any video formats.");
                continue;
            }
            camera = std::make_unique<QCamera>(cameraDevice);
            camera_found = true;
            break;
        }
    }

    if (!camera_found) {
        return;
    }

    capture_session = std::make_unique<QMediaCaptureSession>();
    camera_capture = std::make_unique<QImageCapture>();
    capture_session->setCamera(camera.get());
    capture_session->setImageCapture(camera_capture.get());

    const auto camera_width = input_subsystem->GetCamera()->getImageWidth();
    const auto camera_height = input_subsystem->GetCamera()->getImageHeight();
    camera_data.resize(camera_width * camera_height);
    connect(camera_capture.get(), &QImageCapture::imageCaptured, this,
            &GRenderWindow::OnCameraCapture);
    camera->start();

    pending_camera_snapshots = 0;
    is_virtual_camera = false;

    camera_timer = std::make_unique<QTimer>();
    connect(camera_timer.get(), &QTimer::timeout, [this] { RequestCameraCapture(); });
    // This timer should be dependent of camera resolution 5ms for every 100 pixels
    camera_timer->start(camera_update_ms);
#endif
}

void GRenderWindow::FinalizeCamera() {
#if YUZU_USE_QT_MULTIMEDIA
    if (camera_timer) {
        camera_timer->stop();
    }
    if (camera) {
        camera->stop();
    }
    camera_initialized = false;
#endif
}

void GRenderWindow::RequestCameraCapture() {
#if YUZU_USE_QT_MULTIMEDIA
    if (!Settings::values.enable_ir_sensor) {
        return;
    }

    if (!camera_initialized) {
        InitializeCamera();
        camera_initialized = true;
    }

    // If camera or capture objects are not available, skip
    if (!camera || !camera_capture) {
        return;
    }

    // If the camera doesn't capture, test for virtual cameras
    if (pending_camera_snapshots > 5) {
        is_virtual_camera = true;
    }
    // Virtual cameras like obs need to reset the camera every capture
    if (is_virtual_camera) {
        camera->stop();
        camera->start();
    }

    pending_camera_snapshots++;
    camera_capture->capture();
#endif
}

void GRenderWindow::OnCameraCapture(int requestId, const QImage& img) {
#if YUZU_USE_QT_MULTIMEDIA
    // TODO: Capture directly in the format and resolution needed
    const auto camera_width = input_subsystem->GetCamera()->getImageWidth();
    const auto camera_height = input_subsystem->GetCamera()->getImageHeight();
    const auto converted =
        img.scaled(static_cast<int>(camera_width), static_cast<int>(camera_height),
                   Qt::AspectRatioMode::IgnoreAspectRatio,
                   Qt::TransformationMode::SmoothTransformation)
            .mirrored(false, true);
    if (camera_data.size() != camera_width * camera_height) {
        camera_data.resize(camera_width * camera_height);
    }
    std::memcpy(camera_data.data(), converted.bits(), camera_width * camera_height * sizeof(u32));
    input_subsystem->GetCamera()->SetCameraData(camera_width, camera_height, camera_data);
    pending_camera_snapshots = 0;
#endif
}

bool GRenderWindow::event(QEvent* event) {
    if (event->type() == QEvent::TouchBegin) {
        TouchBeginEvent(static_cast<QTouchEvent*>(event));
        return true;
    } else if (event->type() == QEvent::TouchUpdate) {
        TouchUpdateEvent(static_cast<QTouchEvent*>(event));
        return true;
    } else if (event->type() == QEvent::TouchEnd || event->type() == QEvent::TouchCancel) {
        TouchEndEvent();
        return true;
    } else if (event->type() == QEvent::ShortcutOverride) {
        auto* key_event = static_cast<QKeyEvent*>(event);
        if (key_event->key() == Qt::Key_Escape && mouse_captured) {
            event->accept();
            return true;
        }
    } else if (event->type() == QEvent::WindowDeactivate ||
               event->type() == QEvent::WindowBlocked || event->type() == QEvent::Hide) {
        if (mouse_captured) {
            if (main_window) {
                main_window->SetMouseCaptureState(false, false);
            } else {
                ReleaseMouseCapture();
            }
        } else {
            UpdateClipCursor(false);
            SetCursorHidden(false);
        }
    }

    return QWidget::event(event);
}

void GRenderWindow::focusOutEvent(QFocusEvent* event) {
    QWidget::focusOutEvent(event);
    if (mouse_captured) {
        if (main_window) {
            main_window->SetMouseCaptureState(false, false);
        } else {
            ReleaseMouseCapture();
        }
    } else {
        UpdateClipCursor(false);
        SetRawInputEnabled(false);
        SetCursorHidden(false);
    }
    active_physical_keys.clear();
    input_subsystem->GetKeyboard()->ReleaseAllKeys();
    input_subsystem->GetTouchScreen()->ReleaseAllTouch();
    input_subsystem->GetMouse()->ReleaseAllButtons();
    input_subsystem->GetMouse()->ResetAllAxes();
    input_subsystem->GetMouse()->NotifyChanged();
}

void GRenderWindow::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (child_widget) {
        child_widget->setGeometry(0, 0, this->width(), this->height());
    }
    if (mouse_captured && clip_cursor_active) {
        UpdateClipCursor(true);
    }
    OnFramebufferSizeChanged();
}

std::unique_ptr<Core::Frontend::GraphicsContext> GRenderWindow::CreateSharedContext() const {
#ifdef HAS_OPENGL
    if (Settings::values.renderer_backend.GetValue() == Settings::RendererBackend::OpenGL_GLSL ||
        Settings::values.renderer_backend.GetValue() == Settings::RendererBackend::OpenGL_GLASM ||
        Settings::values.renderer_backend.GetValue() == Settings::RendererBackend::OpenGL_SPIRV) {
        auto c = static_cast<OpenGLSharedContext*>(main_context.get());
        // Bind the shared contexts to the main surface in case the backend wants to take over
        // presentation
        return std::make_unique<OpenGLSharedContext>(c->GetShareContext(),
                                                     child_widget->windowHandle());
    }
#endif
    return std::make_unique<DummyContext>();
}

bool GRenderWindow::InitRenderTarget() {
    ReleaseRenderTarget();

    {
        // Create a dummy render widget so that Qt
        // places the render window at the correct position.
        const RenderWidget dummy_widget{this};
    }

    first_frame = false;

    switch (Settings::values.renderer_backend.GetValue()) {
    case Settings::RendererBackend::OpenGL_GLSL:
    case Settings::RendererBackend::OpenGL_GLASM:
    case Settings::RendererBackend::OpenGL_SPIRV:
        if (!InitializeOpenGL())
            return false;
        break;
    case Settings::RendererBackend::Vulkan:
        if (!InitializeVulkan())
            return false;
        break;
    case Settings::RendererBackend::Null:
        InitializeNull();
        break;
    }

    // Update the Window System information with the new render target
    window_info = QtCommon::GetWindowSystemInfo(child_widget->windowHandle());

    child_widget->resize(Layout::ScreenUndocked::Width, Layout::ScreenUndocked::Height);
    layout()->addWidget(child_widget);
    child_widget->setMouseTracking(Settings::IsAnyMouseModeActive() ||
                                   Settings::values.touchscreen.enabled);
    child_widget->setAttribute(Qt::WA_Hover, Settings::IsAnyMouseModeActive());
    child_widget->installEventFilter(this);
    if (cursor_hidden) {
        child_widget->setCursor(QCursor(Qt::BlankCursor));
    }
    // Reset minimum required size to avoid resizing issues on the main window after restarting.
    setMinimumSize(1, 1);

    resize(Layout::ScreenUndocked::Width, Layout::ScreenUndocked::Height);

    OnMinimalClientAreaChangeRequest(GetActiveConfig().min_client_area_size);
    OnFramebufferSizeChanged();
    BackupGeometry();

    if (Settings::values.renderer_backend.GetValue() == Settings::RendererBackend::OpenGL_GLSL ||
        Settings::values.renderer_backend.GetValue() == Settings::RendererBackend::OpenGL_GLASM ||
        Settings::values.renderer_backend.GetValue() == Settings::RendererBackend::OpenGL_SPIRV)
        return LoadOpenGL();
    return true;
}

void GRenderWindow::ReleaseRenderTarget() {
    UpdateClipCursor(false);
    SetRawInputEnabled(false);
    if (child_widget) {
        child_widget->removeEventFilter(this);
        layout()->removeWidget(child_widget);
        child_widget->deleteLater();
        child_widget = nullptr;
    }
    main_context.reset();
    first_frame = false;
}

void GRenderWindow::CaptureScreenshot(const QString& screenshot_path) {
    if (!QtCommon::system || !QtCommon::system->IsPoweredOn()) {
        return;
    }
    auto& renderer = QtCommon::system->Renderer();

    const bool is_savestate =
        screenshot_path.contains(QStringLiteral("savestates"), Qt::CaseInsensitive);

    if (renderer.IsScreenshotPending()) {
        if (is_savestate) {
            QtCommon::system->GPU().RefreshPresent();
        } else {
            LOG_WARNING(Render,
                        "A screenshot is already requested or in progress, ignoring the request");
            return;
        }
    }

    const Layout::FramebufferLayout layout{[is_savestate]() {
        if (is_savestate) {
            return Layout::DefaultFrameLayout(640, 360);
        }
        u32 height = UISettings::values.screenshot_height.GetValue();
        if (height == 0) {
            height = Settings::IsDockedMode() ? Layout::ScreenDocked::Height
                                              : Layout::ScreenUndocked::Height;
            const float up_f = std::max(1.0f, Settings::values.resolution_info.up_factor);
            height = static_cast<u32>(static_cast<float>(height) * up_f);
        }
        const u32 width =
            UISettings::CalculateWidth(height, Settings::values.aspect_ratio.GetValue());
        return Layout::DefaultFrameLayout(std::max(width, 640u), std::max(height, 360u));
    }()};

    struct ScreenshotSync {
        std::mutex mtx;
        std::condition_variable cv;
        bool done{false};
    };
    auto sync_state = std::make_shared<ScreenshotSync>();
    auto shared_img = std::make_shared<QImage>(QSize(layout.width, layout.height), QImage::Format_RGB32);
    screenshot_image = *shared_img;

    if (!is_savestate && !screenshot_worker) {
        screenshot_worker = std::shared_ptr<Common::ThreadWorker>(
            new Common::ThreadWorker(1, "ScreenshotWriter", {}, Common::ThreadPlacement::Background));
    }
    std::weak_ptr<Common::ThreadWorker> weak_worker = screenshot_worker;

    renderer.RequestScreenshot(
        shared_img->bits(),
        [shared_img, screenshot_path, is_savestate, sync_state, weak_worker](bool invert_y) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
            QImage img = shared_img->flipped(invert_y ? Qt::Vertical : (Qt::Orientations)0);
#else
            QImage img = shared_img->mirrored(false, invert_y);
#endif
            if (is_savestate) {
                const std::string std_screenshot_path = screenshot_path.toStdString();
                if (img.save(screenshot_path, "PNG")) {
                    LOG_INFO(Frontend, "Savestate preview saved to \"{}\"", std_screenshot_path);
                } else {
                    LOG_ERROR(Frontend, "Failed to save savestate preview to \"{}\"", std_screenshot_path);
                }
                {
                    std::scoped_lock lk{sync_state->mtx};
                    sync_state->done = true;
                }
                sync_state->cv.notify_all();
            } else if (auto worker = weak_worker.lock()) {
                // A-13: owned background worker instead of detached std::thread per screenshot.
                worker->QueueWork([img = std::move(img), screenshot_path]() {
                    const std::string std_screenshot_path = screenshot_path.toStdString();
                    if (img.save(screenshot_path)) {
                        LOG_INFO(Frontend, "Screenshot saved to \"{}\"", std_screenshot_path);
                    } else {
                        LOG_ERROR(Frontend, "Failed to save screenshot to \"{}\"", std_screenshot_path);
                    }
                });
            }
        },
        layout);

    if (is_savestate) {
        QtCommon::system->GPU().RefreshPresent();
        std::unique_lock lk{sync_state->mtx};
        sync_state->cv.wait_for(lk, std::chrono::milliseconds(250), [&] { return sync_state->done; });
    } else if (QtCommon::system->IsPaused()) {
        QtCommon::system->GPU().RefreshPresent();
    }
}

void GRenderWindow::CaptureFrame(std::function<void(const QImage&)> callback) {
    if (!QtCommon::system || !QtCommon::system->IsPoweredOn()) {
        if (callback) {
            callback(screenshot_image);
        }
        return;
    }
    auto& renderer = QtCommon::system->Renderer();
    if (renderer.IsScreenshotPending()) {
        if (callback) {
            callback(screenshot_image);
        }
        return;
    }

    const Layout::FramebufferLayout layout{[]() {
        u32 height = UISettings::values.screenshot_height.GetValue();
        if (height == 0) {
            height = Settings::IsDockedMode() ? Layout::ScreenDocked::Height
                                              : Layout::ScreenUndocked::Height;
            height *= Settings::values.resolution_info.up_factor;
        }
        const u32 width =
            UISettings::CalculateWidth(height, Settings::values.aspect_ratio.GetValue());
        return Layout::DefaultFrameLayout(width, height);
    }()};

    screenshot_image = QImage(QSize(layout.width, layout.height), QImage::Format_RGB32);
    renderer.RequestScreenshot(
        screenshot_image.bits(),
        [callback, this](bool invert_y) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
            QImage img = screenshot_image.flipped(invert_y ? Qt::Vertical : (Qt::Orientations)0);
#else
            QImage img = screenshot_image.mirrored(false, invert_y);
#endif
            screenshot_image = img;
            if (callback) {
                QMetaObject::invokeMethod(qApp, [callback, img]() {
                    callback(img);
                }, Qt::QueuedConnection);
            }
        },
        layout);
}

bool GRenderWindow::IsLoadingComplete() const {
    return first_frame;
}

void GRenderWindow::OnMinimalClientAreaChangeRequest(std::pair<u32, u32> minimal_size) {
    setMinimumSize(minimal_size.first, minimal_size.second);
}

bool GRenderWindow::InitializeOpenGL() {
#ifdef HAS_OPENGL
    if (!QOpenGLContext::supportsThreadedOpenGL()) {
        QMessageBox::warning(this, tr("OpenGL not available!"),
                             tr("OpenGL shared contexts are not supported."));
        return false;
    }

    // TODO: One of these flags might be interesting: WA_OpaquePaintEvent, WA_NoBackground,
    // WA_DontShowOnScreen, WA_DeleteOnClose
    auto child = new OpenGLRenderWidget(this);
    child_widget = child;
    child_widget->windowHandle()->create();
    auto context = std::make_shared<OpenGLSharedContext>(child->windowHandle());
    main_context = context;
    child->SetContext(
        std::make_unique<OpenGLSharedContext>(context->GetShareContext(), child->windowHandle()));

    return true;
#else
    QMessageBox::warning(this, tr("OpenGL not available!"),
                         tr("STORM SWITCH has not been compiled with OpenGL support."));
    return false;
#endif
}

bool GRenderWindow::InitializeVulkan() {
    auto child = new VulkanRenderWidget(this);
    child_widget = child;
    child_widget->windowHandle()->create();
    main_context = std::make_unique<DummyContext>();
    return true;
}

void GRenderWindow::InitializeNull() {
    child_widget = new NullRenderWidget(this);
    main_context = std::make_unique<DummyContext>();
}

bool GRenderWindow::LoadOpenGL() {
#ifdef HAS_OPENGL
    auto context = CreateSharedContext();
    auto scope = context->Acquire();
    if (!gladLoadGL()) {
        QtCommon::Frontend::Warning(
            tr("Error while initializing OpenGL!"),
            tr("Ваш ГПУ не поддерживает OpenGL, или у вас не установлены актуальные видеодрайверы."));
        return false;
    }
    // Display various warnings (but not fatal errors) for missing OpenGL extensions or lack of
    // OpenGL 4.6 support
    const QString renderer =
        QString::fromUtf8(reinterpret_cast<const char*>(glGetString(GL_RENDERER)));
    if (!GLAD_GL_VERSION_4_6) {
        QtCommon::Frontend::Warning(
            tr("Error while initializing OpenGL 4.6!"),
            tr("Ваш ГПУ не поддерживает OpenGL 4.6, или у вас не установлены "
            "актуальные видеодрайверы.<br><br>Рендерер GL:<br>%1")
                .arg(renderer));
        return false;
    }
    if (QStringList missing_ext = GetUnsupportedGLExtensions(); !missing_ext.empty()) {
        QtCommon::Frontend::Warning(
            tr("Error while initializing OpenGL!"),
            tr("Ваш ГПУ не поддерживает одно или несколько расширений OpenGL. Убедитесь, что "
               "у вас установлены актуальные видеодрайверы.<br><br>Рендерер GL:<br>%1<br><br>Неподдерживаемые "
               "расширения:<br>%2")
                .arg(renderer, missing_ext.join(QStringLiteral("<br>"))));
        // Non fatal
    }
    return true;
#else
    QtCommon::Frontend::Warning(
        tr("Error while initializing OpenGL!"),
        tr("This build doesn't have OpenGL support."));
    return false;
#endif
}

QStringList GRenderWindow::GetUnsupportedGLExtensions() const {
    QStringList missing_ext{};
#ifdef HAS_OPENGL
    // Extensions required to support some texture formats.
    if (!GLAD_GL_EXT_texture_compression_s3tc)
        missing_ext.append(QStringLiteral("EXT_texture_compression_s3tc"));
    if (!GLAD_GL_ARB_texture_compression_rgtc)
        missing_ext.append(QStringLiteral("ARB_texture_compression_rgtc"));
    if (!missing_ext.empty())
        LOG_ERROR(Frontend, "GPU does not support all required extensions");
    for (const QString& ext : missing_ext)
        LOG_ERROR(Frontend, "Unsupported GL extension: {}", ext.toStdString());
#endif
    return missing_ext;
}

void GRenderWindow::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);

    // windowHandle() is not initialized until the Window is shown, so we connect it here.
    connect(windowHandle(), &QWindow::screenChanged, this, &GRenderWindow::OnFramebufferSizeChanged,
            Qt::UniqueConnection);
}

void GRenderWindow::SetCursorHidden(bool hidden) {
    cursor_hidden = hidden;
    if (hidden) {
        const QCursor blank_cursor(Qt::BlankCursor);
        setCursor(blank_cursor);
        if (child_widget) {
            child_widget->setCursor(blank_cursor);
        }
    } else {
        unsetCursor();
        if (child_widget) {
            child_widget->unsetCursor();
        }
    }
}

void GRenderWindow::SetRawInputEnabled(bool enable) {
#ifdef _WIN32
    if (enable && Settings::values.enable_raw_input.GetValue()) {
        if (!isVisible()) {
            return;
        }
        HWND hwnd = reinterpret_cast<HWND>(winId());
        if (!hwnd) {
            return;
        }
        if (raw_input_active && raw_input_hwnd == hwnd) {
            return;
        }
        RAWINPUTDEVICE rid{};
        rid.usUsagePage = 0x01;
        rid.usUsage = 0x02;
        rid.dwFlags = 0;
        rid.hwndTarget = hwnd;
        if (RegisterRawInputDevices(&rid, 1, sizeof(rid))) {
            raw_input_active = true;
            raw_input_hwnd = hwnd;
        }
    } else if (raw_input_active) {
        RAWINPUTDEVICE rid{};
        rid.usUsagePage = 0x01;
        rid.usUsage = 0x02;
        rid.dwFlags = RIDEV_REMOVE;
        rid.hwndTarget = nullptr;
        RegisterRawInputDevices(&rid, 1, sizeof(rid));
        raw_input_active = false;
        raw_input_hwnd = nullptr;
    }
#else
    (void)enable;
    raw_input_active = false;
#endif
}

void GRenderWindow::UpdateClipCursor(bool clip) {
#ifdef _WIN32
    if (!clip || !mouse_captured || !isVisible() || !isActiveWindow() ||
        QApplication::activePopupWidget() != nullptr ||
        QApplication::activeModalWidget() != nullptr) {
        if (clip_cursor_active) {
            ClipCursor(nullptr);
            clip_cursor_active = false;
        }
        return;
    }

    QWidget* target_widget = child_widget ? child_widget : this;
    if (!target_widget || !target_widget->isVisible() || target_widget->width() <= 0 ||
        target_widget->height() <= 0) {
        if (clip_cursor_active) {
            ClipCursor(nullptr);
            clip_cursor_active = false;
        }
        return;
    }

    HWND hwnd = reinterpret_cast<HWND>(target_widget->winId());
    RECT client_rect{};
    if (hwnd && GetClientRect(hwnd, &client_rect)) {
        POINT top_left{client_rect.left, client_rect.top};
        POINT bottom_right{client_rect.right, client_rect.bottom};
        if (ClientToScreen(hwnd, &top_left) && ClientToScreen(hwnd, &bottom_right) &&
            bottom_right.x > top_left.x && bottom_right.y > top_left.y) {
            RECT screen_rect{top_left.x, top_left.y, bottom_right.x, bottom_right.y};
            if (ClipCursor(&screen_rect)) {
                clip_cursor_active = true;
                return;
            }
        }
    }
    if (clip_cursor_active) {
        ClipCursor(nullptr);
        clip_cursor_active = false;
    }
#else
    (void)clip;
#endif
}

void GRenderWindow::SetHoverEnabled(bool enabled) {
    setAttribute(Qt::WA_Hover, enabled);
    if (child_widget) {
        child_widget->setAttribute(Qt::WA_Hover, enabled);
        child_widget->setMouseTracking(enabled || Settings::values.touchscreen.enabled);
    }
}

void GRenderWindow::ReleaseMouseCapture() {
    mouse_constrain_timer.stop();
    UpdateClipCursor(false);
    SetRawInputEnabled(false);
    mouse_captured = false;
    if (input_subsystem && input_subsystem->GetMouse()) {
        input_subsystem->GetMouse()->ResetAllAxes();
        input_subsystem->GetMouse()->ReleaseAllButtons();
        input_subsystem->GetMouse()->NotifyChanged();
    }
    SetCursorHidden(false);
}

void GRenderWindow::SetMouseCaptured(bool captured) {
    if (!captured || !isVisible() || !isActiveWindow() ||
        QApplication::activePopupWidget() != nullptr ||
        QApplication::activeModalWidget() != nullptr) {
        ReleaseMouseCapture();
        return;
    }

    mouse_captured = true;
    user_released_capture = false;
    SetCursorHidden(true);
    SetRawInputEnabled(Settings::values.enable_raw_input.GetValue());
    UpdateClipCursor(true);
    if (IsRawInputActive() || clip_cursor_active) {
        mouse_constrain_timer.stop();
    }
}

bool GRenderWindow::eventFilter(QObject* object, QEvent* event) {
    if (event->type() == QEvent::HoverMove) {
        if (QApplication::activePopupWidget() || QApplication::activeModalWidget()) {
            if (mouse_captured) {
                if (main_window) {
                    main_window->SetMouseCaptureState(false, false);
                } else {
                    ReleaseMouseCapture();
                }
            }
            return false;
        }
        if (Settings::IsAnyMouseModeActive()) {
            auto* hover_event = static_cast<QHoverEvent*>(event);
            HandlePointerHover(hover_event->position());
            return false;
        }
        emit MouseActivity();
    } else if (object == child_widget) {
        if (event->type() == QEvent::ShortcutOverride) {
            auto* key_event = static_cast<QKeyEvent*>(event);
            if (key_event->key() == Qt::Key_Escape && mouse_captured) {
                event->accept();
                return true;
            }
        } else if (event->type() == QEvent::KeyPress) {
            auto* key_event = static_cast<QKeyEvent*>(event);
            if (!key_event->isAutoRepeat() && key_event->key() == Qt::Key_Escape &&
                mouse_captured) {
                user_released_capture = true;
                if (main_window) {
                    main_window->SetMouseCaptureState(false, true);
                } else {
                    ReleaseMouseCapture();
                }
                return true;
            }
        } else if (event->type() == QEvent::FocusOut ||
                   event->type() == QEvent::WindowDeactivate) {
            if (mouse_captured) {
                if (main_window) {
                    main_window->SetMouseCaptureState(false, false);
                } else {
                    ReleaseMouseCapture();
                }
            }
        }
    }
    return false;
}

bool GRenderWindow::nativeEvent(const QByteArray& eventType, void* message, qintptr* result) {
#ifdef _WIN32
    if (raw_input_active && mouse_captured && Settings::values.enable_raw_input.GetValue() &&
        eventType == "windows_generic_MSG") {
        MSG* msg = static_cast<MSG*>(message);
        if (msg && msg->message == WM_INPUT) {
            if (!isActiveWindow() || QApplication::activePopupWidget() != nullptr ||
                QApplication::activeModalWidget() != nullptr) {
                return QWidget::nativeEvent(eventType, message, result);
            }
            UINT dwSize = 0;
            HRAWINPUT hRawInput = reinterpret_cast<HRAWINPUT>(msg->lParam);
            if (GetRawInputData(hRawInput, RID_INPUT, nullptr, &dwSize, sizeof(RAWINPUTHEADER)) == 0 &&
                dwSize > 0 && dwSize <= 1024) {
                std::array<BYTE, 1024> buffer{};
                if (GetRawInputData(hRawInput, RID_INPUT, buffer.data(), &dwSize,
                                    sizeof(RAWINPUTHEADER)) == dwSize) {
                    const RAWINPUT* raw = reinterpret_cast<const RAWINPUT*>(buffer.data());
                    if (raw->header.dwType == RIM_TYPEMOUSE) {
                        const RAWMOUSE& mouse = raw->data.mouse;
                        if ((mouse.usFlags & MOUSE_MOVE_ABSOLUTE) == 0 &&
                            (mouse.lLastX != 0 || mouse.lLastY != 0)) {
                            input_subsystem->GetMouse()->RawMove(
                                static_cast<s32>(mouse.lLastX), static_cast<s32>(mouse.lLastY));
                            input_subsystem->GetMouse()->NotifyChanged();
                        }
                    }
                }
            }
        }
    }
#endif
    return QWidget::nativeEvent(eventType, message, result);
}
