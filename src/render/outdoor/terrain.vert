// SPDX-FileCopyrightText: 2026 admiraly
// SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "terrain.glsl"
layout(location = 0) out vec3 v_p;
void main() {
    vec2 xz;
    v_p = terrain_point(xz);
    gl_Position = g.vp * vec4(v_p, 1.0);
}
