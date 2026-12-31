// SPDX-FileCopyrightText: 2026 admiraly
// SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#define PROJ_LIGHT false
#include "mesh.glsl"
layout(location = 0) out vec3 v_p;
layout(location = 1) out vec3 v_n;
layout(location = 2) out vec4 v_t;
layout(location = 3) out vec2 v_uv;
layout(location = 4) out vec4 v_color;
layout(location = 5) flat out uvec2 v_id;
layout(location = 6) flat out vec2 v_fade;
layout(location = 7) flat out vec4 v_mix;
invariant gl_Position; // leaves are drawn twice and must land on the same depth
void main() {
    Placed o = place(visible[gl_InstanceIndex], g.view.z);
    v_p = o.p; v_n = o.n; v_t = o.t; v_uv = o.uv; v_color = in_color;
    v_id = uvec2(o.material, o.tint); v_fade = vec2(o.fade, o.seed); v_mix = o.view_mix;
    gl_Position = g.vp * vec4(o.p, 1.0);
}
