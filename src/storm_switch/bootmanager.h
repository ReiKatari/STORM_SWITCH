// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2014 Citra Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>
#include <memory>
#include <unordered_map>
#include <utility>

#include <QByteArray>
#include <QImage>
#include <QObject>
#include <QPoint>
#include <QString>
#include <QStringList>
#include <QThread>
#include <QTimer>
#include <QWidget>
#include <qglobal.h>
#include <qnamespace.h>
#include <qobjectdefs.h>

#include "common/common_types.h"
#include "common/thread_worker.h"
#include "core/frontend/emu_window.h"

class MainWindow;
class QCamera;
class QImageCapture;
class QMediaCaptureSession;
class QCloseEvent;
class QFocusEvent;
class QKeyEvent;
class QMouseEvent;
class QObject;
class QPointF;
class QResizeEvent;
class QShowEvent;
class QTouchEvent;
class QWheelEvent;

class EmuThread;
namespace Core {
class System;
} // namespace Core

namespace InputCommon {
class InputSubsystem;
enum class MouseButton;
} // namespace InputCommon

namespace InputCommon::TasInput {
enum class TasState;
} // namespace InputCommon::TasInput

namespace VideoCore {
enum class LoadCallbackStage;
} // namespace VideoCore

class GRenderWindow : public QWidget, public Core::Frontend::EmuWindow {
    Q_OBJECT

public:
    explicit GRenderWindow(MainWindow* parent,
                           std::shared_ptr<InputCommon::InputSubsystem> input_subsystem_);
    ~GRenderWindow() override;

    // EmuWindow implementation.
    void OnFrameDisplayed() override;
    bool IsShown() const override;
    std::unique_ptr<Core::Frontend::GraphicsContext> CreateSharedContext() const override;

    void BackupGeometry();
    void RestoreGeometry();
    void restoreGeometry(const QByteArray& geometry_); // overridden
    QByteArray saveGeometry();                         // overridden

    qreal windowPixelRatio() const;

    std::pair<u32, u32> ScaleTouch(const QPointF& pos) const;

    void closeEvent(QCloseEvent* event) override;
    void leaveEvent(QEvent* event) override;

    void resizeEvent(QResizeEvent* event) override;

    /// Converts a Qt keyboard key into NativeKeyboard key
    static int QtKeyToSwitchKey(Qt::Key qt_keys);
    static int QtKeyToSwitchKey(Qt::Key qt_keys, Qt::KeyboardModifiers qt_modifiers);

    /// Converts a Qt modifier keys into NativeKeyboard modifier keys
    static int QtModifierToSwitchModifier(Qt::KeyboardModifiers qt_modifiers);

    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;

    /// Converts a Qt mouse button into MouseInput mouse button
    static InputCommon::MouseButton QtButtonToMouseButton(Qt::MouseButton button);

    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

    void InitializeCamera();
    void FinalizeCamera();

    bool event(QEvent* event) override;

    void focusOutEvent(QFocusEvent* event) override;

    bool InitRenderTarget();

    /// Destroy the previous run's child_widget which should also destroy the child_window
    void ReleaseRenderTarget();

    bool IsLoadingComplete() const;

    void CaptureScreenshot(const QString& screenshot_path);
    void CaptureFrame(std::function<void(const QImage&)> callback);
    QImage GetLastFrame() const { return screenshot_image; }

    /**
     * Instructs the window to re-launch the application using the specified program_index.
     * @param program_index Specifies the index within the application of the program to launch.
     */
    void ExecuteProgram(std::size_t program_index);

    /// Instructs the window to exit the application.
    void Exit();

    /// Shows or hides the system mouse cursor on both GRenderWindow and its native child_widget.
    void SetCursorHidden(bool hidden);

    /// Enables or disables Qt::WA_Hover on both GRenderWindow and its native child_widget.
    void SetHoverEnabled(bool enabled);

    /// Engages or releases mouse capture (cursor hide, Win32 Raw Input, ClipCursor, axis reset).
    void SetMouseCaptured(bool captured);

    bool IsMouseCaptured() const {
        return mouse_captured;
    }

    bool IsUserReleasedCapture() const {
        return user_released_capture;
    }

    void SetUserReleasedCapture(bool released) {
        user_released_capture = released;
    }

    bool IsRawInputActive() const {
        return raw_input_active;
    }

public slots:
    void OnFramebufferSizeChanged();

signals:
    /// Emitted when the window is closed
    void Closed();
    void FirstFrameDisplayed();
    void ExecuteProgramSignal(std::size_t program_index);
    void ExitSignal();
    void MouseActivity();
    void TasPlaybackStateChanged();

private:
    void TouchBeginEvent(const QTouchEvent* event);
    void TouchUpdateEvent(const QTouchEvent* event);
    void TouchEndEvent();
    void ConstrainMouse();
    void HandlePointerMove(const QPointF& dip_pos, Qt::MouseButtons buttons);
    void HandlePointerHover(const QPointF& dip_pos);
    void SetRawInputEnabled(bool enable);
    void UpdateClipCursor(bool clip);
    void ReleaseMouseCapture();

    void RequestCameraCapture();
    void OnCameraCapture(int requestId, const QImage& img);

    void OnMinimalClientAreaChangeRequest(std::pair<u32, u32> minimal_size) override;

    bool InitializeOpenGL();
    bool InitializeVulkan();
    void InitializeNull();
    bool LoadOpenGL();
    QStringList GetUnsupportedGLExtensions() const;

    std::shared_ptr<InputCommon::InputSubsystem> input_subsystem;

    // Main context that will be shared with all other contexts that are requested.
    // If this is used in a shared context setting, then this should not be used directly, but
    // should instead be shared from
    std::shared_ptr<Core::Frontend::GraphicsContext> main_context;

    /// Temporary storage of the screenshot taken
    QImage screenshot_image;

    QByteArray geometry;

    QWidget* child_widget = nullptr;
    MainWindow* main_window = nullptr;

    bool first_frame = false;
    bool cursor_hidden = false;
    bool mouse_captured = false;
    bool user_released_capture = false;
    bool raw_input_active = false;
    bool clip_cursor_active = false;
    void* raw_input_hwnd = nullptr;
    InputCommon::TasInput::TasState last_tas_state;

#if YUZU_USE_QT_MULTIMEDIA
    bool camera_initialized = false;
    bool is_virtual_camera;
    int pending_camera_snapshots;
    std::vector<u32> camera_data;
    std::unique_ptr<QCamera> camera;
    std::unique_ptr<QImageCapture> camera_capture;
    std::unique_ptr<QMediaCaptureSession> capture_session;
    std::unique_ptr<QTimer> camera_timer;
#endif

    QTimer mouse_constrain_timer;
    std::shared_ptr<Common::ThreadWorker> screenshot_worker;
    std::unordered_map<quint32, int> active_physical_keys;

protected:
    void showEvent(QShowEvent* event) override;
    bool eventFilter(QObject* object, QEvent* event) override;
    bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;
};
