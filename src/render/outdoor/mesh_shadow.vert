// SPDX-FileCopyrightText: 2026 admiraly
// SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#define PROJ_LIGHT true
#include "mesh.glsl"
layout(push_constant) uniform Push { uint cascade; } pc;
layout(location = 0) out vec2 v_uv;
layout(location = 1) flat out uint v_material;
layout(location = 2) flat out vec4 v_mix;
void main() {
    Placed o = place(visible[gl_InstanceIndex], g.view.z);
    v_uv = o.uv; v_material = o.material; v_mix = o.view_mix;
    gl_Position = g.shadow_vp[pc.cascade] * vec4(o.p, 1.0);
}
