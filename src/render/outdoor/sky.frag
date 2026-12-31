// SPDX-FileCopyrightText: 2026 admiraly
// SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "air.glsl"
layout(location = 0) in vec2 v_ndc;
layout(location = 0) out vec4 o_color;
void main() {
    vec4 q = g.inv_vp * vec4(v_ndc, 0.5, 1.0);
    vec3 d = normalize(q.xyz / q.w);
    vec3 c = sky_sharp(vec3(d.x, max(d.y, 0.0015), d.z));
    if (g.storm.w > 0.0) { // lightning lights the clouds around it from inside. Not part of the sky map, which is renewed bit by bit
        float near = smoothstep(0.35, 1.0, dot(normalize(d.xz + vec2(1e-5)), g.storm.xy)) * (1.0 - smoothstep(0.35, 0.95, d.y));
        c += (c * 5.0 + vec3(0.010, 0.013, 0.020)) * near * g.storm.w * (0.35 + 0.65 * textureLod(t_noise, d.xz / max(d.y + 0.12, 0.05) * 0.06, 0.0).r);
    }
    float open = exp(-6.0 * g.fog.z * textureLod(t_noise, d.xz / max(d.y, 0.05) * 0.03, 0.0).b);
    if (d.y > -0.01) {
        float m = dot(d, g.sun.xyz);
        float disc = smoothstep(0.999957, 0.999972, m);
        c += sun_through(0.02, d.y) * g.sun.w * disc * 900.0 * open;
        if (g.moon.w > 0.0) {
            float mm = dot(d, g.moon.xyz);
            float md = smoothstep(0.999935, 0.999955, mm);
            c += vec3(0.85, 0.92, 1.0) * g.moon.w * 90.0 * md * open * (0.72 + 0.4 * textureLod(t_noise, d.xy * 9.0, 0.0).b);
        }
        float night = smoothstep(0.05, -0.12, g.sun.y);
        if (night > 0.0 && d.y > 0.0) {
            // stars: one possible star per small cell of the sky
            vec3 a = d * 210.0; vec3 id = floor(a);
            float h = fract(sin(dot(id, vec3(12.9898, 78.233, 37.719))) * 43758.5453);
            if (h > 0.985) {
                vec3 ctr = id + 0.5 + (vec3(fract(h * 713.1), fract(h * 317.7), fract(h * 119.3)) - 0.5) * 0.6;
                float r = length(a - ctr);
                c += mix(vec3(1.0, 0.86, 0.7), vec3(0.75, 0.86, 1.0), fract(h * 911.0)) * exp(-r * r * 34.0) * pow(fract(h * 5131.0), 5.0) * 0.16 * night * open * smoothstep(0.0, 0.2, d.y);
            }
        }
    }
    o_color = vec4(c, 1.0);
}
