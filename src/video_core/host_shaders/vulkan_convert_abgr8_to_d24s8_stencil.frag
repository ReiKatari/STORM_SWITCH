// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#version 450

layout(binding = 0) uniform sampler2D color_texture;

layout(push_constant) uniform PushConstants {
    uint bit_mask;
};

void main() {
    ivec2 coord = ivec2(gl_FragCoord.xy);
    uint stencil = uint(round(clamp(texelFetch(color_texture, coord, 0).a, 0.0f, 1.0f) * 255.0f));
    if ((stencil & bit_mask) == 0u) {
        discard;
    }
}
