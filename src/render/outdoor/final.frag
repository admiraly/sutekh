// SPDX-FileCopyrightText: 2026 admiraly
// SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
// The finished picture: glow, exposure, film response, and a trace of noise so soft gradients do not band.
#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
layout(set = 1, binding = 0) uniform sampler2D t_hdr;
layout(set = 1, binding = 1) uniform sampler2D t_bloom;
layout(push_constant) uniform Push { vec4 a; } pc; // x glow, y sharpen, z vignette, w 1: the source is smaller than the output
layout(location = 0) in vec2 v_ndc;
layout(location = 0) out vec4 o_color;
// The response of film: S. Hill's fit of the ACES reference curve. The colours are mixed a little first, so strong
// light turns pale instead of into a flat primary.
vec3 film(vec3 c) {
    const mat3 in_ = mat3(0.59719, 0.07600, 0.02840, 0.35458, 0.90834, 0.13383, 0.04823, 0.01566, 0.83777);
    const mat3 out_ = mat3(1.60475, -0.10208, -0.00327, -0.53108, 1.10813, -0.07276, -0.07367, -0.00605, 1.07602);
    c = in_ * max(c, vec3(0.0));
    c = (c * (c + 0.0245786) - 0.000090537) / (c * (0.983729 * c + 0.4329510) + 0.238081);
    c = out_ * c;
    float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
    return clamp(l + 1.04 * (c - l), 0.0, 1.0);
}
vec3 look(vec2 uv) {
    vec3 c = textureLod(t_hdr, uv, 0.0).rgb;
    return c;
}
void main() {
    vec2 sz = vec2(textureSize(t_hdr, 0));
    vec2 uv = v_ndc * 0.5 + 0.5;
    vec2 e = 1.0 / sz;
    float ex = L.direct.w;
    vec3 c = look(uv);
    if (pc.a.y > 0.0) {
        // sharpen on compressed values, limited by the neighbours so bright edges do not ring
        vec3 k = c * ex; k /= 1.0 + k;
        vec3 n = look(uv - vec2(0.0, e.y)) * ex; n /= 1.0 + n;
        vec3 s = look(uv + vec2(0.0, e.y)) * ex; s /= 1.0 + s;
        vec3 w = look(uv - vec2(e.x, 0.0)) * ex; w /= 1.0 + w;
        vec3 q = look(uv + vec2(e.x, 0.0)) * ex; q /= 1.0 + q;
        vec3 lo = min(k, min(min(n, s), min(w, q))), hi = max(k, max(max(n, s), max(w, q)));
        vec3 r = clamp(k + (4.0 * k - n - s - w - q) * 0.25 * pc.a.y, lo - 0.02, min(hi + 0.02, vec3(0.999)));
        r = max(r, vec3(0.0));
        c = r / (1.0 - r) / max(ex, 1e-9);
    }
    c = mix(c, textureLod(t_bloom, uv, 0.0).rgb, pc.a.x);
    float vg = dot(v_ndc * vec2(0.75, 0.65), v_ndc * vec2(0.75, 0.65));
    c *= ex * (1.0 - pc.a.z * vg);
    c = film(c);
    c += (ign(gl_FragCoord.xy + float(g.count.y & 63u) * 5.588) - 0.5) / 255.0 * mix(0.35, 1.0, dot(c, vec3(0.33)));
    o_color = vec4(max(c, vec3(0.0)), 1.0);
}
