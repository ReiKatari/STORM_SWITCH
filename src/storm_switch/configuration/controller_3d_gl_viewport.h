// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <memory>

#include <QOpenGLFunctions_3_3_Core>
#include <QOpenGLShaderProgram>
#include <QOpenGLWidget>

#include "storm_switch/configuration/controller_3d_atlas.h"
#include "storm_switch/configuration/controller_3d_renderer.h"

namespace Storm3D {

class Controller3DGLViewport final : public QOpenGLWidget, protected QOpenGLFunctions_3_3_Core {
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
    void initializeGL() override;
    void resizeGL(int w, int h) override;
    void paintGL() override;

private:
    void CleanupGL();
    bool BuildShaders();
    void EnsureMeshUploaded();
    void EnsureAtlasUploaded();

    Controller3DRenderer* renderer_{nullptr};
    Core::HID::NpadStyleIndex style_{Core::HID::NpadStyleIndex::Fullkey};
    ControllerEdition edition_{ControllerEdition::ClassicBlack};
    float rot_x_deg_{-14.0f};
    float rot_y_deg_{18.0f};
    float zoom_{1.0f};
    ControllerAnimState anim_{};

    bool gl_available_{true};
    bool gl_initialized_{false};

    std::unique_ptr<QOpenGLShaderProgram> mesh_prog_;
    std::unique_ptr<QOpenGLShaderProgram> bg_prog_;

    GLuint mesh_vao_{0};
    GLuint mesh_vbo_{0};
    GLuint mesh_ibo_{0};
    GLuint bg_vao_{0};
    GLuint bg_vbo_{0};

    GLuint tex_albedo_{0};
    GLuint tex_normal_{0};
    GLuint tex_material_{0};

    Core::HID::NpadStyleIndex uploaded_style_{Core::HID::NpadStyleIndex::None};
    u64 uploaded_atlas_rev_{0};
    GLsizei opaque_count_{0};
    GLsizei translucent_count_{0};
    float uploaded_cam_dist_{325.0f};
};

} // namespace Storm3D
