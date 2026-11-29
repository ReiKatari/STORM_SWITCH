// SPDX-FileCopyrightText: Copyright 2026 STORM TEAM / Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#version 450

layout (location = 0) in vec2 frag_tex_coord;
layout (location = 0) out vec4 out_color;

layout (binding = 0) uniform sampler2D color_texture;
layout (binding = 1) uniform sampler2D depth_texture;

struct ScreenRectVertex {
    vec2 position;
    vec2 tex_coord;
};

layout (push_constant) uniform PushConstants {
    mat4 modelview_matrix;
    ScreenRectVertex vertices[4];
};

// Packed fields unpacked cleanly:
// depth_params = vec4(modelview_matrix[0].zw, modelview_matrix[1].zw)
// modelview_matrix[2].y = elapsed_sec, modelview_matrix[2].zw = out_size (w, h)

float GetLuma(vec3 c) {
    return dot(c, vec3(0.299, 0.587, 0.114));
}

float SampleRawDepth(vec2 uv) {
    return texture(depth_texture, clamp(uv, vec2(0.002), vec2(0.998))).r;
}

bool DetectReverseZ() {
    float z_sky_c = SampleRawDepth(vec2(0.5, 0.10));
    float z_sky_l = SampleRawDepth(vec2(0.10, 0.18));
    float z_sky_r = SampleRawDepth(vec2(0.90, 0.18));
    float z_fg    = SampleRawDepth(vec2(0.5, 0.72));
    float z_ctr   = SampleRawDepth(vec2(0.5, 0.50));
    float sky_avg = (z_sky_c + z_sky_l + z_sky_r) * (1.0 / 3.0);
    float fg_max  = max(z_fg, z_ctr);
    return (sky_avg < 0.12) && (fg_max > sky_avg + 0.02);
}

// Convert hardware Z to perceptual nearness in [0..1] where 1.0 = near foreground, 0.0 = far sky.
// Also estimates ui_pin in [0..1] so crisp 2D HUD / text elements stay pinned to screen glass.
void EvaluateHybridDepth(vec2 uv, vec2 inv_res, bool has_real_depth, bool reverse_z,
                         out float out_depth, out float ui_pin) {
    vec3 cC = texture(color_texture, uv).rgb;
    vec3 cL = texture(color_texture, clamp(uv - vec2(inv_res.x * 2.0, 0.0), vec2(0.0), vec2(1.0))).rgb;
    vec3 cR = texture(color_texture, clamp(uv + vec2(inv_res.x * 2.0, 0.0), vec2(0.0), vec2(1.0))).rgb;
    vec3 cU = texture(color_texture, clamp(uv - vec2(0.0, inv_res.y * 2.0), vec2(0.0), vec2(1.0))).rgb;
    vec3 cD = texture(color_texture, clamp(uv + vec2(0.0, inv_res.y * 2.0), vec2(0.0), vec2(1.0))).rgb;

    float local_edge = length(cR - cL) + length(cD - cU);

    // Perceptual multi-cue depth prior (vertical ground-to-sky + center-foreground + luma/chroma cues)
    float luma = GetLuma(cC);
    float max_ch = max(cC.r, max(cC.g, cC.b));
    float min_ch = min(cC.r, min(cC.g, cC.b));
    float chroma = max_ch - min_ch;
    float center_focus = 1.0 - smoothstep(0.08, 0.72, abs(uv.x - 0.5));
    float ground_bias = smoothstep(0.10, 0.92, uv.y);
    float heur_depth = clamp(ground_bias * 0.54 + center_focus * 0.20 + luma * 0.14 + chroma * 0.18 + min(local_edge, 0.5) * 0.10, 0.0, 1.0);

    ui_pin = 0.0;

    if (has_real_depth) {
        float d0 = SampleRawDepth(uv);
        float d1 = SampleRawDepth(uv + vec2(inv_res.x * 3.0, 0.0));
        float d2 = SampleRawDepth(uv - vec2(inv_res.x * 3.0, 0.0));
        float d3 = SampleRawDepth(uv + vec2(0.0, inv_res.y * 3.0));
        float d4 = SampleRawDepth(uv - vec2(0.0, inv_res.y * 3.0));

        float near_raw = reverse_z ? d0 : (1.0 - d0);
        // Hyperbolic contrast expansion so foreground characters vs mid/far scenery pop cleanly
        float curved = pow(clamp(near_raw, 0.0, 1.0), 0.35);
        // Edge-preserving stabilization around depth silhouettes
        float d_nb = reverse_z
            ? max(max(d1, d2), max(d3, d4))
            : (1.0 - min(min(d1, d2), min(d3, d4)));
        float nb_curved = pow(clamp(d_nb, 0.0, 1.0), 0.35);
        float diff_nb = abs(curved - nb_curved);
        float smooth_real = mix(curved, (curved + nb_curved) * 0.5, 1.0 - smoothstep(0.04, 0.18, diff_nb));

        // 2D UI / HUD / Subtitle detector: HUD sits on exact cleared near/far depth with sharp color edges
        bool flat_ui_z = (d0 <= 0.0005 || d0 >= 0.9995);
        float edge_hud = smoothstep(0.14, 0.55, local_edge);
        if (flat_ui_z) {
            ui_pin = mix(0.45, 1.0, edge_hud);
        }

        // Blend subtle perceptual prior in flat depth sky/water regions so nothing ever looks cardboard-flat
        out_depth = mix(smooth_real, heur_depth, 0.12);
    } else {
        // Soft edge-aware smoothing on heuristic depth + light corner HUD guard
        bool hud_margin = (uv.y < 0.09 || uv.y > 0.87) && (local_edge > 0.22);
        ui_pin = hud_margin ? 0.82 : 0.0;
        out_depth = heur_depth;
    }
}

float FastDepth(vec2 uv, bool has_real_depth, bool reverse_z) {
    if (has_real_depth) {
        float d0 = SampleRawDepth(uv);
        float near_raw = reverse_z ? d0 : (1.0 - d0);
        return clamp(pow(clamp(near_raw, 0.0, 1.0), 0.35), 0.0, 1.0);
    }
    vec3 c = texture(color_texture, clamp(uv, vec2(0.0), vec2(1.0))).rgb;
    float luma = GetLuma(c);
    float chroma = max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b));
    float center_focus = 1.0 - smoothstep(0.08, 0.72, abs(uv.x - 0.5));
    float ground_bias = smoothstep(0.10, 0.92, uv.y);
    return clamp(ground_bias * 0.54 + center_focus * 0.20 + luma * 0.14 + chroma * 0.18, 0.0, 1.0);
}

// 6-step front-to-back occlusion-aware parallax resolver (zero foreground halos, crisp silhouettes)
vec3 ResolveParallaxColor(vec2 base_uv, vec2 shift_vec, float conv, float local_depth, float ui_pin,
                          vec2 inv_res, bool has_real_depth, bool reverse_z, out float resolved_depth) {
    vec2 best_uv = base_uv + shift_vec * ((local_depth - conv) * (1.0 - ui_pin));
    resolved_depth = mix(local_depth, conv, ui_pin);

    // Search along parallax ray from front layer (1.0) down to background (-0.15)
    // so closer objects naturally occlude receding background regions without halo bleeding.
    const int STEPS = 6;
    float hit_score = -1.0;
    for (int i = 0; i < STEPS; ++i) {
        float layer_d = 1.0 - float(i) * (1.15 / float(STEPS - 1));
        vec2 cand_uv = base_uv + shift_vec * (layer_d - conv);
        float cand_d = FastDepth(cand_uv, has_real_depth, reverse_z);
        if (cand_d >= layer_d - 0.11 && cand_d > resolved_depth + 0.05) {
            best_uv = cand_uv;
            resolved_depth = cand_d;
            hit_score = cand_d;
            break;
        }
    }

    // Disocclusion check: if base pixel was foreground that moved away and no closer occluder hit,
    // pull slightly toward background depth so silhouettes never stretch their own edge colors.
    if (hit_score < 0.0) {
        float sample_d = FastDepth(best_uv, has_real_depth, reverse_z);
        if (sample_d > local_depth + 0.16 && ui_pin < 0.5) {
            vec2 bg_uv = base_uv - shift_vec * (0.28 + conv * 0.4);
            best_uv = mix(best_uv, bg_uv, 0.65);
        }
    }

    vec2 safe_uv = clamp(best_uv, inv_res * 0.5, vec2(1.0) - inv_res * 0.5);
    return texture(color_texture, safe_uv).rgb;
}

vec3 LinearDuboisAnaglyph(vec3 left_srgb, vec3 right_srgb) {
    vec3 l = pow(clamp(left_srgb, 0.0, 1.0), vec3(2.2));
    vec3 r = pow(clamp(right_srgb, 0.0, 1.0), vec3(2.2));

    const mat3 mat_l = mat3(
         0.456100, -0.0400822, -0.0152161,
         0.500484, -0.0378246, -0.0205971,
         0.176381, -0.0157589, -0.00546856
    );
    const mat3 mat_r = mat3(
        -0.0434706, 0.378476, -0.0721527,
        -0.0879388, 0.733640, -0.1129610,
        -0.00155529, -0.0184503, 1.226400
    );

    vec3 out_lin = clamp(mat_l * l + mat_r * r, 0.0, 1.0);
    return pow(out_lin, vec3(1.0 / 2.2));
}

void main() {
    vec4 depth_params = vec4(modelview_matrix[0].zw, modelview_matrix[1].zw);
    float packed_meta = depth_params.x;
    int mode = int(mod(floor(packed_meta + 0.5), 16.0));
    bool swap_eyes = mod(floor(packed_meta / 16.0 + 0.1), 2.0) >= 1.0;
    bool has_real_depth = mod(floor(packed_meta / 32.0 + 0.1), 2.0) >= 1.0;

    if (mode <= 0) {
        out_color = texture(color_texture, frag_tex_coord);
        return;
    }

    float packed_sc = depth_params.w;
    float strength = clamp(floor(packed_sc / 256.0 + 0.01) * 0.01, 0.0, 1.0);
    float conv = clamp(mod(packed_sc, 256.0) * 0.01, 0.0, 1.0);
    float strength_norm = 0.25 + strength * 1.15;

    vec2 tex_sz = max(vec2(textureSize(color_texture, 0)), vec2(1.0));
    vec2 inv_res = 1.0 / tex_sz;
    bool reverse_z = has_real_depth ? DetectReverseZ() : false;

    float elapsed_sec = modelview_matrix[2].y;
    vec2 out_size = max(modelview_matrix[2].zw, vec2(1.0));
    float eye_sign = swap_eyes ? -1.0 : 1.0;

    // Mode 3 = SideBySide, Mode 4 = SideBySideFull
    if (mode == 3 || mode == 4) {
        bool right_half = frag_tex_coord.x >= 0.5;
        vec2 eye_uv;
        if (mode == 3) {
            eye_uv = vec2(fract(frag_tex_coord.x * 2.0), frag_tex_coord.y);
        } else {
            eye_uv = vec2(fract(frag_tex_coord.x * 2.0), frag_tex_coord.y);
        }
        float d_loc, ui_pin;
        EvaluateHybridDepth(eye_uv, inv_res, has_real_depth, reverse_z, d_loc, ui_pin);
        float disparity = (0.008 + 0.022 * strength_norm) * eye_sign * (right_half ? 1.0 : -1.0);
        float d_res;
        vec3 col = ResolveParallaxColor(eye_uv, vec2(disparity, 0.0), conv, d_loc, ui_pin,
                                        inv_res, has_real_depth, reverse_z, d_res);
        out_color = vec4(col, 1.0);
        return;
    }

    vec2 uv = frag_tex_coord;

    // Mode 1 = Gyroscopic 3D Parallax (Window into Depth)
    if (mode == 1) {
        vec2 tilt = clamp(depth_params.yz, vec2(-1.0), vec2(1.0)) * eye_sign;
        float tilt_mag = max(abs(tilt.x), abs(tilt.y));

        // Subtle dynamic overscan zoom prevents edge reveal during deep tilts
        float zoom = 1.0 + (0.026 * strength_norm * tilt_mag);
        vec2 centered = (uv - 0.5) / zoom;
        // Perspective frustum micro-skew ("window frame" diorama angle)
        float frustum_scale = 1.0 + dot(centered, tilt) * (0.032 * strength_norm);
        vec2 window_uv = clamp(centered * frustum_scale + 0.5, inv_res * 0.5, vec2(1.0) - inv_res * 0.5);

        float d_loc, ui_pin;
        EvaluateHybridDepth(window_uv, inv_res, has_real_depth, reverse_z, d_loc, ui_pin);

        vec2 parallax_vec = tilt * (0.009 + 0.028 * strength_norm);
        float d_res;
        vec3 col = ResolveParallaxColor(window_uv, parallax_vec, conv, d_loc, ui_pin,
                                        inv_res, has_real_depth, reverse_z, d_res);

        // Window-into-depth lighting polish: edge shadow depth vignette + subtle directional sheen + fg micro-pop
        vec2 ec = abs(uv - 0.5) * 2.0;
        float vig = 1.0 - smoothstep(0.55, 1.08, length(ec)) * (0.055 * strength_norm * (0.35 + 0.65 * tilt_mag));
        float sheen = clamp((d_res - 0.45) * dot(tilt, normalize(vec2(0.7, -0.7))) * 0.08 * strength_norm, -0.045, 0.045);
        float fg_pop = 1.0 + (clamp(d_res - conv, 0.0, 1.0) * 0.055 * strength_norm);

        col = clamp((col + sheen) * fg_pop * vig, 0.0, 1.0);
        out_color = vec4(col, 1.0);
        return;
    }

    float d_loc, ui_pin;
    EvaluateHybridDepth(uv, inv_res, has_real_depth, reverse_z, d_loc, ui_pin);

    // Mode 2 = Anaglyph 3D (Linear Dubois Red-Cyan)
    if (mode == 2) {
        vec2 shift_r = vec2((0.0075 + 0.020 * strength_norm) * eye_sign, 0.0);
        float d_l, d_r;
        vec3 left_c  = ResolveParallaxColor(uv, -shift_r, conv, d_loc, ui_pin, inv_res, has_real_depth, reverse_z, d_l);
        vec3 right_c = ResolveParallaxColor(uv,  shift_r, conv, d_loc, ui_pin, inv_res, has_real_depth, reverse_z, d_r);
        out_color = vec4(LinearDuboisAnaglyph(left_c, right_c), 1.0);
        return;
    }

    // Mode 5/6 = Interlaced / Reverse Interlaced 3D
    if (mode == 5 || mode == 6) {
        int row = int(gl_FragCoord.y);
        bool is_odd = (row & 1) != 0;
        bool pick_right = (mode == 5) ? is_odd : !is_odd;
        float disp = (0.0075 + 0.020 * strength_norm) * eye_sign * (pick_right ? 1.0 : -1.0);
        float d_res;
        vec3 col = ResolveParallaxColor(uv, vec2(disp, 0.0), conv, d_loc, ui_pin,
                                        inv_res, has_real_depth, reverse_z, d_res);
        out_color = vec4(col, 1.0);
        return;
    }

    // Mode 7 = Wiggle 3D (smooth sinusoidal occlusion-aware stereo motion)
    float phase = sin(elapsed_sec * 4.4);
    float disp_w = (0.008 + 0.024 * strength_norm) * eye_sign * phase;
    float d_res;
    vec3 col_w = ResolveParallaxColor(uv, vec2(disp_w, 0.0), conv, d_loc, ui_pin,
                                      inv_res, has_real_depth, reverse_z, d_res);
    out_color = vec4(col_w, 1.0);
}
