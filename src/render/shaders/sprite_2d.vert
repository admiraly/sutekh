// SPDX-FileCopyrightText: 2026 admiraly
// SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
#version 450

layout(push_constant) uniform SpriteProjection { mat4 view_proj; } pc;
layout(location = 0) in vec4 center_mode;
layout(location = 1) in vec4 axes;
layout(location = 2) in vec4 uv_rect;
layout(location = 3) in vec4 tint;
layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec4 v_tint;
layout(location = 2) flat out float v_mode;

void main() {
    const vec2 corners[6] = vec2[6](vec2(0, 0), vec2(0, 1), vec2(1, 1),
                                    vec2(0, 0), vec2(1, 1), vec2(1, 0));
    vec2 uv = corners[gl_VertexIndex];
    vec2 xy = axes.xy * (uv.x - 0.5) + axes.zw * (0.5 - uv.y);
    gl_Position = pc.view_proj * vec4(center_mode.xyz + vec3(xy, 0), 1);
    v_uv = mix(uv_rect.xy, uv_rect.zw, uv);
    v_tint = tint;
    v_mode = center_mode.w;
}
