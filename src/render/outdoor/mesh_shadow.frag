// SPDX-FileCopyrightText: 2026 admiraly
// SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
layout(location = 0) in vec2 v_uv;
layout(location = 1) flat in uint v_material;
layout(location = 2) flat in vec4 v_mix;
void main() {
    Material m = materials[v_material];
    vec2 uv = v_uv;
    if ((m.flags & MAT_IMPOSTOR) != 0u) uv.x = (v_mix.x + uv.x) / 8.0;
    if (m.albedo == NONE) return;
    // the picture's level by hand: a blurred outline is good enough here, and one plain read is far cheaper
    vec2 px = uv * vec2(textureSize(tex[nonuniformEXT(m.albedo)], 0));
    vec2 dx = dFdx(px), dy = dFdy(px);
    float level = 0.5 * log2(max(max(dot(dx, dx), dot(dy, dy)), 1.0));
    if (textureLod(tex[nonuniformEXT(m.albedo)], uv, level).a * m.color.a < m.cutoff) discard;
}
