// SPDX-FileCopyrightText: 2026 admiraly
// SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
// The sea's surface: rings of ever larger cells around the camera, out to the horizon.
#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
layout(constant_id = 0) const int CELLS = 64;
layout(location = 0) in vec4 i_node; // xz corner, size, how far away this size is used
layout(location = 0) out vec3 v_p;
layout(location = 1) out vec4 v_rest; // xz without the sideways push, still depth, distance to the shore
layout(location = 2) out vec3 v_wave; // crest foam, shore wave foam, height of the surface over the still level
void main() {
    vec2 q = vec2(float(gl_VertexIndex % (CELLS + 1)), float(gl_VertexIndex / (CELLS + 1)));
    float step_ = i_node.z / float(CELLS);
    vec2 xz = i_node.xy + q * step_;
    float d = distance(vec3(xz.x, g.water.x, xz.y), g.cam.xyz);
    float range = i_node.w;
    float m = smoothstep(0.70, 0.95, d / range);
    xz -= mod(q, 2.0) * step_ * m;
    float still = 40.0, shore = -200.0;
    vec2 in_ = clamp(xz, vec2(-g.ground.x), vec2(g.ground.x));
    vec2 hs = textureLod(t_height, region_uv(in_), 0.0).rg;
    float off = distance(xz, in_);
    still = g.water.x - hs.r + off * 0.25;
    shore = hs.g - off;
    float deep = smoothstep(0.15, 5.0, still);
    vec3 disp = vec3(0.0);
    float crest = 0.0;
    for (int i = 0; i < 3; i++) {
        float fade = 1.0 - smoothstep(g.wave_len[i] * 5.0, g.wave_len[i] * 24.0, d);
        if (fade <= 0.0) continue;
        float lod = log2(max(step_ * (1.0 + m) / g.wave_len[i] * 256.0, 1.0));
        vec4 w = textureLod(t_wave_d, vec3(xz / g.wave_len[i], float(i)), lod);
        float k = fade * (i == 0 ? deep : mix(0.25, 1.0, deep));
        disp += w.xyz * k;
        crest += w.w * k;
    }
    disp *= g.water.y;
    crest *= g.water.y;
    // rollers that rise as they come into the shallows and run along the beach's outline
    float roll = 0.0;
    if (shore > -46.0 && shore < 4.0 && g.water.z > 0.0) {
        float sl = textureLod(t_noise, xz * 0.0043, 0.0).b * 9.0 + textureLod(t_noise, xz * 0.019 + 0.37, 0.0).b * 1.7;
        float ph = g.view.w * 0.62 + sl - (-shore) * -0.20;
        float c = 0.5 + 0.5 * sin(ph - 1.1);
        float shape = pow(c, 5.0);
        float env = smoothstep(-44.0, -16.0, shore) * smoothstep(1.0, -5.0, shore);
        float grp = 0.45 + 0.9 * textureLod(t_noise, vec2(shore * 0.004 - g.view.w * 0.012, dot(xz, vec2(0.011, 0.013))), 0.0).r;
        disp.y += g.water.z * 0.95 * shape * env * grp;
        // the breaking crest, and the foam it leaves behind, which dies away until the next one comes
        float past = fract((ph - 1.1 - 0.5 * PI) / (2.0 * PI));
        roll = (smoothstep(0.80, 0.98, c) + 0.62 * exp(-3.4 * past) * step(past, 0.93)) * smoothstep(-24.0, -10.0, shore) * smoothstep(3.0, -4.0, shore) * grp;
    }
    float edge = 1.0 - smoothstep(0.0, 1.6, still);
    disp.y = mix(disp.y, swash(xz, g.view.w), edge);
    disp.xz *= smoothstep(0.0, 2.5, still);
    vec3 p = vec3(xz.x + disp.x, g.water.x + disp.y, xz.y + disp.z) - g.cam.xyz;
    // the earth's curve
    p.y -= dot(p.xz, p.xz) / (2.0 * 6371000.0);
    v_p = p;
    v_rest = vec4(xz, still, shore);
    v_wave = vec3(crest, roll, disp.y);
    gl_Position = g.vp * vec4(p, 1.0);
}
