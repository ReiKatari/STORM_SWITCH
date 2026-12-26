// SPDX-FileCopyrightText: Copyright 2025 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// Spline (smooth linear inerpolation) with 1 texel fetch (needs bilinear to work)
// Emulates bicubic without actually doing bicubic
// See https://iquilezles.org/articles/texture, unfortunely there are issues with the original
// where smoothstep "expansion" actually results in worse codegen (SPIRV-Opt does a direct conv to smoothstep)
// TODO: Numerical analysis - fract is sawtooth func and floor, reuse params? Perhaps - no need for precision

#version 450

layout (location = 0) in vec2 frag_tex_coord;
layout (location = 0) out vec4 color;
layout (binding = 0) uniform sampler2D color_texture;

vec4 textureSpline1(sampler2D sam, vec2 uv) {
    vec2 raw_size = max(vec2(textureSize(sam, 0)), vec2(1.0));
    vec2 pixel_step = vec2(length(vec2(dFdx(uv.x), dFdy(uv.x))),
                           length(vec2(dFdx(uv.y), dFdy(uv.y))));
    vec2 r = min(raw_size, 1.0 / max(pixel_step, vec2(1e-6)));
    vec2 x = fract(uv * r + 0.5);
    return texture(sam, (floor(uv * r + 0.5) + smoothstep(0.0, 1.0, x) - 0.5) / r);
}

void main() {
    color = textureSpline1(color_texture, frag_tex_coord);
}
