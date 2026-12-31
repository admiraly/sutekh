// SPDX-FileCopyrightText: 2026 admiraly
// SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
// Sprites into the surface buffers of the lit 2D pipeline.
#version 450
layout(push_constant) uniform Target { vec4 rect; } pc; // min.xy, 2 / size.xy (tiles, y down)
layout(location = 0) in vec4 center_mode; // xy (y up), base height, packed: blend, unlit, material, relief
layout(location = 1) in vec4 axes;
layout(location = 2) in vec4 uv_rect;
layout(location = 3) in vec4 tint;
layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec4 v_tint;
layout(location = 2) flat out vec4 v_params; // base height, relief, material, mode (0 surface, 1 additive, 2 unlit)
layout(location = 3) flat out vec4 v_basis;  // unit axes in y-down world space

void main() {
    const vec2 corners[6] = vec2[6](vec2(0, 0), vec2(0, 1), vec2(1, 1), vec2(0, 0), vec2(1, 1), vec2(1, 0));
    vec2 uv = corners[gl_VertexIndex];
    vec2 xy = center_mode.xy + axes.xy * (uv.x - 0.5) + axes.zw * (0.5 - uv.y);
    uint bits = uint(center_mode.w);
    gl_Position = vec4((vec2(xy.x, -xy.y) - pc.rect.xy) * pc.rect.zw - 1.0, 0.0, 1.0);
    v_uv = mix(uv_rect.xy, uv_rect.zw, uv);
    v_tint = tint;
    v_params = vec4(center_mode.z, float((bits >> 8) & 255u) / 32.0, float((bits >> 4) & 15u), float(bits & 3u));
    v_basis = vec4(normalize(axes.xy) * vec2(1, -1), -normalize(axes.zw) * vec2(1, -1));
}
