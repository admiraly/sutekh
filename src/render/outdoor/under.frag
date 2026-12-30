// SPDX-FileCopyrightText: 2026 admiraly
// SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
// First step of the second pass: the solid scene with its contact shadows. The sea is then drawn over it.
#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
layout(set = 1, binding = 0) uniform sampler2D t_scene;
layout(set = 1, binding = 1) uniform sampler2D t_depth;
layout(set = 1, binding = 2) uniform sampler2D t_ao;
layout(location = 0) in vec2 v_ndc;
layout(location = 0) out vec4 o_color;
void main() {
    ivec2 px = ivec2(gl_FragCoord.xy);
    vec3 c = texelFetch(t_scene, px, 0).rgb;
    float z = texelFetch(t_depth, px, 0).r;
    if (z > 0.0 && (g.count.z & 2u) != 0u) {
        // average the 4 x 4 pattern over neighbours at about the same depth
        vec2 sz = vec2(textureSize(t_ao, 0));
        vec2 base = gl_FragCoord.xy * 0.5;
        float sum = 1e-3, wt = 1e-3; // where no neighbour is at this depth (ground seen edge-on, a rope), there is no shadow
        float ez = g.cam.w / z;
        for (int y = -2; y < 2; y++) for (int x = -2; x < 2; x++) {
            vec2 q = floor(base) + vec2(x, y) + 0.5;
            float zz = g.cam.w / max(textureLod(t_depth, q / sz, 0.0).r, 1e-7);
            float w = exp(-abs(zz - ez) / ez * 45.0);
            sum += textureLod(t_ao, q / sz, 0.0).r * w; wt += w;
        }
        float ao = sum / wt;
        // surfaces in full light keep more of it, and haze in front of a surface is not darkened
        vec4 q = g.inv_vp * vec4(v_ndc, z, 1.0);
        float k = fog_keep(q.xyz / q.w);
        c *= mix(1.0, mix(0.30, 1.0, ao), k);
    }
    gl_FragDepth = z; // the sea and the effects get a depth buffer of their own to write to
    o_color = vec4(c, 1.0);
}
