// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#version 450

// Unified Single-Pass Stackable Post-Processing Pipeline (Issue #114).
// All 12 effects execute in one fragment pass driven solely by push constants
// (zero pipeline rebuilds on live slider updates).

layout(location = 0) in vec2 frag_tex_coord;
layout(location = 0) out vec4 frag_color;

layout(binding = 0) uniform sampler2D color_texture;

layout(push_constant) uniform PushConstants {
    // Matches full_screen_triangle.vert (offset 0..15)
    vec2 tex_scale;
    vec2 tex_offset;
    // x=sharpening [0..1], y=vibrance [-0.5..1], z=saturation [0..2], w=contrast [0.5..1.5]
    vec4 params0;
    // x=brightness [-0.5..0.5], y=inv_gamma [0.5..2.0], z=bloom [0..1], w=hdr_tonemap [0..1]
    vec4 params1;
    // x=temperature [-0.5..0.5], y=vignette [0..1], z=deband [0..1], w=scanlines [0..1]
    vec4 params2;
    // x=inv_tex_w, y=inv_tex_h, z=out_height, w=output_colorspace (0=SDR, 1=HDR10 PQ, 2=scRGB)
    vec4 params3;
};

float GetLuma(vec3 c) {
    return dot(c, vec3(0.2126, 0.7152, 0.0722));
}

vec3 sRGBToLinear(vec3 c) {
    c = max(c, vec3(0.0));
    vec3 low = c / 12.92;
    vec3 high = pow((c + 0.055) / 1.055, vec3(2.4));
    return mix(high, low, lessThanEqual(c, vec3(0.04045)));
}

vec3 Rec709ToRec2020(vec3 c) {
    return vec3(
        dot(c, vec3(0.6274040, 0.3292820, 0.0433140)),
        dot(c, vec3(0.0690973, 0.9195404, 0.0113623)),
        dot(c, vec3(0.0163914, 0.0880133, 0.8955953))
    );
}

vec3 LinearToST2084PQ(vec3 y) {
    const float m1 = 0.1593017578125;
    const float m2 = 78.84375;
    const float c1 = 0.8359375;
    const float c2 = 18.8515625;
    const float c3 = 18.6875;
    vec3 ym1 = pow(clamp(y, 0.0, 1.0), vec3(m1));
    return pow(clamp((c1 + c2 * ym1) / (1.0 + c3 * ym1), 0.0, 1.0), vec3(m2));
}

vec3 EncodeOutputColorSpace(vec3 c, int cs_mode) {
    if (cs_mode == 1) {
        vec3 lin = sRGBToLinear(c);
        vec3 lin2020 = max(Rec709ToRec2020(lin), vec3(0.0));
        vec3 nits = lin2020 * 280.0;
        vec3 excess = max(nits - vec3(280.0), vec3(0.0));
        nits = min(nits, vec3(280.0)) + (excess / (1.0 + excess / 720.0));
        return LinearToST2084PQ(nits / 10000.0);
    } else if (cs_mode == 2) {
        return sRGBToLinear(c) * (280.0 / 80.0);
    }
    return c;
}

float InterleavedGradientNoise(vec2 p) {
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

vec3 AcesFilmic(vec3 x) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

void main() {
    const vec2 uv = frag_tex_coord;
    const vec2 inv_tex = params3.xy;

    const float sharpening = params0.x;
    const float vibrance = params0.y;
    const float saturation = params0.z;
    const float contrast = params0.w;

    const float brightness = params1.x;
    const float inv_gamma = params1.y;
    const float bloom = params1.z;
    const float hdr_tonemap = params1.w;

    const float temperature = params2.x;
    const float vignette = params2.y;
    const float deband = params2.z;
    const float scanlines = params2.w;

    vec4 center_sample = texture(color_texture, uv);
    vec3 c = center_sample.rgb;

    // Fetch 4 cardinal neighbors at most once if either sharpening or debanding is active.
    if (sharpening > 0.001 || deband > 0.001) {
        const vec3 n = texture(color_texture, uv + vec2(0.0, -inv_tex.y)).rgb;
        const vec3 s = texture(color_texture, uv + vec2(0.0, inv_tex.y)).rgb;
        const vec3 e = texture(color_texture, uv + vec2(inv_tex.x, 0.0)).rgb;
        const vec3 w = texture(color_texture, uv + vec2(-inv_tex.x, 0.0)).rgb;
        const vec3 avg_card = (n + s + e + w) * 0.25;

        // 1. Deband: subtle low-variance smoothing + triangular dither.
        if (deband > 0.001) {
            const float diff = max(max(length(c - n), length(c - s)),
                                   max(length(c - e), length(c - w)));
            const float threshold = mix(0.005, 0.045, deband);
            const float weight = (1.0 - smoothstep(threshold * 0.4, threshold, diff)) * (0.65 * deband);
            c = mix(c, avg_card, weight);
            const float noise = (InterleavedGradientNoise(gl_FragCoord.xy) - 0.5) * (deband * 0.012);
            c += vec3(noise);
        }

        // 2. CAS-inspired contrast-adaptive sharpening (anti-ringing).
        if (sharpening > 0.001) {
            const vec3 mn = min(min(min(n, s), min(e, w)), c);
            const vec3 mx = max(max(max(n, s), max(e, w)), c);
            const vec3 detail = c - avg_card;
            const vec3 local_contrast = clamp(mx - mn, 0.0, 1.0);
            const vec3 limit_weight = mix(vec3(1.0), 1.0 - local_contrast * 0.5, 0.65);
            c = clamp(c + detail * (sharpening * 1.45) * limit_weight, mn - 0.04, mx + 0.04);
        }
    }

    // 3. Soft diagonal bright-pass bloom (4 taps).
    if (bloom > 0.001) {
        const vec2 d = inv_tex * 2.5;
        vec3 glow = vec3(0.0);
        const vec3 b0 = texture(color_texture, uv + vec2(d.x, d.y)).rgb;
        const vec3 b1 = texture(color_texture, uv + vec2(-d.x, d.y)).rgb;
        const vec3 b2 = texture(color_texture, uv + vec2(d.x, -d.y)).rgb;
        const vec3 b3 = texture(color_texture, uv + vec2(-d.x, -d.y)).rgb;
        glow += b0 * smoothstep(0.62, 1.0, GetLuma(b0));
        glow += b1 * smoothstep(0.62, 1.0, GetLuma(b1));
        glow += b2 * smoothstep(0.62, 1.0, GetLuma(b2));
        glow += b3 * smoothstep(0.62, 1.0, GetLuma(b3));
        c += (glow * 0.25) * (bloom * 0.65);
    }

    // 4. Filmic HDR tonemapping (blended smoothly; untouched when 0).
    if (hdr_tonemap > 0.001) {
        const vec3 exposed = max(c, vec3(0.0)) * (1.0 + hdr_tonemap * 0.35);
        const vec3 mapped = AcesFilmic(exposed);
        c = mix(c, mapped, hdr_tonemap);
    }

    // 5. Color temperature (warm/cool white balance preserving approximate luminance).
    if (abs(temperature) > 0.001) {
        const float luma_before = GetLuma(c);
        c.r *= 1.0 + temperature * 0.28;
        c.b *= 1.0 - temperature * 0.28;
        const float luma_after = max(GetLuma(c), 0.0001);
        c *= mix(1.0, luma_before / luma_after, 0.35);
    }

    // 6. Brightness and contrast.
    if (abs(brightness) > 0.001) {
        c += vec3(brightness);
    }
    if (abs(contrast - 1.0) > 0.001) {
        c = (c - 0.5) * contrast + 0.5;
    }

    // 7. Gamma correction.
    c = max(c, vec3(0.0));
    if (abs(inv_gamma - 1.0) > 0.001) {
        c = pow(c, vec3(inv_gamma));
    }

    // 8. Vibrance (protects already-saturated colors and skin tones).
    if (abs(vibrance) > 0.001) {
        const float mx_ch = max(c.r, max(c.g, c.b));
        const float mn_ch = min(c.r, min(c.g, c.b));
        const float sat = mx_ch - mn_ch;
        const float luma = GetLuma(c);
        const float amount = vibrance * (1.0 - sat);
        c = mix(vec3(luma), c, max(0.0, 1.0 + amount));
    }

    // 9. Saturation.
    if (abs(saturation - 1.0) > 0.001) {
        const float luma = GetLuma(c);
        c = mix(vec3(luma), c, saturation);
    }

    // 10. Vignette (smooth radial darkening).
    if (vignette > 0.001) {
        const vec2 centered = uv - 0.5;
        const float dist2 = dot(centered, centered) * 2.0;
        const float vig = clamp(1.0 - smoothstep(0.25, 1.25, dist2) * vignette * 0.78, 0.0, 1.0);
        c *= vig;
    }

    // 11. Scanlines (subtle retro CRT horizontal modulation).
    if (scanlines > 0.001) {
        const float line_count = max(params3.z * 0.5, 240.0);
        const float wave = 0.5 + 0.5 * sin(uv.y * line_count * 6.2831853);
        const float factor = 1.0 - scanlines * 0.35 * (1.0 - wave);
        c *= factor;
    }

    const int cs_mode = int(round(params3.w));
    c = clamp(c, 0.0, hdr_tonemap > 0.001 ? 1.0 : 16.0);
    c = EncodeOutputColorSpace(c, cs_mode);
    frag_color = vec4(c, center_sample.a);
}
