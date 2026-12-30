// SPDX-FileCopyrightText: 2026 admiraly
// SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
layout(set = 1, binding = 1) uniform sampler2D t_depth;
layout(location = 0) in vec2 v_q;
layout(location = 1) in vec3 v_p;
layout(location = 2) flat in vec4 v_color;
layout(location = 3) flat in vec4 v_more;
layout(location = 4) flat in float v_size;
layout(location = 0) out vec4 o_color; // premultiplied
void main() {
    float z = texelFetch(t_depth, ivec2(gl_FragCoord.xy), 0).r;
    float soft = sat((g.cam.w / max(z, 1e-7) - g.cam.w / gl_FragCoord.z) / (v_size * 0.6));
    float t = g.view.w;
    float seed = v_more.y;
    float r = length(v_q);
    if (v_more.x == 1.0) {
        // flame: noise that rises and is pinched towards the tip
        vec2 q = v_q; float h = q.y * 0.5 + 0.5;
        float n = texture(t_noise, vec2(q.x * 0.11 + seed * 3.1, h * 0.13 - t * 0.33 + seed)).r * 0.6 + texture(t_noise, vec2(q.x * 0.27 - seed, h * 0.24 - t * 0.62)).r * 0.4;
        q.x += (n - 0.5) * 1.5 * h;
        float w = mix(0.62, 0.03, pow(h, 0.75)) ;
        float body = smoothstep(w, w * 0.2, abs(q.x)) * smoothstep(0.0, 0.10, h);
        float heat = sat(body * (1.25 - h * 0.9) + (n - 0.55) * 1.5 * body);
        vec3 c = mix(vec3(1.0, 0.13, 0.015), vec3(1.0, 0.62, 0.20), smoothstep(0.25, 0.85, heat)) * heat * heat;
        o_color = vec4(c * v_color.rgb * soft, heat * 0.25 * soft);
        return;
    }
    if (v_more.x == 3.0) { // rain streak
        float a = (1.0 - abs(v_q.x)) * (1.0 - v_q.y * v_q.y) * v_color.a;
        o_color = vec4(sky_diffuse(vec3(0.0, 1.0, 0.0)) * 0.55 * a, a * 0.35) * fog_keep(v_p);
        return;
    }
    if (v_more.x == 4.0) { // spark or ember
        float a = exp(-r * r * 6.0) * v_color.a;
        o_color = vec4(v_color.rgb * a, 0.0);
        return;
    }
    if (v_more.x == 5.0) { // lightning: a white core in a blue glow
        float x = abs(v_q.x);
        o_color = vec4((vec3(1.0, 1.05, 1.2) * exp(-x * x * 90.0) * 6.0 + vec3(0.25, 0.35, 0.9) * exp(-x * 5.0) * (1.0 - x)) * v_color.a, 0.0);
        return;
    }
    // smoke and spray: lit from the sky and the sun, thicker in the middle, torn at the edge
    float n = texture(t_noise, v_q * 0.13 + seed * 7.0 + vec2(0.0, -t * 0.012)).r * 0.6 + texture(t_noise, v_q * 0.31 + seed * 3.0 - vec2(0.0, t * 0.03)).g * 0.4;
    float a = sat((1.0 - r) * 1.5 - (1.0 - n) * 0.9) * v_color.a * soft;
    if (a <= 0.002) discard;
    vec3 nn = normalize(vec3(v_q.x, 0.4 + 0.6 * v_q.y, 0.5));
    vec3 lit = sky_diffuse(vec3(0.0, 1.0, 0.0)) * 0.8 + L.direct.rgb * (0.16 + 0.35 * pow(sat(dot(normalize(v_p), g.light.xyz)), 4.0)) / PI * cloud_shadow(v_p);
    Surface s; s.albedo = vec3(0.7); s.n = nn; s.ng = nn; s.rough = 1.0; s.metal = 0.0; s.ao = 1.0; s.spec = 0.0;
    lit += point_lights(s, v_p, vec3(0.0, 1.0, 0.0), vec3(0.0)) * 0.6;
    vec3 c = apply_fog(v_color.rgb * lit, v_p);
    o_color = vec4(c * a, a);
}
