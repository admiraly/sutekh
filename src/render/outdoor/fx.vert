// SPDX-FileCopyrightText: 2026 admiraly
// SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
// Smoke, fire, spray and rain: squares that face the camera. Beams: from their place along color.xyz.
#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
struct Puff { vec4 pos_size; vec4 color; vec4 more; }; // more: x kind, y seed, z age 0..1, w stretch
layout(set = 1, binding = 3, std430) readonly buffer Puffs { Puff puffs[]; };
layout(location = 0) out vec2 v_q;
layout(location = 1) out vec3 v_p;
layout(location = 2) flat out vec4 v_color;
layout(location = 3) flat out vec4 v_more;
layout(location = 4) flat out float v_size;
void main() {
    Puff f = puffs[gl_InstanceIndex];
    vec2 q = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1) * 2.0 - 1.0;
    vec3 c = f.pos_size.xyz - g.cam.xyz;
    vec3 fw = normalize(-c);
    vec3 right = normalize(cross(vec3(0.0, 1.0, 0.0), fw));
    vec3 up = f.more.x == 1.0 || f.more.x == 3.0 ? vec3(0.0, 1.0, 0.0) : cross(fw, right);
    float a = f.more.x == 0.0 || f.more.x == 2.0 ? f.more.y * 6.28 + f.more.z * (f.more.y - 0.5) * 2.0 : 0.0;
    vec2 r = vec2(q.x * cos(a) - q.y * sin(a), q.x * sin(a) + q.y * cos(a));
    if (f.more.x == 5.0) { // a beam: never thinner than a pixel, so lightning far away does not break up
        vec3 d = f.color.xyz;
        vec3 e = c + d * (q.y * 0.5 + 0.5);
        float w = max(f.pos_size.w, length(e) * 0.004);
        vec3 b = e + normalize(cross(d, e)) * q.x * w;
        v_q = q; v_p = b; v_color = f.color; v_more = f.more; v_size = w;
        gl_Position = g.vp * vec4(b, 1.0);
        return;
    }
    vec3 p = c + (right * r.x + up * r.y * f.more.w) * f.pos_size.w;
    v_q = q; v_p = p; v_color = f.color; v_more = f.more; v_size = f.pos_size.w;
    gl_Position = g.vp * vec4(p, 1.0);
}
