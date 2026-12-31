// SPDX-FileCopyrightText: 2026 admiraly
// SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
layout(location = 0) in vec3 v_p;
layout(location = 1) in vec3 v_n;
layout(location = 2) in vec4 v_c;
layout(location = 0) out vec4 o_color;
void main() {
    vec3 n = normalize(v_n);
    vec3 up = vec3(0.0, 1.0, 0.0);
    float t = v_c.x;
    vec3 green = g.grass.rgb * mix(0.70, 1.30, fract(v_c.z * 5.3));
    vec3 straw = g.dry_grass.rgb * mix(1.15, 0.85, fract(v_c.z * 9.1));
    vec3 alb = mix(green, straw, v_c.y * 0.85);
    alb = mix(alb * vec3(0.75, 0.62, 0.5), alb * 1.25, t);
    alb *= 0.92 + 0.16 * smoothstep(0.0, 0.25, abs(v_c.w)); // the midrib
    float dist = length(v_p);
    n = normalize(mix(n, up, 0.35 + 0.5 * smoothstep(8.0, 45.0, dist)));
    vec3 l = g.light.xyz, v = normalize(-v_p);
    float lit = sun_shadow(v_p + up * 0.05, up) * cloud_shadow(v_p);
    float nl = dot(n, l);
    float through = pow(sat(dot(-v, l) * 0.5 + 0.5), 4.0);
    float root = mix(0.42, 1.0, smoothstep(0.0, 0.7, t)); // it is darker between the stems
    vec3 h = normalize(l + v);
    float spec = ggx(sat(dot(n, h)), sat(nl), max(dot(n, v), 0.08), 0.045);
    vec3 c = L.direct.rgb * lit * root * (alb * (sat(nl * 0.75 + 0.25) + through * vec3(1.0, 1.15, 0.45) * 1.1) / PI + sat(nl) * min(spec, 4.0) * 0.022 * t);
    c += sky_diffuse(normalize(n + up)) * alb * root * sky_reach(v_p) * 1.05;
    Surface s; s.albedo = alb; s.n = n; s.ng = up; s.rough = 0.5; s.metal = 0.0; s.ao = root; s.spec = 0.4;
    c += point_lights(s, v_p, v, vec3(0.02));
    o_color = vec4(apply_fog(c, v_p), 1.0);
}
