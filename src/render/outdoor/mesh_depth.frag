// SPDX-FileCopyrightText: 2026 admiraly
// SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
// Leaves are drawn twice: first only their outline into the depth buffer, then lit where they are in front. Crowns are
// many layers deep, and lighting the hidden ones would cost more than everything else in a wood.
#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
layout(constant_id = 0) const bool CUTOUT = true;
layout(constant_id = 1) const bool COVERAGE = false; // the target has several samples per pixel
layout(location = 3) in vec2 v_uv;
layout(location = 5) flat in uvec2 v_id;
layout(location = 6) flat in vec2 v_fade;
layout(location = 7) flat in vec4 v_mix;
layout(location = 0) out vec4 o_color;
void main() {
    // hand over between two levels of detail with a pattern both sides share
    if (v_fade.x < 1.0) {
        float k = ign(gl_FragCoord.xy);
        if (COVERAGE) { // each sample decides for itself: four times finer than whole pixels
            int mask = 0;
            for (int i = 0; i < 4; i++) {
                float q = fract(k + float(i) * 0.25);
                if (v_fade.x >= 0.0 ? q < v_fade.x : q >= 1.0 + v_fade.x) mask |= 1 << i;
            }
            if (mask == 0) discard;
            gl_SampleMask[0] = mask;
        } else if (v_fade.x >= 0.0 ? k >= v_fade.x : k < 1.0 + v_fade.x) {
            discard;
        }
    } else if (COVERAGE) {
        gl_SampleMask[0] = -1;
    }
    Material m = materials[v_id.x];
    float a = m.color.a;
    if (m.albedo != NONE) {
        if ((m.flags & MAT_IMPOSTOR) != 0u) {
            vec2 dx = dFdx(v_uv) * vec2(0.125, 1.0), dy = dFdy(v_uv) * vec2(0.125, 1.0);
            float t = textureGrad(tex[nonuniformEXT(m.albedo)], vec2((v_mix.x + v_uv.x) / 8.0, v_uv.y), dx, dy).a;
            a *= mix(t, textureGrad(tex[nonuniformEXT(m.albedo)], vec2((v_mix.y + v_uv.x) / 8.0, v_uv.y), dx, dy).a, smoothstep(0.35, 0.65, v_mix.z));
        } else {
            a *= texture(tex[nonuniformEXT(m.albedo)], v_uv).a;
        }
    }
    if (COVERAGE) {
        // sharpen the edge to about one pixel, then let the samples share it
        a = (a - m.cutoff) / max(fwidth(a), 1e-3) + 0.5;
        if (a <= 0.02) discard;
        a = sat(a);
    } else if (a < m.cutoff) {
        discard;
    }
    o_color = vec4(0.0, 0.0, 0.0, a);
}
