// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#version 450

layout(binding = 0) uniform sampler2D color_texture;

void main() {
    ivec2 coord = ivec2(gl_FragCoord.xy);
    uvec4 color = uvec4(round(clamp(texelFetch(color_texture, coord, 0).abgr, 0.0f, 1.0f) * 255.0f));
    uint depth_unorm = (color.y << 16u) | (color.z << 8u) | color.w;
    gl_FragDepth = float(depth_unorm) / (exp2(24.0) - 1.0f);
}
