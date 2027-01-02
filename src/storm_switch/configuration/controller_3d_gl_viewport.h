// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <memory>

#include <QImage>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions_3_3_Core>
#include <QOpenGLShaderProgram>
#include <QSize>
#include <QWidget>

#include "storm_switch/configuration/controller_3d_atlas.h"
#include "storm_switch/configuration/controller_3d_renderer.h"

class QPaintEvent;
class QResizeEvent;
class QShowEvent;
class QHideEvent;

namespace Storm3D {

// Plain QWidget backed by an offscreen OpenGL 3.3 Core FBO (4x MSAA -> resolved QImage).
// Avoids QOpenGLWidget Win32 HWND pixel-format recreation flicker inside ConfigureDialog.
class Controller3DGLViewport final : public QWidget, protected QOpenGLFunctions_3_3_Core {
    Q_OBJECT

public:
    explicit Controller3DGLViewport(QWidget* parent = nullptr);
    ~Controller3DGLViewport() override;

    void SetState(Controller3DRenderer* renderer,
                  Core::HID::NpadStyleIndex style,
                  ControllerEdition edition,
                  float rot_x_deg,
                  float rot_y_deg,
                  float zoom,
                  const ControllerAnimState& anim);

    bool IsGLAvailable() const { return gl_available_; }

signals:
    void glUnavailable();

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    bool EnsureGLInitialized();
    bool EnsureFBOs(int pw, int ph);
    bool RenderOffscreen(int pw, int ph);
    void FailGL();
    void CleanupGL();
    bool BuildShaders();
    void EnsureMeshUploaded();
    void EnsureAtlasUploaded();

    Controller3DRenderer* renderer_{nullptr};
    Core::HID::NpadStyleIndex style_{Core::HID::NpadStyleIndex::Fullkey};
    ControllerEdition edition_{ControllerEdition::ClassicBlack};
    float rot_x_deg_{-6.0f};
    float rot_y_deg_{0.0f};
    float zoom_{1.0f};
    ControllerAnimState anim_{};
    bool state_initialized_{false};

    bool gl_available_{true};
    bool gl_attempted_{false};
    bool gl_initialized_{false};
    bool aniso_supported_{false};
    bool use_msaa_fbo_{false};
    bool frame_dirty_{true};
    float max_anisotropy_{1.0f};

    std::unique_ptr<QOffscreenSurface> offscreen_surface_;
    std::unique_ptr<QOpenGLContext> gl_context_;
    std::unique_ptr<QOpenGLFramebufferObject> msaa_fbo_;
    std::unique_ptr<QOpenGLFramebufferObject> resolve_fbo_;
    QSize fbo_size_{0, 0};
    QImage cached_frame_;

    std::unique_ptr<QOpenGLShaderProgram> mesh_prog_;
    std::unique_ptr<QOpenGLShaderProgram> bg_prog_;

    GLuint mesh_vao_{0};
    GLuint mesh_vbo_{0};
    GLuint mesh_ibo_{0};
    GLuint bg_vao_{0};
    GLuint bg_vbo_{0};

    GLuint tex_albedo_{0};
    GLuint tex_material_{0};

    Core::HID::NpadStyleIndex uploaded_style_{Core::HID::NpadStyleIndex::None};
    u64 uploaded_atlas_rev_{0};
    GLsizei opaque_count_{0};
    GLsizei internal_count_{0};
    GLsizei translucent_count_{0};
    float uploaded_cam_dist_{325.0f};
};

} // namespace Storm3D
