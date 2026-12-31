// SPDX-FileCopyrightText: 2026 admiraly
// SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
// The cached ground (one texel per art pixel) into a surface buffer, with normals from its heights.
#version 450
#extension GL_GOOGLE_include_directive : require
#include "lit2d.glsl"
layout(push_constant) uniform Target { vec4 rect; } pc;
layout(location = 0) in vec2 v_ndc;
layout(location = 0) out vec4 o_albedo;
layout(location = 1) out vec4 o_shape;
layout(location = 2) out vec4 o_emission;
layout(location = 3) out vec4 o_surface;
void main() {
    vec2 w = pc.rect.xy + (v_ndc + 1.0) / pc.rect.zw;
    ivec2 p = clamp(ivec2(floor((w - u.scene.xy) * u.scene.z)), ivec2(0), ivec2(u.scene_dim.xy) - 1);
    o_albedo = texelFetch(t_ground[0], p, 0);
    ivec2 lo = max(p - 1, ivec2(0)), hi = min(p + 1, ivec2(u.scene_dim.xy) - 1);
    float h = texelFetch(t_ground[1], p, 0).z;
    vec2 d = vec2(texelFetch(t_ground[1], ivec2(hi.x, p.y), 0).z - texelFetch(t_ground[1], ivec2(lo.x, p.y), 0).z,
                  texelFetch(t_ground[1], ivec2(p.x, hi.y), 0).z - texelFetch(t_ground[1], ivec2(p.x, lo.y), 0).z);
    vec3 n = normalize(vec3(-d * u.scene.z * 0.5, 1.0));
    o_shape = vec4(n.xy, h, 1.0);
    o_emission = texelFetch(t_ground[2], p, 0);
    o_surface = texelFetch(t_ground[3], p, 0);
}
