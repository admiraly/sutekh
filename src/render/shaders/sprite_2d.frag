// SPDX-FileCopyrightText: 2026 admiraly
// SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
#version 450

layout(set = 0, binding = 0) uniform sampler2D atlas;
layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_tint;
layout(location = 2) flat in float v_mode;
layout(location = 0) out vec4 o_color;

void main() {
    vec4 texel = texture(atlas, v_uv);
    float coverage = texel.a * v_tint.a;
    vec3 rgb = texel.rgb * v_tint.rgb;
    // Straight alpha scales in the fixed-function blend. Premultiplied textures already include texel alpha.
    if (v_mode == 1.0) rgb *= v_tint.a;
    if (v_mode == 2.0) rgb *= coverage;
    o_color = vec4(rgb, coverage);
}
