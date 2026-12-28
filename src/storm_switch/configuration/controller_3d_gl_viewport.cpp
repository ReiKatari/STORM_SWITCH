// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/configuration/controller_3d_gl_viewport.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

#include <QMatrix4x4>
#include <QOpenGLContext>
#include <QSurfaceFormat>

namespace Storm3D {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;

struct GLVertexPacked {
    float px, py, pz;
    float nx, ny, nz;
    float tx, ty, tz;
    float u, v;
    float part;
    float region;
    float ao;
};

const char* kBgVertexSrc = R"(#version 330 core
layout(location = 0) in vec2 aPos;
out vec2 vUV;
void main() {
    vUV = aPos * 0.5 + 0.5;
    gl_Position = vec4(aPos, 0.0, 1.0);
}
)";

const char* kBgFragmentSrc = R"(#version 330 core
in vec2 vUV;
out vec4 FragColor;
uniform vec2 uResolution;
uniform float uZoom;

void main() {
    vec2 p = vUV - vec2(0.5, 0.48);
    float aspect = uResolution.x / max(1.0, uResolution.y);
    vec2 ap = vec2(p.x * aspect, p.y);
    float r = length(ap);

    vec3 center_col = vec3(0.11, 0.13, 0.21);
    vec3 edge_col = vec3(0.045, 0.055, 0.095);
    vec3 col = mix(center_col, edge_col, smoothstep(0.0, 0.78, r));

    // Soft studio floor reflection & contact shadow ellipse under gamepad
    vec2 sp = vec2((vUV.x - 0.5) / (0.28 * clamp(uZoom, 0.7, 1.3)),
                   (vUV.y - 0.20) / (0.085 * clamp(uZoom, 0.7, 1.3)));
    float d2 = dot(sp, sp);
    if (d2 < 1.0) {
        float sh = (1.0 - d2) * (1.0 - d2) * 0.52;
        col *= (1.0 - sh);
    }

    FragColor = vec4(col, 1.0);
}
)";

const char* kMeshVertexSrc = R"(#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec3 aTangent;
layout(location = 3) in vec2 aUV;
layout(location = 4) in float aPart;
layout(location = 5) in float aRegion;
layout(location = 6) in float aAO;

uniform mat4 uViewProj;
uniform mat4 uModel;
uniform mat4 uPartMats[24];

out vec3 vCamPos;
out vec3 vNormal;
out vec3 vTangent;
out vec2 vUV;
flat out int vPart;
flat out int vRegion;
out float vAO;

void main() {
    int pi = clamp(int(aPart + 0.5), 0, 23);
    mat4 pm = uPartMats[pi];
    vec4 local_p = pm * vec4(aPos, 1.0);
    mat3 pnorm = mat3(pm);
    vec3 local_n = normalize(pnorm * aNormal);
    vec3 local_t = normalize(pnorm * aTangent);

    vec4 cam_p = uModel * local_p;
    mat3 mnorm = mat3(uModel);
    vCamPos = cam_p.xyz;
    vNormal = normalize(mnorm * local_n);
    vTangent = normalize(mnorm * local_t);
    vUV = aUV;
    vPart = pi;
    vRegion = int(aRegion + 0.5);
    vAO = aAO;
    gl_Position = uViewProj * cam_p;
}
)";

const char* kMeshFragmentSrc = R"(#version 330 core
in vec3 vCamPos;
in vec3 vNormal;
in vec3 vTangent;
in vec2 vUV;
flat in int vPart;
flat in int vRegion;
in float vAO;

uniform sampler2D uAlbedoTex;
uniform sampler2D uNormalTex;
uniform sampler2D uMaterialTex;

uniform float uPressed[24];
uniform int uHighlightPart;
uniform float uHighlightPulse;
uniform int uLedMask;
uniform float uRumbleL;
uniform float uRumbleR;
uniform vec3 uHomeLedColor;
uniform float uShellOpacity;
uniform int uTranslucentShell;
uniform vec3 uCamPos;

out vec4 FragColor;

const float PI = 3.14159265359;

float D_GGX(float ndh, float rough) {
    float a = max(0.04, rough * rough);
    float a2 = a * a;
    float d = ndh * ndh * (a2 - 1.0) + 1.0;
    return a2 / (PI * d * d + 1e-5);
}

float G_Smith(float ndv, float ndl, float rough) {
    float k = (rough + 1.0) * (rough + 1.0) * 0.125;
    float gv = ndv / (ndv * (1.0 - k) + k);
    float gl = ndl / (ndl * (1.0 - k) + k);
    return gv * gl;
}

vec3 F_Schlick(float cosT, vec3 f0) {
    return f0 + (1.0 - f0) * pow(clamp(1.0 - cosT, 0.0, 1.0), 5.0);
}

vec3 ACESFilmic(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

void main() {
    vec3 albedo_srgb = texture(uAlbedoTex, vUV).rgb;
    vec3 albedo = pow(albedo_srgb, vec3(2.2));
    vec4 mat_samp = texture(uMaterialTex, vUV);
    float rough = clamp(mat_samp.r, 0.05, 0.95);
    float metallic = clamp(mat_samp.g, 0.0, 1.0);
    float clearcoat = clamp(mat_samp.b, 0.0, 1.0);

    vec3 N0 = normalize(vNormal);
    vec3 T0 = normalize(vTangent - N0 * dot(N0, vTangent));
    vec3 B0 = cross(N0, T0);
    vec3 nm = texture(uNormalTex, vUV).xyz * 2.0 - 1.0;
    vec3 N = normalize(T0 * nm.x + B0 * nm.y + N0 * nm.z);
    if (!gl_FrontFacing) {
        N = -N;
    }

    vec3 V = normalize(uCamPos - vCamPos);
    float ndv = max(0.001, dot(N, V));

    // RegionIds: 20=MotorL, 21=MotorR, 23=LedHome, 24..27=LedPlayer0..3
    bool is_led = false;
    vec3 led_rad = vec3(0.0);
    if (vRegion == 23) {
        is_led = true;
        led_rad = uHomeLedColor * 2.3;
    } else if (vRegion >= 24 && vRegion <= 27) {
        int bit = 1 << (vRegion - 24);
        if ((uLedMask & bit) != 0) {
            is_led = true;
            led_rad = vec3(0.0, 0.92, 0.62) * 2.2;
        }
    } else if (vRegion == 20 && uRumbleL > 0.05) {
        is_led = true;
        led_rad = mix(vec3(0.45), vec3(0.0, 0.85, 1.0), clamp(uRumbleL * 1.4, 0.0, 1.0)) * 1.85;
    } else if (vRegion == 21 && uRumbleR > 0.05) {
        is_led = true;
        led_rad = mix(vec3(0.45), vec3(1.0, 0.25, 0.72), clamp(uRumbleR * 1.4, 0.0, 1.0)) * 1.85;
    }

    vec3 lit = vec3(0.0);
    float out_alpha = 1.0;

    if (is_led) {
        lit = led_rad;
    } else {
        vec3 F0 = mix(vec3(0.04), albedo, metallic);
        vec3 l_dirs[3] = vec3[3](
            normalize(vec3(-0.46, 0.72, 0.86)),
            normalize(vec3(0.78, 0.28, 0.62)),
            normalize(vec3(0.0, 0.65, -0.78))
        );
        vec3 l_cols[3] = vec3[3](
            vec3(2.45, 2.38, 2.28),
            vec3(0.78, 0.98, 1.38),
            vec3(1.42, 1.65, 2.05)
        );

        vec3 direct = vec3(0.0);
        vec3 cc_acc = vec3(0.0);
        for (int i = 0; i < 3; ++i) {
            vec3 L = l_dirs[i];
            float ndl = max(0.0, dot(N, L));
            if (ndl > 0.0) {
                vec3 H = normalize(L + V);
                float ndh = max(0.0, dot(N, H));
                float vdh = max(0.0, dot(V, H));
                vec3 F = F_Schlick(vdh, F0);
                float D = D_GGX(ndh, rough);
                float G = G_Smith(ndv, ndl, rough);
                vec3 spec = (D * G * F) / (4.0 * ndv * ndl + 0.001);
                vec3 kd = (1.0 - F) * (1.0 - metallic) * albedo / PI;
                direct += (kd + spec) * l_cols[i] * ndl;

                if (clearcoat > 0.05) {
                    vec3 ccF = F_Schlick(vdh, vec3(0.04));
                    float ccD = D_GGX(ndh, 0.06);
                    float ccG = G_Smith(ndv, ndl, 0.06);
                    cc_acc += (ccD * ccG * ccF) / (4.0 * ndv * ndl + 0.001) * l_cols[i] * ndl * clearcoat * 0.9;
                }
            }
        }

        // Procedural 3-softbox studio IBL reflection
        vec3 R = reflect(-V, N);
        float sky_t = clamp(R.y * 0.5 + 0.5, 0.0, 1.0);
        vec3 env_col = mix(vec3(0.07, 0.09, 0.13), vec3(0.30, 0.35, 0.44), sky_t);
        float softbox1 = smoothstep(0.62, 0.96, dot(R, normalize(vec3(-0.35, 0.80, 0.48))));
        float softbox2 = smoothstep(0.68, 0.98, dot(R, normalize(vec3(0.65, 0.55, 0.52))));
        env_col += vec3(0.95, 0.97, 1.0) * softbox1 * (0.45 + clearcoat * 0.85);
        env_col += vec3(0.55, 0.78, 1.0) * softbox2 * (0.30 + clearcoat * 0.55);

        vec3 F_env = F_Schlick(ndv, F0);
        vec3 ambient = albedo * (1.0 - metallic * 0.5) * env_col * 0.38 +
                       env_col * F_env * (0.32 + clearcoat * 0.45);
        lit = (direct + cc_acc + ambient) * vAO;

        float pressed = clamp(uPressed[vPart], 0.0, 1.0);
        if (pressed > 0.02) {
            lit = mix(lit, vec3(0.0, 0.85, 1.0), pressed * 0.42);
        }
        if (vPart == uHighlightPart) {
            lit = mix(lit, vec3(1.0, 0.72, 0.08), uHighlightPulse * 0.72);
        }

        if (uTranslucentShell != 0 && vRegion == 0) {
            float fres = pow(1.0 - ndv, 2.5);
            out_alpha = clamp(uShellOpacity + fres * 0.24, 0.35, 0.96);
        }
    }

    vec3 mapped = ACESFilmic(lit);
    vec3 srgb = pow(mapped, vec3(1.0 / 2.2));
    FragColor = vec4(srgb, out_alpha);
}
)";

int HighlightButtonToPartId(const ControllerAnimState& a) {
    if (a.mapping_highlight_button == -1 && a.mapping_highlight_stick == -1) return -1;
    if (a.mapping_highlight_stick == 0) return static_cast<int>(PartId::StickL);
    if (a.mapping_highlight_stick == 1) return static_cast<int>(PartId::StickR);
    switch (a.mapping_highlight_button) {
    case 0: return static_cast<int>(PartId::BtnA);
    case 1: return static_cast<int>(PartId::BtnB);
    case 2: return static_cast<int>(PartId::BtnX);
    case 3: return static_cast<int>(PartId::BtnY);
    case 4: return static_cast<int>(PartId::StickL);
    case 5: return static_cast<int>(PartId::StickR);
    case 6: return static_cast<int>(PartId::BtnL);
    case 7: return static_cast<int>(PartId::BtnR);
    case 8: return static_cast<int>(PartId::BtnZL);
    case 9: return static_cast<int>(PartId::BtnZR);
    case 10: return static_cast<int>(PartId::BtnPlus);
    case 11: return static_cast<int>(PartId::BtnMinus);
    case 12: case 13: case 14: case 15: return static_cast<int>(PartId::DPad);
    case 16: case 20: return static_cast<int>(PartId::BtnSL);
    case 17: case 21: return static_cast<int>(PartId::BtnSR);
    case 18: return static_cast<int>(PartId::BtnHome);
    case 19: return static_cast<int>(PartId::BtnCapture);
    case 22: return static_cast<int>(PartId::BtnC);
    case 23: return static_cast<int>(PartId::BtnGL);
    case 24: return static_cast<int>(PartId::BtnGR);
    default: return -1;
    }
}

void UploadTextureRGBA(QOpenGLFunctions_3_3_Core* gl, GLuint tex, const QImage& img, bool linear) {
    gl->glBindTexture(GL_TEXTURE_2D, tex);
    gl->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, img.width(), img.height(), 0,
                     GL_RGBA, GL_UNSIGNED_BYTE, img.constBits());
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                        linear ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    if (linear) {
        gl->glGenerateMipmap(GL_TEXTURE_2D);
    }
}

} // namespace

Controller3DGLViewport::Controller3DGLViewport(QWidget* parent) : QOpenGLWidget(parent) {
    QSurfaceFormat fmt = QSurfaceFormat::defaultFormat();
    fmt.setRenderableType(QSurfaceFormat::OpenGL);
    fmt.setVersion(3, 3);
    fmt.setProfile(QSurfaceFormat::CoreProfile);
    fmt.setSamples(4);
    fmt.setDepthBufferSize(24);
    fmt.setAlphaBufferSize(8);
    setFormat(fmt);
    setAttribute(Qt::WA_TransparentForMouseEvents);
}

Controller3DGLViewport::~Controller3DGLViewport() {
    CleanupGL();
}

void Controller3DGLViewport::CleanupGL() {
    if (!gl_initialized_ || !context() || !isValid()) {
        return;
    }
    makeCurrent();
    if (mesh_vao_) glDeleteVertexArrays(1, &mesh_vao_);
    if (mesh_vbo_) glDeleteBuffers(1, &mesh_vbo_);
    if (mesh_ibo_) glDeleteBuffers(1, &mesh_ibo_);
    if (bg_vao_) glDeleteVertexArrays(1, &bg_vao_);
    if (bg_vbo_) glDeleteBuffers(1, &bg_vbo_);
    if (tex_albedo_) glDeleteTextures(1, &tex_albedo_);
    if (tex_normal_) glDeleteTextures(1, &tex_normal_);
    if (tex_material_) glDeleteTextures(1, &tex_material_);
    mesh_vao_ = mesh_vbo_ = mesh_ibo_ = 0;
    bg_vao_ = bg_vbo_ = 0;
    tex_albedo_ = tex_normal_ = tex_material_ = 0;
    mesh_prog_.reset();
    bg_prog_.reset();
    gl_initialized_ = false;
    doneCurrent();
}

void Controller3DGLViewport::SetState(Controller3DRenderer* renderer,
                                      Core::HID::NpadStyleIndex style,
                                      ControllerEdition edition,
                                      float rot_x_deg,
                                      float rot_y_deg,
                                      float zoom,
                                      const ControllerAnimState& anim) {
    renderer_ = renderer;
    style_ = style;
    edition_ = edition;
    rot_x_deg_ = rot_x_deg;
    rot_y_deg_ = rot_y_deg;
    zoom_ = zoom;
    anim_ = anim;
    if (gl_available_) {
        update();
    }
}

bool Controller3DGLViewport::BuildShaders() {
    bg_prog_ = std::make_unique<QOpenGLShaderProgram>();
    if (!bg_prog_->addShaderFromSourceCode(QOpenGLShader::Vertex, kBgVertexSrc) ||
        !bg_prog_->addShaderFromSourceCode(QOpenGLShader::Fragment, kBgFragmentSrc) ||
        !bg_prog_->link()) {
        bg_prog_.reset();
        return false;
    }

    mesh_prog_ = std::make_unique<QOpenGLShaderProgram>();
    if (!mesh_prog_->addShaderFromSourceCode(QOpenGLShader::Vertex, kMeshVertexSrc) ||
        !mesh_prog_->addShaderFromSourceCode(QOpenGLShader::Fragment, kMeshFragmentSrc) ||
        !mesh_prog_->link()) {
        mesh_prog_.reset();
        return false;
    }
    return true;
}

void Controller3DGLViewport::initializeGL() {
    if (!QOpenGLContext::currentContext() || !initializeOpenGLFunctions()) {
        gl_available_ = false;
        emit glUnavailable();
        return;
    }
    const QSurfaceFormat actual = context()->format();
    if (actual.majorVersion() < 3 || (actual.majorVersion() == 3 && actual.minorVersion() < 3)) {
        gl_available_ = false;
        emit glUnavailable();
        return;
    }

    connect(context(), &QOpenGLContext::aboutToBeDestroyed, this,
            &Controller3DGLViewport::CleanupGL, Qt::UniqueConnection);

    if (!BuildShaders()) {
        gl_available_ = false;
        emit glUnavailable();
        return;
    }

    glGenVertexArrays(1, &bg_vao_);
    glGenBuffers(1, &bg_vbo_);
    static constexpr float kQuad[] = {
        -1.0f, -1.0f,
         1.0f, -1.0f,
         1.0f,  1.0f,
        -1.0f, -1.0f,
         1.0f,  1.0f,
        -1.0f,  1.0f,
    };
    glBindVertexArray(bg_vao_);
    glBindBuffer(GL_ARRAY_BUFFER, bg_vbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kQuad), kQuad, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);
    glBindVertexArray(0);

    glGenVertexArrays(1, &mesh_vao_);
    glGenBuffers(1, &mesh_vbo_);
    glGenBuffers(1, &mesh_ibo_);

    glGenTextures(1, &tex_albedo_);
    glGenTextures(1, &tex_normal_);
    glGenTextures(1, &tex_material_);

    gl_initialized_ = true;
}

void Controller3DGLViewport::resizeGL(int w, int h) {
    if (!gl_available_ || !gl_initialized_) return;
    const qreal dpr = devicePixelRatioF();
    glViewport(0, 0, std::max(1, static_cast<int>(w * dpr)),
               std::max(1, static_cast<int>(h * dpr)));
}

void Controller3DGLViewport::EnsureMeshUploaded() {
    if (!renderer_) return;
    if (uploaded_style_ == style_ && (opaque_count_ + translucent_count_) > 0) {
        return;
    }

    const ControllerMesh& mesh = renderer_->GetMesh(style_);
    uploaded_style_ = style_;
    uploaded_cam_dist_ = mesh.camera_base_dist;

    std::vector<GLVertexPacked> verts;
    verts.reserve(mesh.vertices.size());
    for (const auto& v : mesh.vertices) {
        verts.push_back({
            v.pos.x, v.pos.y, v.pos.z,
            v.normal.x, v.normal.y, v.normal.z,
            v.tangent.x, v.tangent.y, v.tangent.z,
            v.u, v.v,
            static_cast<float>(v.part),
            static_cast<float>(v.region),
            v.ao,
        });
    }

    std::vector<u32> indices;
    indices.reserve((mesh.opaque_tris.size() + mesh.translucent_tris.size()) * 3);
    for (const auto& t : mesh.opaque_tris) {
        indices.push_back(t.i0);
        indices.push_back(t.i1);
        indices.push_back(t.i2);
    }
    opaque_count_ = static_cast<GLsizei>(mesh.opaque_tris.size() * 3);
    for (const auto& t : mesh.translucent_tris) {
        indices.push_back(t.i0);
        indices.push_back(t.i1);
        indices.push_back(t.i2);
    }
    translucent_count_ = static_cast<GLsizei>(mesh.translucent_tris.size() * 3);

    glBindVertexArray(mesh_vao_);
    glBindBuffer(GL_ARRAY_BUFFER, mesh_vbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(verts.size() * sizeof(GLVertexPacked)),
                 verts.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mesh_ibo_);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(indices.size() * sizeof(u32)),
                 indices.data(), GL_STATIC_DRAW);

    const GLsizei stride = sizeof(GLVertexPacked);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(GLVertexPacked, px)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(GLVertexPacked, nx)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(GLVertexPacked, tx)));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(GLVertexPacked, u)));
    glEnableVertexAttribArray(4);
    glVertexAttribPointer(4, 1, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(GLVertexPacked, part)));
    glEnableVertexAttribArray(5);
    glVertexAttribPointer(5, 1, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(GLVertexPacked, region)));
    glEnableVertexAttribArray(6);
    glVertexAttribPointer(6, 1, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(GLVertexPacked, ao)));
    glBindVertexArray(0);
}

void Controller3DGLViewport::EnsureAtlasUploaded() {
    const auto atlas = Controller3DAtlasCache::Instance().GetOrBuild(edition_, style_);
    if (!atlas || atlas->revision == uploaded_atlas_rev_) {
        return;
    }
    uploaded_atlas_rev_ = atlas->revision;
    UploadTextureRGBA(this, tex_albedo_, atlas->albedo, true);
    UploadTextureRGBA(this, tex_normal_, atlas->normal, true);
    UploadTextureRGBA(this, tex_material_, atlas->material, false);
}

void Controller3DGLViewport::paintGL() {
    if (!gl_available_ || !gl_initialized_ || !renderer_ || !mesh_prog_ || !bg_prog_) {
        return;
    }

    EnsureMeshUploaded();
    EnsureAtlasUploaded();
    if (opaque_count_ + translucent_count_ == 0) {
        return;
    }

    const qreal dpr = devicePixelRatioF();
    const float pw = std::max(1.0f, static_cast<float>(width() * dpr));
    const float ph = std::max(1.0f, static_cast<float>(height() * dpr));

    glEnable(GL_MULTISAMPLE);
    glClearColor(0.05f, 0.06f, 0.10f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    // 1. Studio radial backdrop + floor contact shadow
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);

    bg_prog_->bind();
    bg_prog_->setUniformValue("uResolution", QVector2D(pw, ph));
    bg_prog_->setUniformValue("uZoom", zoom_);
    glBindVertexArray(bg_vao_);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
    bg_prog_->release();

    // 2. 3D PBR Controller Passes
    const ControllerMesh& mesh = renderer_->GetMesh(style_);
    const EditionPalette pal = Controller3DRenderer::GetPalette(edition_, style_);

    std::array<PartTransform, static_cast<size_t>(PartId::Count)> part_tf{};
    Controller3DRenderer::ComputePartTransforms(mesh, anim_, part_tf);

    std::array<QMatrix4x4, 24> part_mats{};
    std::array<float, 24> pressed_arr{};
    for (size_t i = 0; i < part_mats.size(); ++i) {
        const auto& tf = part_tf[i];
        QMatrix4x4 m;
        if (!tf.identity) {
            m.translate(tf.pivot.x + tf.translate.x,
                        tf.pivot.y + tf.translate.y,
                        tf.pivot.z + tf.translate.z);
            const QMatrix4x4 r(
                tf.rot.m[0], tf.rot.m[1], tf.rot.m[2], 0.0f,
                tf.rot.m[3], tf.rot.m[4], tf.rot.m[5], 0.0f,
                tf.rot.m[6], tf.rot.m[7], tf.rot.m[8], 0.0f,
                0.0f, 0.0f, 0.0f, 1.0f);
            m = m * r;
            m.translate(-tf.pivot.x, -tf.pivot.y, -tf.pivot.z);
        }
        part_mats[i] = m;
        pressed_arr[i] = Controller3DRenderer::PartPressedAmount(static_cast<PartId>(i), anim_);
    }

    float cam_rx = rot_x_deg_ * kDegToRad;
    float cam_ry = rot_y_deg_ * kDegToRad;
    float cam_rz = 0.0f;
    if (anim_.apply_gyro_tilt) {
        cam_rx += std::clamp(anim_.gyro_euler.x * 0.5f, -0.6f, 0.6f);
        cam_rz += std::clamp(-anim_.gyro_euler.z * 0.5f, -0.6f, 0.6f);
    }
    const Mat3 vr = Mat3::RotX(cam_rx) * Mat3::RotY(cam_ry) * Mat3::RotZ(cam_rz);
    const float rumble_amp = (anim_.rumble_left + anim_.rumble_right) * 1.9f;

    QMatrix4x4 model(
        vr.m[0], vr.m[1], vr.m[2], rumble_amp * std::sin(anim_.rumble_phase * 47.0f),
        vr.m[3], vr.m[4], vr.m[5], rumble_amp * std::cos(anim_.rumble_phase * 53.0f),
        vr.m[6], vr.m[7], vr.m[8], 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f);

    const float focal = std::min(pw, ph) * 1.72f * std::clamp(zoom_, 0.65f, 1.8f);
    const float fov_deg = 2.0f * std::atan((ph * 0.5f) / std::max(1.0f, focal)) * (180.0f / kPi);
    QMatrix4x4 proj;
    proj.perspective(fov_deg, pw / ph, 20.0f, 1200.0f);
    QMatrix4x4 view;
    view.lookAt(QVector3D(0.0f, -6.0f, uploaded_cam_dist_),
                QVector3D(0.0f, -6.0f, 0.0f),
                QVector3D(0.0f, 1.0f, 0.0f));
    const QMatrix4x4 view_proj = proj * view;

    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glFrontFace(GL_CCW);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);

    mesh_prog_->bind();
    mesh_prog_->setUniformValue("uViewProj", view_proj);
    mesh_prog_->setUniformValue("uModel", model);
    mesh_prog_->setUniformValueArray("uPartMats", part_mats.data(), 24);
    mesh_prog_->setUniformValueArray("uPressed", pressed_arr.data(), 24, 1);
    mesh_prog_->setUniformValue("uHighlightPart", HighlightButtonToPartId(anim_));
    mesh_prog_->setUniformValue("uHighlightPulse", anim_.mapping_pulse);
    mesh_prog_->setUniformValue("uLedMask", static_cast<int>(anim_.player_led_mask));
    mesh_prog_->setUniformValue("uRumbleL", anim_.rumble_left);
    mesh_prog_->setUniformValue("uRumbleR", anim_.rumble_right);
    mesh_prog_->setUniformValue("uHomeLedColor", QVector3D(pal.home_led.x, pal.home_led.y, pal.home_led.z));
    mesh_prog_->setUniformValue("uShellOpacity", pal.shell_opacity);
    mesh_prog_->setUniformValue("uTranslucentShell", pal.translucent_shell ? 1 : 0);
    mesh_prog_->setUniformValue("uCamPos", QVector3D(0.0f, -6.0f, uploaded_cam_dist_));

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex_albedo_);
    mesh_prog_->setUniformValue("uAlbedoTex", 0);

    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, tex_normal_);
    mesh_prog_->setUniformValue("uNormalTex", 1);

    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, tex_material_);
    mesh_prog_->setUniformValue("uMaterialTex", 2);

    glBindVertexArray(mesh_vao_);
    if (opaque_count_ > 0) {
        glDrawElements(GL_TRIANGLES, opaque_count_, GL_UNSIGNED_INT, nullptr);
    }

    if (translucent_count_ > 0) {
        const auto offset = reinterpret_cast<const void*>(static_cast<uintptr_t>(opaque_count_) * sizeof(u32));
        if (pal.translucent_shell) {
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glDepthMask(GL_FALSE);
            glDrawElements(GL_TRIANGLES, translucent_count_, GL_UNSIGNED_INT, offset);
            glDepthMask(GL_TRUE);
            glDisable(GL_BLEND);
        } else {
            glDrawElements(GL_TRIANGLES, translucent_count_, GL_UNSIGNED_INT, offset);
        }
    }

    glBindVertexArray(0);
    mesh_prog_->release();
}

} // namespace Storm3D
