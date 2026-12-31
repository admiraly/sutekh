// SPDX-FileCopyrightText: 2026 admiraly
// SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
#version 450
#extension GL_GOOGLE_include_directive : require
#include "lit2d.glsl"
layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_tint;
layout(location = 2) flat in vec4 v_params;
layout(location = 3) flat in vec4 v_basis;
layout(location = 0) out vec4 o_albedo;
layout(location = 1) out vec4 o_shape;
layout(location = 2) out vec4 o_emission;
layout(location = 3) out vec4 o_surface;

// Every target blends src + dst * (1 - src.a), so additive light is alpha 0 and one pipeline draws everything.
void main() {
    if (v_params.w == 1.0) {
        vec4 e = texture(t_emissive, v_uv);
        o_albedo = o_shape = o_surface = vec4(0);
        o_emission = vec4(e.rgb * v_tint.rgb * (e.a * v_tint.a), 0.0);
        return;
    }
    vec4 a = texture(t_albedo, v_uv);
    float cover = a.a * v_tint.a;
    if (cover < 0.004) discard;
    vec3 rgb = a.rgb * v_tint.rgb;
    if (v_params.w == 2.0) { // unlit overlays: build previews and markers
        o_albedo = vec4(0, 0, 0, cover);
        o_shape = o_surface = vec4(0);
        o_emission = vec4(rgb * cover, cover);
        return;
    }
    float solid = cover > 0.9 ? 1.0 : 0.0;
    vec4 m = texture(t_normal, v_uv);
    vec2 n = m.xy * 2.0 - 1.0;
    n = v_basis.xy * n.x + v_basis.zw * n.y;
    o_albedo = vec4(rgb * cover, cover);
    o_shape = vec4(n, v_params.x + v_params.y * m.z, 1.0) * solid;
    o_emission = vec4(0, 0, 0, cover);
    o_surface = vec4(m.w, v_params.z / 15.0, 0.0, 1.0) * solid;
}
