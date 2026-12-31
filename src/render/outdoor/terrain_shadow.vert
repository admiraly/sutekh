// SPDX-FileCopyrightText: 2026 admiraly
// SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "terrain.glsl"
void main() {
    vec2 xz;
    vec3 p = terrain_point(xz);
    p.y -= 0.12;
    gl_Position = g.shadow_vp[pc.cascade] * vec4(p, 1.0);
}
