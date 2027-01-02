// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/configuration/controller_3d_gl_viewport.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

#include <QByteArray>
#include <QColor>
#include <QCoreApplication>
#include <QHideEvent>
#include <QMatrix4x4>
#include <QMetaObject>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObjectFormat>
#include <QPainter>
#include <QPaintEvent>
#include <QResizeEvent>
#include <QShowEvent>
#include <QSurfaceFormat>
#include <QTimer>
#include <QVector2D>
#include <QVector3D>

namespace Storm3D {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;

// GL_EXT_texture_filter_anisotropic / GL_ARB_texture_filter_anisotropic tokens
constexpr GLenum kGLTextureMaxAnisotropyExt = 0x84FE;
constexpr GLenum kGLMaxTextureMaxAnisotropyExt = 0x84FF;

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
uniform float uRotX;
uniform float uRotY;

void main() {
    vec2 p = vUV - vec2(0.5, 0.49);
    float aspect = uResolution.x / max(1.0, uResolution.y);
    vec2 ap = vec2(p.x * aspect, p.y);
    float r = length(ap);

    // Subtle photography cyclorama sweep
    vec3 center_col = vec3(0.115, 0.132, 0.195);
    vec3 edge_col = vec3(0.042, 0.050, 0.082);
    vec3 col = mix(center_col, edge_col, smoothstep(0.0, 0.80, r));
    col += vec3(0.024, 0.030, 0.048) * smoothstep(0.45, 0.0, abs(vUV.y - 0.62));

    // Camera yaw/pitch reactive studio floor contact shadow
    float yaw = radians(uRotY);
    float pitch = radians(uRotX);
    float zc = clamp(uZoom, 0.70, 1.35);
    float pitch_top = clamp(-sin(pitch), 0.0, 1.0);
    float yaw_width = mix(0.62, 1.0, abs(cos(yaw)));
    vec2 sh_center = vec2(0.5 + sin(yaw) * 0.025, mix(0.20, 0.30, pitch_top * 0.85));
    vec2 sh_rad = vec2(0.285 * zc * yaw_width, 0.082 * zc * mix(0.88, 1.45, pitch_top));
    vec2 sp = (vUV - sh_center) / max(vec2(0.01), sh_rad);
    float d2 = dot(sp, sp);
    if (d2 < 1.0) {
        float core = (1.0 - d2);
        float sh = core * core * mix(0.52, 0.40, pitch_top);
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

out vec3 vLocalPos;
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
    vLocalPos = local_p.xyz;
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
in vec3 vLocalPos;
in vec3 vCamPos;
in vec3 vNormal;
in vec3 vTangent;
in vec2 vUV;
flat in int vPart;
flat in int vRegion;
in float vAO;

uniform sampler2D uAlbedoTex;
uniform sampler2D uMaterialTex;

uniform float uPressed[24];
uniform int uHighlightPart;
uniform float uHighlightPulse;
uniform int uLedMask;
uniform float uRumbleL;
uniform float uRumbleR;
uniform vec3 uHomeLedColor;
uniform vec3 uShellBaseColor;
uniform float uShellOpacity;
uniform int uTranslucentShell;
uniform int uGlassPass;
uniform vec3 uCamPos;

out vec4 FragColor;

const float PI = 3.14159265359;

// Fast deterministic 3D value noise for fwidth-clamped object-space micro-grain
float Hash31(vec3 p) {
    p = fract(p * 0.1031);
    p += dot(p, p.yzx + 33.33);
    return fract((p.x + p.y) * p.z);
}

float ValueNoise3D(vec3 p) {
    vec3 i = floor(p);
    vec3 f = fract(p);
    vec3 u = f * f * (3.0 - 2.0 * f);
    float n000 = Hash31(i + vec3(0.0, 0.0, 0.0));
    float n100 = Hash31(i + vec3(1.0, 0.0, 0.0));
    float n010 = Hash31(i + vec3(0.0, 1.0, 0.0));
    float n110 = Hash31(i + vec3(1.0, 1.0, 0.0));
    float n001 = Hash31(i + vec3(0.0, 0.0, 1.0));
    float n101 = Hash31(i + vec3(1.0, 0.0, 1.0));
    float n011 = Hash31(i + vec3(0.0, 1.0, 1.0));
    float n111 = Hash31(i + vec3(1.0, 1.0, 1.0));
    float nx00 = mix(n000, n100, u.x);
    float nx10 = mix(n010, n110, u.x);
    float nx01 = mix(n001, n101, u.x);
    float nx11 = mix(n011, n111, u.x);
    return mix(mix(nx00, nx10, u.y), mix(nx01, nx11, u.y), u.z);
}

// Analytical 3D micro-grain gradient projected onto surface frame with AA suited to 1.0x zoom
vec2 EvalProceduralMicroBump(vec3 lp, float freq, float amp, float aniso_y) {
    vec3 fw = fwidth(lp);
    float pixel_foot = max(max(fw.x, fw.y), fw.z) * freq;
    float aa = 1.0 - smoothstep(0.45, 1.45, pixel_foot);
    if (aa <= 0.005) {
        return vec2(0.0);
    }
    vec3 sp = vec3(lp.x * freq, lp.y * freq * aniso_y, lp.z * freq);
    float eps = 0.22;
    float h0 = ValueNoise3D(sp);
    float hx = ValueNoise3D(sp + vec3(eps, 0.0, 0.0)) - h0;
    float hy = ValueNoise3D(sp + vec3(0.0, eps, 0.0)) - h0;
    float hz = ValueNoise3D(sp + vec3(0.0, 0.0, eps)) - h0;
    return vec2(hx + hz * 0.45, hy + hz * 0.25) * (amp * aa);
}

float D_GGX(float ndh, float rough) {
    float a = max(0.025, rough * rough);
    float a2 = a * a;
    float d = ndh * ndh * (a2 - 1.0) + 1.0;
    return a2 / (PI * d * d + 1e-5);
}

float G_Smith(float ndv, float ndl, float rough) {
    float r = rough + 1.0;
    float k = (r * r) * 0.125;
    float gv = ndv / (ndv * (1.0 - k) + k);
    float gl = ndl / (ndl * (1.0 - k) + k);
    return gv * gl;
}

vec3 F_Schlick(float cosT, vec3 f0) {
    float x = clamp(1.0 - cosT, 0.0, 1.0);
    float x2 = x * x;
    return f0 + (1.0 - f0) * (x2 * x2 * x);
}

vec3 F_SchlickRoughness(float cosT, vec3 f0, float rough) {
    float x = clamp(1.0 - cosT, 0.0, 1.0);
    float x2 = x * x;
    return f0 + (max(vec3(1.0 - rough), f0) - f0) * (x2 * x2 * x);
}

float ComputeSpecOcclusion(float ndv, float ao, float rough) {
    return clamp(pow(ndv + ao, exp2(-16.0 * rough - 1.0)) - 1.0 + ao, 0.0, 1.0);
}

// Split Diffuse Studio Irradiance (soft lightbox wrap without blowing out darks)
vec3 EvalStudioDiffuse(vec3 N) {
    float up_t = clamp(N.y * 0.5 + 0.5, 0.0, 1.0);
    vec3 sky_floor = mix(vec3(0.042, 0.048, 0.064), vec3(0.36, 0.39, 0.46), up_t);
    float warm_key = max(0.0, dot(N, normalize(vec3(-0.52, 0.62, 0.58))));
    float cool_fill = max(0.0, dot(N, normalize(vec3(0.76, 0.24, 0.58))));
    float back_rim = max(0.0, dot(N, normalize(vec3(0.04, 0.62, -0.78))));
    return sky_floor + vec3(0.24, 0.22, 0.19) * warm_key +
           vec3(0.11, 0.16, 0.24) * cool_fill +
           vec3(0.14, 0.17, 0.22) * back_rim;
}

// Roughness-filtered Specular Studio IBL with overhead rectangular softbox strip,
// warm key, cool fill, DARK negative-fill horizon band, and crisp back-top rim light
vec3 EvalStudioSpec(vec3 R, float rough) {
    float r_lin = clamp(rough, 0.03, 0.95);
    float r_blur = mix(0.025, 0.52, r_lin * r_lin);

    // Base studio cyclorama with soft front-upper studio card so metallic front-deck emblems
    // (Malzeno, Magnamalo, Pyra, Smash, Zonai) catch crisp highlights at default -6 deg view.
    // Negative-fill flags stay at lateral grazing angles (|R.x| > 0.65) for sculptural grip contrast.
    float up_t = smoothstep(-0.45, 0.72, R.y);
    vec3 env = mix(vec3(0.045, 0.052, 0.072), vec3(0.28, 0.31, 0.39), up_t);
    float front_card = smoothstep(0.15, 0.90, R.z) * smoothstep(-0.35, 0.28, R.y) * (1.0 - smoothstep(0.45, 0.92, abs(R.x)));
    env += vec3(0.86, 0.89, 0.96) * front_card * mix(0.82, 0.32, r_lin);
    float neg_side = smoothstep(0.58, 0.96, abs(R.x)) * exp(-(R.y * R.y) / mix(0.06, 0.20, r_lin));
    env = mix(env, vec3(0.015, 0.018, 0.026), neg_side * mix(0.88, 0.42, r_lin));

    // Overhead rectangular softbox light strip on ceiling plane y = +1
    if (R.y > 0.04) {
        vec2 ceil_p = R.xz / max(0.08, R.y);
        vec2 half_box = vec2(1.18, 0.38);
        vec2 d_box = abs(ceil_p - vec2(0.0, 0.14)) - half_box;
        float dist_box = length(max(d_box, vec2(0.0))) + min(max(d_box.x, d_box.y), 0.0);
        float soft_edge = mix(0.05, 0.95, r_lin);
        float strip = 1.0 - smoothstep(-soft_edge * 0.25, soft_edge, dist_box);
        float strip_gain = mix(2.55, 0.58, r_lin);
        env += vec3(0.98, 0.99, 1.02) * strip * strip_gain * smoothstep(0.04, 0.24, R.y);
    }

    // Warm left-front key softbox
    vec3 key_dir = normalize(vec3(-0.52, 0.62, 0.58));
    float key_lobe = smoothstep(0.96 - r_blur * 1.15, 0.995 - r_blur * 0.15, dot(R, key_dir));
    env += vec3(1.65, 1.54, 1.38) * key_lobe * mix(1.0, 0.36, r_lin);

    // Cool right-front fill card
    vec3 fill_dir = normalize(vec3(0.76, 0.24, 0.58));
    float fill_lobe = smoothstep(0.93 - r_blur * 1.10, 0.992 - r_blur * 0.15, dot(R, fill_dir));
    env += vec3(0.58, 0.82, 1.24) * fill_lobe * mix(0.95, 0.35, r_lin);

    // Crisp back-top rim strip carving out shoulder contours & thumbstick crowns
    vec3 rim_dir = normalize(vec3(0.04, 0.64, -0.76));
    float rim_lobe = smoothstep(0.92 - r_blur * 1.05, 0.992 - r_blur * 0.12, dot(R, rim_dir));
    env += vec3(1.45, 1.68, 2.15) * rim_lobe * mix(1.15, 0.42, r_lin);

    return env;
}

vec3 ACESFilmic(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

void main() {
    // tex_albedo_ is uploaded as GL_SRGB8_ALPHA8 -> already decoded to true linear RGB!
    vec3 albedo = texture(uAlbedoTex, vUV).rgb;
    vec4 mat_samp = texture(uMaterialTex, vUV);
    float rough = clamp(mat_samp.r, 0.04, 0.95);
    float metallic = clamp(mat_samp.g, 0.0, 1.0);
    float clearcoat = clamp(mat_samp.b, 0.0, 1.0);

    vec3 N0 = normalize(vNormal);
    vec3 T0 = normalize(vTangent - N0 * dot(N0, vTangent));
    vec3 B0 = cross(N0, T0);

    // Region-specific authentic CMF profiles + fwidth-clamped procedural object-space micro-grain
    vec2 micro_grad = vec2(0.0);
    float grain_r = ValueNoise3D(vLocalPos * 2.4);
    float fine_grain = ValueNoise3D(vLocalPos * 7.5);
    float micro_ao = 1.0;
    bool is_elastomer_grip = false;
    bool is_acrylic_btn = (vRegion >= 5 && vRegion <= 10);

    if (vRegion == 1 || vRegion == 2) {
        // Diamond / pebble elastomer palm grips (keep satin/glossy clearcoat for rigid/pearl shells)
        if (mat_samp.r >= 0.45) {
            is_elastomer_grip = true;
            vec3 rot_p = vec3(vLocalPos.x * 0.707 + vLocalPos.y * 0.707,
                              -vLocalPos.x * 0.707 + vLocalPos.y * 0.707,
                              vLocalPos.z);
            micro_grad = EvalProceduralMicroBump(rot_p, 2.25, 0.34, 1.0);
            float diam = abs(sin(rot_p.x * 3.1) * sin(rot_p.y * 3.1));
            float fw_d = max(max(fwidth(vLocalPos.x), fwidth(vLocalPos.y)), fwidth(vLocalPos.z));
            float aa_d = 1.0 - smoothstep(0.35, 1.25, fw_d * 2.10);
            float cavity = mix(0.55, 0.40 * grain_r + 0.60 * diam, aa_d);
            rough = clamp(mix(0.42, 0.64, cavity), 0.42, 0.64);
            micro_ao = mix(0.84, 1.0, cavity);
            clearcoat = max(clearcoat, 0.22);
        }
    } else if (vRegion == 15) {
        // Fine rubber thumbstick cap stipple + concentric knurl ridge shading (rough 0.74..0.88)
        float rad = length(vLocalPos.xy);
        float ring = sin(rad * 14.0) * 0.5 + 0.5;
        micro_grad = EvalProceduralMicroBump(vLocalPos, 3.20, 0.28, 1.0);
        rough = clamp(mix(0.74, 0.88, 0.65 * grain_r + 0.35 * ring), 0.74, 0.88);
        micro_ao = mix(0.86, 1.0, 0.55 * fine_grain + 0.45 * ring);
        metallic = 0.0;
        clearcoat = 0.05;
    } else if (vRegion == 0) {
        // Frosted polycarbonate micro-bead shell (rough 0.20..0.30 + deep satin clearcoat 0.65)
        micro_grad = EvalProceduralMicroBump(vLocalPos, 4.10, 0.075, 1.0);
        micro_ao = mix(0.95, 1.0, grain_r);
        if (metallic < 0.25 && mat_samp.r > 0.21) {
            rough = clamp(mix(0.20, 0.30, 0.6 * grain_r + 0.4 * fine_grain), 0.20, 0.30);
            clearcoat = max(clearcoat, 0.65);
        }
    } else if (is_acrylic_btn) {
        // Optical crystal-clear double-shot acrylic ABXY / Z caps with subtle subsurface richness
        rough = 0.035;
        metallic = 0.0;
        clearcoat = 1.0;
        albedo *= 1.04;
    } else if (vRegion == 4 || vRegion == 16 || vRegion == 28 || vRegion == 32) {
        // Anisotropic brushed directional metal (metallic 0.92, rough 0.18..0.29)
        micro_grad = EvalProceduralMicroBump(vLocalPos, 6.00, 0.095, 0.12);
        metallic = 0.92;
        float streak = ValueNoise3D(vec3(vLocalPos.x * 6.4, vLocalPos.y * 0.48, vLocalPos.z * 6.4));
        rough = clamp(mix(0.18, 0.29, streak), 0.18, 0.29);
        micro_ao = mix(0.90, 1.04, streak);
        clearcoat = 0.22;
        if (vRegion == 32) {
            // Warm machined brass internal standoffs
            albedo = vec3(0.78, 0.56, 0.18);
        }
    } else if (vRegion == 31) {
        // Subtle dark internal molded reinforcing ribs
        albedo = vec3(0.015, 0.016, 0.020);
        rough = 0.62;
        metallic = 0.0;
        clearcoat = 0.0;
    } else if (vRegion == 12 || vRegion == 17 || vRegion == 30 || vRegion == 11) {
        // Satin molded ABS (D-Pad, bumpers, triggers, dark system buttons)
        micro_grad = EvalProceduralMicroBump(vLocalPos, 4.20, 0.085, 1.0);
        micro_ao = mix(0.92, 1.0, fine_grain);
        clearcoat = max(clearcoat, 0.26);
    }
    albedo *= micro_ao;

    vec3 N = normalize(N0 + T0 * micro_grad.x + B0 * micro_grad.y);
    if (!gl_FrontFacing) {
        N = -N;
    }

    vec3 V = normalize(uCamPos - vCamPos);
    float ndv = max(0.001, dot(N, V));

    // Emissive regions: Home LED (23), Player LEDs 0..3 (24..27), active Rumble LRAs (20..21)
    bool is_led = false;
    vec3 led_rad = vec3(0.0);
    if (vRegion == 23) {
        is_led = true;
        led_rad = uHomeLedColor * 2.25;
    } else if (vRegion >= 24 && vRegion <= 27) {
        int bit = 1 << (vRegion - 24);
        if ((uLedMask & bit) != 0) {
            is_led = true;
            led_rad = vec3(0.0, 0.92, 0.62) * 2.20;
        }
    } else if (vRegion == 20 && uRumbleL > 0.05) {
        is_led = true;
        led_rad = mix(vec3(0.45), vec3(0.0, 0.85, 1.0), clamp(uRumbleL * 1.4, 0.0, 1.0)) * 1.85;
    } else if (vRegion == 21 && uRumbleR > 0.05) {
        is_led = true;
        led_rad = mix(vec3(0.45), vec3(1.0, 0.25, 0.72), clamp(uRumbleR * 1.4, 0.0, 1.0)) * 1.85;
    }

    if (is_led) {
        vec3 mapped = ACESFilmic(led_rad);
        FragColor = vec4(pow(mapped, vec3(1.0 / 2.2)), 1.0);
        return;
    }

    vec3 F0 = mix(vec3(0.042), albedo, metallic);
    vec3 l_dirs[3] = vec3[3](
        normalize(vec3(-0.52, 0.68, 0.78)),
        normalize(vec3(0.78, 0.24, 0.58)),
        normalize(vec3(0.04, 0.64, -0.76))
    );
    vec3 l_cols[3] = vec3[3](
        vec3(2.30, 2.22, 2.10),
        vec3(0.68, 0.90, 1.32),
        vec3(1.48, 1.70, 2.18)
    );

    vec3 direct_diff = vec3(0.0);
    vec3 direct_spec = vec3(0.0);
    vec3 cc_spec = vec3(0.0);
    float grip_luma = dot(albedo, vec3(0.2126, 0.7152, 0.0722));
    float wrap_strength = is_elastomer_grip ? mix(0.24, 0.03, clamp(grip_luma * 1.6, 0.0, 1.0)) : 0.0;
    for (int i = 0; i < 3; ++i) {
        vec3 L = l_dirs[i];
        float ndl_raw = dot(N, L);
        float ndl = max(0.0, ndl_raw);
        float ndl_diff = (wrap_strength > 0.0) ? max(0.0, (ndl_raw + wrap_strength) / (1.0 + wrap_strength)) : ndl;
        if (ndl > 0.0) {
            vec3 H = normalize(L + V);
            float ndh = max(0.0, dot(N, H));
            float vdh = max(0.0, dot(V, H));
            vec3 F = F_Schlick(vdh, F0);
            float D = D_GGX(ndh, rough);
            float G = G_Smith(ndv, ndl, rough);
            direct_spec += ((D * G * F) / (4.0 * ndv * ndl + 0.001)) * l_cols[i] * ndl;
            vec3 kd = (1.0 - F) * (1.0 - metallic) * albedo / PI;
            direct_diff += kd * l_cols[i] * ndl_diff;

            if (clearcoat > 0.05) {
                float cc_r = is_acrylic_btn ? 0.032 : 0.065;
                vec3 ccF = F_Schlick(vdh, vec3(0.048));
                float ccD = D_GGX(ndh, cc_r);
                float ccG = G_Smith(ndv, ndl, cc_r);
                cc_spec += ((ccD * ccG * ccF) / (4.0 * ndv * ndl + 0.001)) * l_cols[i] * ndl * clearcoat;
                if (is_acrylic_btn) {
                    // Secondary broader internal-refraction specular lobe on double-shot acrylic domes
                    float ccD2 = D_GGX(ndh, 0.14);
                    float ccG2 = G_Smith(ndv, ndl, 0.14);
                    cc_spec += ((ccD2 * ccG2 * ccF) / (4.0 * ndv * ndl + 0.001)) * l_cols[i] * ndl * 0.28;
                }
            }
        } else if (is_elastomer_grip && ndl_diff > 0.0) {
            // Soft wrap-diffuse rolloff sculpting smooth 3D palm curvature on elastomer grips
            vec3 kd_wrap = (1.0 - F0) * (1.0 - metallic) * albedo / PI;
            direct_diff += kd_wrap * l_cols[i] * ndl_diff * 0.85;
        }
    }

    vec3 R = reflect(-V, N);
    vec3 diff_ibl = EvalStudioDiffuse(N);
    vec3 spec_ibl = EvalStudioSpec(R, rough);
    vec3 F_env = F_SchlickRoughness(ndv, F0, rough);
    float spec_ao = ComputeSpecOcclusion(ndv, vAO, rough);

    vec3 body_lit = (direct_diff + albedo * (1.0 - metallic) * (1.0 - F_env) * diff_ibl * 0.85) * vAO;
    vec3 spec_lit = (direct_spec + spec_ibl * F_env * 0.82) * spec_ao;

    if (is_elastomer_grip) {
        // Subtle Fresnel microfiber rim without chalky pastel blow-out on white/silver grips
        float sheen_f = pow(clamp(1.0 - ndv, 0.0, 1.0), 3.6);
        spec_lit += mix(vec3(0.88, 0.92, 1.0), albedo * 1.05, 0.30) * sheen_f * 0.06 * spec_ao;
    }

    if (is_acrylic_btn) {
        // Subtle recessed optical depth inside crystal double-shot acrylic button caps
        body_lit *= mix(0.84, 1.04, smoothstep(0.15, 0.85, ndv));
    }

    if (clearcoat > 0.05) {
        float cc_r = is_acrylic_btn ? 0.032 : 0.065;
        vec3 cc_ibl = EvalStudioSpec(R, cc_r);
        vec3 cc_fres = F_Schlick(ndv, vec3(0.048));
        float cc_rim = is_acrylic_btn ? 1.45 : 0.85;
        spec_lit += (cc_spec + cc_ibl * cc_fres * cc_rim) * clearcoat * mix(0.65, 1.0, spec_ao);
        if (is_acrylic_btn) {
            vec3 cc_ibl2 = EvalStudioSpec(R, 0.15);
            spec_lit += cc_ibl2 * cc_fres * 0.30 * mix(0.65, 1.0, spec_ao);
        }
    }

    // Active button press & mapping highlight feedback (crisp Fresnel rim glow instead of washing out caps)
    float pressed = clamp(uPressed[vPart], 0.0, 1.0);
    if (pressed > 0.02) {
        float rim_press = pow(clamp(1.0 - ndv, 0.0, 1.0), 2.1);
        vec3 glow_col = vec3(0.08, 0.88, 1.0);
        spec_lit += glow_col * pressed * (0.35 + 1.05 * rim_press);
        body_lit = mix(body_lit, body_lit * 1.12 + glow_col * 0.12, pressed * 0.55);
    }
    if (vPart == uHighlightPart) {
        body_lit = mix(body_lit, vec3(1.0, 0.72, 0.08), uHighlightPulse * 0.72);
    }

    // 2-Pass Premultiplied Beer-Lambert Translucent Smoked Polycarbonate Shading
    if (uTranslucentShell != 0 && vRegion == 0 && uGlassPass > 0) {
        // Detect opaque silkscreen graphics via color delta OR dedicated metallic/ink channel
        float ink_delta = length(albedo - uShellBaseColor);
        float metal_ink = smoothstep(0.35, 0.72, metallic);
        float ink_mask = max(smoothstep(0.032, 0.16, ink_delta), metal_ink);

        // Optical path thickness increases toward grazing shell fillets (Beer-Lambert transmittance)
        float inv_ndv = 1.0 / max(0.32, ndv);
        float density = -log(max(0.06, 1.0 - clamp(uShellOpacity, 0.25, 0.94)));
        float beer_alpha = clamp(1.0 - exp(-density * mix(0.84, 1.18, clamp(inv_ndv - 1.0, 0.0, 1.5))), 0.36, 0.94);

        if (uGlassPass == 1) {
            // Pass 1 (GL_FRONT culled -> interior back wall): subtle smoked absorption + faint inner reflection
            float back_a = clamp(beer_alpha * 0.36, 0.12, 0.42) * (1.0 - ink_mask * 0.68);
            vec3 back_srgb = pow(ACESFilmic(body_lit * 0.62 + spec_lit * 0.16), vec3(1.0 / 2.2));
            FragColor = vec4(back_srgb * back_a, back_a);
            return;
        } else {
            // Pass 2 (GL_BACK culled -> front outer surface):
            // Premultiplied alpha (GL_ONE, GL_ONE_MINUS_SRC_ALPHA) keeps front specular/clearcoat 100% crisp!
            float out_a = mix(beer_alpha, 0.96, ink_mask);
            vec3 body_srgb = pow(ACESFilmic(body_lit), vec3(1.0 / 2.2));
            vec3 spec_srgb = pow(ACESFilmic(spec_lit), vec3(1.0 / 2.2));
            vec3 premul = clamp(body_srgb * out_a + spec_srgb, 0.0, 1.0);
            FragColor = vec4(premul, out_a);
            return;
        }
    }

    vec3 mapped = ACESFilmic(body_lit + spec_lit);
    vec3 srgb = pow(mapped, vec3(1.0 / 2.2));
    FragColor = vec4(srgb, 1.0);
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

void UploadTexture2D(QOpenGLFunctions_3_3_Core* gl, GLuint tex, const QImage& img,
                     GLint internal_fmt, bool use_mipmaps, bool aniso_supported, float aniso_level) {
    gl->glBindTexture(GL_TEXTURE_2D, tex);
    gl->glTexImage2D(GL_TEXTURE_2D, 0, internal_fmt, img.width(), img.height(), 0,
                     GL_RGBA, GL_UNSIGNED_BYTE, img.constBits());
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                        use_mipmaps ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    if (use_mipmaps) {
        gl->glGenerateMipmap(GL_TEXTURE_2D);
        if (aniso_supported && aniso_level > 1.0f) {
            gl->glTexParameterf(GL_TEXTURE_2D, kGLTextureMaxAnisotropyExt, aniso_level);
        }
    }
}

} // namespace

Controller3DGLViewport::Controller3DGLViewport(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_OpaquePaintEvent);
}

Controller3DGLViewport::~Controller3DGLViewport() {
    CleanupGL();
}

void Controller3DGLViewport::FailGL() {
    CleanupGL();
    if (gl_available_) {
        gl_available_ = false;
        // Never emit synchronously inside paintEvent() where slot calls hide()/update().
        QMetaObject::invokeMethod(this, [this]() { emit glUnavailable(); }, Qt::QueuedConnection);
    }
}

void Controller3DGLViewport::CleanupGL() {
    const bool shutting_down = QCoreApplication::closingDown();
    if (!shutting_down && gl_context_ && gl_context_->isValid() && offscreen_surface_ &&
        offscreen_surface_->isValid() && gl_initialized_) {
        if (gl_context_->makeCurrent(offscreen_surface_.get())) {
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glFinish();
            msaa_fbo_.reset();
            resolve_fbo_.reset();
            if (mesh_vao_) glDeleteVertexArrays(1, &mesh_vao_);
            if (mesh_vbo_) glDeleteBuffers(1, &mesh_vbo_);
            if (mesh_ibo_) glDeleteBuffers(1, &mesh_ibo_);
            if (bg_vao_) glDeleteVertexArrays(1, &bg_vao_);
            if (bg_vbo_) glDeleteBuffers(1, &bg_vbo_);
            if (tex_albedo_) glDeleteTextures(1, &tex_albedo_);
            if (tex_material_) glDeleteTextures(1, &tex_material_);
            mesh_vao_ = mesh_vbo_ = mesh_ibo_ = 0;
            bg_vao_ = bg_vbo_ = 0;
            tex_albedo_ = tex_material_ = 0;
            mesh_prog_.reset();
            bg_prog_.reset();
            gl_context_->doneCurrent();
        } else {
            // Do NOT destroy GL objects without a valid current context (nvoglv64.dll AV guard).
            (void)msaa_fbo_.release();
            (void)resolve_fbo_.release();
            (void)mesh_prog_.release();
            (void)bg_prog_.release();
            mesh_vao_ = mesh_vbo_ = mesh_ibo_ = 0;
            bg_vao_ = bg_vbo_ = 0;
            tex_albedo_ = tex_material_ = 0;
        }
    } else {
        (void)msaa_fbo_.release();
        (void)resolve_fbo_.release();
        (void)mesh_prog_.release();
        (void)bg_prog_.release();
        mesh_vao_ = mesh_vbo_ = mesh_ibo_ = 0;
        bg_vao_ = bg_vbo_ = 0;
        tex_albedo_ = tex_material_ = 0;
    }
    gl_initialized_ = false;
    gl_attempted_ = false;
    use_msaa_fbo_ = false;
    fbo_size_ = QSize(0, 0);
    // Reset uploaded mesh/atlas state so re-entering the tab uploads fresh GL objects to the new context!
    uploaded_style_ = Core::HID::NpadStyleIndex::None;
    uploaded_atlas_rev_ = 0;
    opaque_count_ = 0;
    internal_count_ = 0;
    translucent_count_ = 0;
    // Disconnect aboutToBeDestroyed before resetting to prevent re-entrant CleanupGL().
    if (gl_context_) {
        gl_context_->disconnect(this);
    }
    if (auto* app = QCoreApplication::instance()) {
        app->disconnect(this);
    }
    // Destroy QOpenGLContext strictly BEFORE QOffscreenSurface
    gl_context_.reset();
    offscreen_surface_.reset();
}

void Controller3DGLViewport::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (gl_available_ && !gl_initialized_ && !gl_attempted_) {
        QTimer::singleShot(0, this, [this]() {
            if (isVisible() && gl_available_ && !gl_initialized_) {
                if (EnsureGLInitialized()) {
                    frame_dirty_ = true;
                    update();
                }
            }
        });
    }
}

void Controller3DGLViewport::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    // Free offscreen WGL context when switching away from Player tab to cut nvoglv64.dll contention.
    if (gl_initialized_) {
        CleanupGL();
    }
}

void Controller3DGLViewport::SetState(Controller3DRenderer* renderer,
                                      Core::HID::NpadStyleIndex style,
                                      ControllerEdition edition,
                                      float rot_x_deg,
                                      float rot_y_deg,
                                      float zoom,
                                      const ControllerAnimState& anim) {
    if (state_initialized_ &&
        renderer_ == renderer &&
        style_ == style &&
        edition_ == edition &&
        std::fabs(rot_x_deg_ - rot_x_deg) <= 0.0005f &&
        std::fabs(rot_y_deg_ - rot_y_deg) <= 0.0005f &&
        std::fabs(zoom_ - zoom) <= 0.0005f &&
        anim_.NearlyEquals(anim)) {
        return;
    }

    renderer_ = renderer;
    style_ = style;
    edition_ = edition;
    rot_x_deg_ = rot_x_deg;
    rot_y_deg_ = rot_y_deg;
    zoom_ = zoom;
    anim_ = anim;
    state_initialized_ = true;
    frame_dirty_ = true;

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

bool Controller3DGLViewport::EnsureGLInitialized() {
    if (gl_initialized_) {
        return true;
    }
    if (!gl_available_ || gl_attempted_) {
        return false;
    }
    gl_attempted_ = true;

    // Request OpenGL 3.3 Core without requiring MSAA on the offscreen surface itself;
    // MSAA is allocated safely on msaa_fbo_ with graceful fallback to samples=0.
    QSurfaceFormat fmt;
    fmt.setRenderableType(QSurfaceFormat::OpenGL);
    fmt.setVersion(3, 3);
    fmt.setProfile(QSurfaceFormat::CoreProfile);
    fmt.setDepthBufferSize(24);
    fmt.setAlphaBufferSize(8);

    offscreen_surface_ = std::make_unique<QOffscreenSurface>();
    offscreen_surface_->setFormat(fmt);
    offscreen_surface_->create();
    if (!offscreen_surface_->isValid()) {
        FailGL();
        return false;
    }

    gl_context_ = std::make_unique<QOpenGLContext>();
    gl_context_->setFormat(fmt);
    if (!gl_context_->create() || gl_context_->isOpenGLES()) {
        FailGL();
        return false;
    }
    QObject::connect(gl_context_.get(), &QOpenGLContext::aboutToBeDestroyed, this,
                     [this]() { CleanupGL(); });
    if (auto* app = QCoreApplication::instance()) {
        QObject::connect(app, &QCoreApplication::aboutToQuit, this,
                         &Controller3DGLViewport::CleanupGL, Qt::UniqueConnection);
    }

    if (!gl_context_->makeCurrent(offscreen_surface_.get())) {
        FailGL();
        return false;
    }

    const QSurfaceFormat actual = gl_context_->format();
    if (actual.majorVersion() < 3 || (actual.majorVersion() == 3 && actual.minorVersion() < 3)) {
        gl_context_->doneCurrent();
        FailGL();
        return false;
    }

    if (!initializeOpenGLFunctions() || !BuildShaders()) {
        gl_context_->doneCurrent();
        FailGL();
        return false;
    }

    aniso_supported_ =
        gl_context_->hasExtension(QByteArrayLiteral("GL_EXT_texture_filter_anisotropic")) ||
        gl_context_->hasExtension(QByteArrayLiteral("GL_ARB_texture_filter_anisotropic"));
    if (aniso_supported_) {
        GLfloat max_aniso = 1.0f;
        glGetFloatv(kGLMaxTextureMaxAnisotropyExt, &max_aniso);
        max_anisotropy_ = std::clamp(static_cast<float>(max_aniso), 1.0f, 8.0f);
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
    glGenTextures(1, &tex_material_);

    gl_initialized_ = true;
    gl_context_->doneCurrent();
    return true;
}

bool Controller3DGLViewport::EnsureFBOs(int pw, int ph) {
    const QSize target(pw, ph);
    if (fbo_size_ == target && resolve_fbo_ && resolve_fbo_->isValid() &&
        (!use_msaa_fbo_ || (msaa_fbo_ && msaa_fbo_->isValid()))) {
        return true;
    }

    msaa_fbo_.reset();
    resolve_fbo_.reset();
    use_msaa_fbo_ = false;
    fbo_size_ = QSize(0, 0);

    GLint max_samples = 0;
    glGetIntegerv(GL_MAX_SAMPLES, &max_samples);
    if (max_samples >= 2) {
        QOpenGLFramebufferObjectFormat msaa_fmt;
        msaa_fmt.setAttachment(QOpenGLFramebufferObject::Depth);
        msaa_fmt.setSamples(std::min<int>(4, static_cast<int>(max_samples)));
        msaa_fmt.setInternalTextureFormat(GL_RGBA8);
        auto try_msaa = std::make_unique<QOpenGLFramebufferObject>(target, msaa_fmt);

        QOpenGLFramebufferObjectFormat res_fmt;
        res_fmt.setAttachment(QOpenGLFramebufferObject::NoAttachment);
        res_fmt.setSamples(0);
        res_fmt.setInternalTextureFormat(GL_RGBA8);
        auto try_res = std::make_unique<QOpenGLFramebufferObject>(target, res_fmt);

        if (try_msaa->isValid() && try_res->isValid()) {
            msaa_fbo_ = std::move(try_msaa);
            resolve_fbo_ = std::move(try_res);
            use_msaa_fbo_ = true;
            fbo_size_ = target;
            return true;
        }
    }

    // Graceful fallback to single-sampled offscreen FBO (samples = 0)
    QOpenGLFramebufferObjectFormat fallback_fmt;
    fallback_fmt.setAttachment(QOpenGLFramebufferObject::Depth);
    fallback_fmt.setSamples(0);
    fallback_fmt.setInternalTextureFormat(GL_RGBA8);
    resolve_fbo_ = std::make_unique<QOpenGLFramebufferObject>(target, fallback_fmt);
    if (!resolve_fbo_ || !resolve_fbo_->isValid()) {
        resolve_fbo_.reset();
        return false;
    }
    fbo_size_ = target;
    return true;
}

void Controller3DGLViewport::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    frame_dirty_ = true;
}

void Controller3DGLViewport::EnsureMeshUploaded() {
    if (!renderer_) return;
    if (uploaded_style_ == style_ && (opaque_count_ + internal_count_ + translucent_count_) > 0) {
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

    const size_t total_tris =
        mesh.opaque_tris.size() + mesh.internal_tris.size() + mesh.translucent_tris.size();
    std::vector<u32> indices;
    indices.reserve(total_tris * 3);
    for (const auto& t : mesh.opaque_tris) {
        indices.push_back(t.i0);
        indices.push_back(t.i1);
        indices.push_back(t.i2);
    }
    opaque_count_ = static_cast<GLsizei>(mesh.opaque_tris.size() * 3);
    for (const auto& t : mesh.internal_tris) {
        indices.push_back(t.i0);
        indices.push_back(t.i1);
        indices.push_back(t.i2);
    }
    internal_count_ = static_cast<GLsizei>(mesh.internal_tris.size() * 3);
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
    // Albedo uploaded as GL_SRGB8_ALPHA8 with mipmaps + 8x anisotropic filtering
    UploadTexture2D(this, tex_albedo_, atlas->albedo, GL_SRGB8_ALPHA8,
                    true, aniso_supported_, max_anisotropy_);
    // Material uploaded as linear GL_RGBA8 with mipmaps + anisotropic filtering
    UploadTexture2D(this, tex_material_, atlas->material, GL_RGBA8,
                    true, aniso_supported_, max_anisotropy_);
}

bool Controller3DGLViewport::RenderOffscreen(int pw, int ph) {
    if (!gl_available_ || !renderer_) {
        return false;
    }
    if (!EnsureGLInitialized()) {
        return false;
    }
    if (!gl_context_ || !offscreen_surface_ || !mesh_prog_ || !bg_prog_) {
        FailGL();
        return false;
    }
    if (!gl_context_->makeCurrent(offscreen_surface_.get())) {
        FailGL();
        return false;
    }

    bool fbo_failed = false;
    {
        struct ContextGuard {
            QOpenGLContext* ctx;
            ~ContextGuard() {
                if (ctx) {
                    ctx->doneCurrent();
                }
            }
        } guard{gl_context_.get()};

        if (!EnsureFBOs(pw, ph)) {
            fbo_failed = true;
        } else {
            EnsureMeshUploaded();
            EnsureAtlasUploaded();
            if (opaque_count_ + internal_count_ + translucent_count_ == 0) {
                return false;
            }

            QOpenGLFramebufferObject* render_fbo =
                use_msaa_fbo_ ? msaa_fbo_.get() : resolve_fbo_.get();
            if (!render_fbo || !render_fbo->bind()) {
                fbo_failed = true;
            } else {
                const float fpw = static_cast<float>(pw);
                const float fph = static_cast<float>(ph);

                glViewport(0, 0, pw, ph);
                if (use_msaa_fbo_) {
                    glEnable(GL_MULTISAMPLE);
                } else {
                    glDisable(GL_MULTISAMPLE);
                }
                glClearColor(0.045f, 0.052f, 0.085f, 1.0f);
                glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

                // 1. Studio cyclorama backdrop + yaw/pitch reactive floor contact shadow
                glDisable(GL_DEPTH_TEST);
                glDepthMask(GL_FALSE);
                glDisable(GL_CULL_FACE);
                glDisable(GL_BLEND);

                bg_prog_->bind();
                bg_prog_->setUniformValue("uResolution", QVector2D(fpw, fph));
                bg_prog_->setUniformValue("uZoom", zoom_);
                bg_prog_->setUniformValue("uRotX", rot_x_deg_);
                bg_prog_->setUniformValue("uRotY", rot_y_deg_);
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
                    pressed_arr[i] =
                        Controller3DRenderer::PartPressedAmount(static_cast<PartId>(i), anim_);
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

                const float focal = std::min(fpw, fph) * 1.72f * std::clamp(zoom_, 0.65f, 1.8f);
                const float fov_deg =
                    2.0f * std::atan((fph * 0.5f) / std::max(1.0f, focal)) * (180.0f / kPi);
                QMatrix4x4 proj;
                proj.perspective(fov_deg, fpw / fph, 20.0f, 1200.0f);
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
                mesh_prog_->setUniformValue(
                    "uHomeLedColor", QVector3D(pal.home_led.x, pal.home_led.y, pal.home_led.z));
                mesh_prog_->setUniformValue(
                    "uShellBaseColor", QVector3D(pal.shell.x, pal.shell.y, pal.shell.z));
                mesh_prog_->setUniformValue("uShellOpacity", pal.shell_opacity);
                mesh_prog_->setUniformValue("uTranslucentShell", pal.translucent_shell ? 1 : 0);
                mesh_prog_->setUniformValue("uGlassPass", 0);
                mesh_prog_->setUniformValue("uCamPos", QVector3D(0.0f, -6.0f, uploaded_cam_dist_));

                glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, tex_albedo_);
                mesh_prog_->setUniformValue("uAlbedoTex", 0);

                glActiveTexture(GL_TEXTURE1);
                glBindTexture(GL_TEXTURE_2D, tex_material_);
                mesh_prog_->setUniformValue("uMaterialTex", 1);

                glBindVertexArray(mesh_vao_);

                // Pass A: Opaque external body parts (grips, controls, sticks, buttons, triggers)
                if (opaque_count_ > 0) {
                    glDrawElements(GL_TRIANGLES, opaque_count_, GL_UNSIGNED_INT, nullptr);
                }

                // Pass B: Internal PCB, ribs, brass standoffs & grip LRAs ONLY when translucent
                if (pal.translucent_shell && internal_count_ > 0) {
                    const auto internal_off = reinterpret_cast<const void*>(
                        static_cast<uintptr_t>(opaque_count_) * sizeof(u32));
                    glDrawElements(GL_TRIANGLES, internal_count_, GL_UNSIGNED_INT, internal_off);
                }

                // Pass C: Polycarbonate central shell (2-pass Beer-Lambert glass if translucent)
                if (translucent_count_ > 0) {
                    const auto shell_off = reinterpret_cast<const void*>(
                        static_cast<uintptr_t>(opaque_count_ + internal_count_) * sizeof(u32));
                    if (pal.translucent_shell) {
                        glEnable(GL_BLEND);
                        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
                        glDepthMask(GL_FALSE);

                        // Glass pass 1: back-face smoked absorption
                        mesh_prog_->setUniformValue("uGlassPass", 1);
                        glCullFace(GL_FRONT);
                        glDrawElements(GL_TRIANGLES, translucent_count_, GL_UNSIGNED_INT, shell_off);

                        // Glass pass 2: front-face premultiplied Beer-Lambert + crisp clearcoat
                        mesh_prog_->setUniformValue("uGlassPass", 2);
                        glCullFace(GL_BACK);
                        glDrawElements(GL_TRIANGLES, translucent_count_, GL_UNSIGNED_INT, shell_off);

                        glDepthMask(GL_TRUE);
                        glDisable(GL_BLEND);
                        mesh_prog_->setUniformValue("uGlassPass", 0);
                    } else {
                        glDrawElements(GL_TRIANGLES, translucent_count_, GL_UNSIGNED_INT, shell_off);
                    }
                }

                glBindVertexArray(0);
                mesh_prog_->release();
                render_fbo->release();

                if (use_msaa_fbo_) {
                    QOpenGLFramebufferObject::blitFramebuffer(
                        resolve_fbo_.get(), msaa_fbo_.get(), GL_COLOR_BUFFER_BIT, GL_NEAREST);
                }

                QImage img = resolve_fbo_->toImage(true);
                if (img.isNull()) {
                    fbo_failed = true;
                } else {
                    cached_frame_ = std::move(img);
                    frame_dirty_ = false;
                }
            }
        }
    }

    if (fbo_failed) {
        FailGL();
        return false;
    }
    return true;
}

void Controller3DGLViewport::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event);
    if (width() <= 0 || height() <= 0) {
        return;
    }

    const qreal dpr = devicePixelRatioF();
    const int pw = std::clamp(static_cast<int>(std::lround(width() * dpr)), 64, 1920);
    const int ph = std::clamp(static_cast<int>(std::lround(height() * dpr)), 64, 1280);

    // Zero GPU/CPU work when idle: render offscreen ONLY once initialized via showEvent()
    if (gl_available_ && gl_initialized_ && renderer_ &&
        (frame_dirty_ || cached_frame_.isNull() || fbo_size_.width() != pw ||
         fbo_size_.height() != ph)) {
        RenderOffscreen(pw, ph);
    }

    QPainter p(this);
    if (!cached_frame_.isNull()) {
        p.setRenderHint(QPainter::SmoothPixmapTransform,
                        cached_frame_.width() != static_cast<int>(std::lround(width() * dpr)));
        p.drawImage(rect(), cached_frame_);
    } else {
        p.fillRect(rect(), QColor(11, 13, 22));
    }
}

} // namespace Storm3D
