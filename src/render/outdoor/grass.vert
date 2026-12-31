// SPDX-FileCopyrightText: 2026 admiraly
// SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
layout(push_constant) uniform Push { uint first; uint segs; } pc; // each instance is a tuft: vertex_count / (2 segs + 3) blades in one strip
layout(location = 0) out vec3 v_p;
layout(location = 1) out vec3 v_n;
layout(location = 2) out vec4 v_c; // x height along the blade, y dryness, z seed, w across
void main() {
    uvec4 b = blades[pc.first + gl_InstanceIndex];
    vec4 a = unpackUnorm4x8(b.w);
    vec3 root = vec3(uintBitsToFloat(b.x), uintBitsToFloat(b.y) - 0.01, uintBitsToFloat(b.z));
    float h = a.x * g.grass.w, w = a.y * 0.04;
    uint per = 2u * pc.segs + 3u, blade = uint(gl_VertexIndex) / per;
    uint at = uint(clamp(int(uint(gl_VertexIndex) % per) - 1, 0, int(per) - 3)); // the first and last point twice: a gap in the strip
    if (blade > 0u) {
        vec2 r = hash2(vec2(a.z * 911.0, float(blade) * 7.31));
        float o = r.x * 2.0 * PI;
        vec2 push = vec2(cos(o), sin(o)) * (0.015 + 0.075 * sqrt(r.y) + w * 1.5);
        root.xz += push;
        h *= 0.62 + 0.45 * r.y;
        a.z = fract(a.z + 0.37 * float(blade) + r.x * 0.2);
    }
    uint row = at >> 1;
    float t = float(row) / float(pc.segs);
    float side = (at & 1u) == 0u ? -1.0 : 1.0;
    if (row == pc.segs) side = 0.0;
    float ang = a.z * 2.0 * PI;
    vec2 face = vec2(cos(ang), sin(ang));
    float gust = textureLod(t_noise, (root.xz - g.wind.xy * g.view.w * 5.0) * 0.011, 0.0).b;
    float sw = g.wind.z * (0.25 + 1.2 * gust);
    vec2 lean = face * (0.30 + 0.45 * fract(a.z * 13.0)) + g.wind.xy * sw * (0.7 + 0.3 * sin(g.view.w * 3.1 + a.z * 50.0 + root.x));
    // a quadratic curve from the root to a bent tip, keeping the blade's length
    float bend = min(length(lean), 1.1);
    vec2 dir = lean / max(length(lean), 1e-3);
    vec3 tip = vec3(dir.x * sin(bend) * h, cos(bend) * h, dir.y * sin(bend) * h);
    vec3 mid = vec3(0.0, h * 0.55, 0.0);
    vec3 p = mid * (2.0 * t * (1.0 - t)) + tip * (t * t);
    vec3 tan_ = normalize(mid * (2.0 - 4.0 * t) + tip * (2.0 * t) + vec3(0.0, 1e-4, 0.0));
    vec3 wp = root - g.cam.xyz + p;
    // blades seen edge-on turn a little towards the camera, so none vanishes
    vec3 across = vec3(-face.y, 0.0, face.x);
    vec3 to = normalize(-wp);
    vec3 facing = normalize(cross(tan_, to) + across * 0.6 * sign(dot(cross(tan_, to), across) + 1e-4));
    float width = w * (1.0 - t * t * 0.85);
    float px = 1.1 * length(wp) / (g.view.y * 0.5 * g.view.z); // never thinner than about a pixel
    wp += facing * side * max(width, px * 0.5);
    v_p = wp;
    vec3 n = normalize(cross(facing, tan_));
    if (dot(n, to) < 0.0) n = -n;
    v_n = normalize(n + facing * side * 0.55);
    v_c = vec4(t, a.w, a.z, side);
    gl_Position = g.vp * vec4(wp, 1.0);
}
