// SPDX-FileCopyrightText: 2026 admiraly
// SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
// The ground: up to three of its layers per pixel, blended by their own relief so sand fills the gaps between pebbles,
// darker and shinier where the waves reach.
#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
layout(location = 0) in vec3 v_p;
layout(location = 0) out vec4 o_color;

struct Layer { vec4 a; vec4 n; };
Layer fetch(uint i, vec2 uv, vec2 dx, vec2 dy) {
    Layer l;
    l.a = textureGrad(t_ground_a, vec3(uv, float(i)), dx, dy);
    l.n = textureGrad(t_ground_n, vec3(uv, float(i)), dx, dy);
    return l;
}
void main() {
    vec3 w = v_p + g.cam.xyz;
    vec2 xz = w.xz;
    vec2 ruv = region_uv(clamp(xz, vec2(-g.ground.x), vec2(g.ground.x)));
    vec4 n0 = texture(t_noise, xz * 0.013);
    vec4 n1 = texture(t_noise, xz * 0.21);
    // soften the edges between layers with two scales of noise, so no border follows the map's grid
    vec2 wob = (n0.rg - 0.5) * 2.6 + (n1.rg - 0.5) * 0.7;
    vec4 s0 = textureLod(t_shares0, ruv + wob / (2.0 * g.ground.x), 0.0);
    vec4 s1 = textureLod(t_shares1, ruv + wob / (2.0 * g.ground.x), 0.0);
    float wt[8] = float[8](s0.r, s0.g, s0.b, s0.a, s1.r, s1.g, s1.b, s1.a);
    vec3 gn = ground_normal(clamp(xz, vec2(-g.ground.x), vec2(g.ground.x)));
    float steep = smoothstep(0.80, 0.66, gn.y + (n1.b - 0.5) * 0.12);
    uint layers = g.count.w & 255u, rock = g.count.w >> 8 & 255u, slope = g.count.w >> 16 & 255u;
    if (slope < layers) {
        // rock that is already there stays; everything else gives way to the slope's layer
        float stays = 0.0;
        for (uint i = 0u; i < layers; i++) {
            if ((rock >> i & 1u) == 0u) wt[i] *= 1.0 - steep;
            else if (i != slope) stays += wt[i];
        }
        wt[slope] = max(wt[slope], steep * (1.0 - sat(stays)));
    }
    // the three strongest
    uvec3 id = uvec3(0u); vec3 k = vec3(-1.0);
    float all = 1e-4, bumps = 0.0, soak = 0.0;
    for (uint i = 0u; i < layers; i++) {
        float x = wt[i];
        all += x; bumps += x * g.layer[i].y; soak += x * g.layer[i].z;
        if (x > k.x) { k.z = k.y; id.z = id.y; k.y = k.x; id.y = id.x; k.x = x; id.x = i; }
        else if (x > k.y) { k.z = k.y; id.z = id.y; k.y = x; id.y = i; }
        else if (x > k.z) { k.z = x; id.z = i; }
    }
    bumps /= all; soak /= all;
    float dist = length(v_p);
    vec2 dx = dFdx(xz), dy = dFdy(xz);
    vec3 dwx = dFdx(w), dwy = dFdy(w);
    vec4 A = vec4(0.0), N = vec4(0.0);
    vec3 b = vec3(-10.0);
    Layer ly[3];
    int used = (g.count.z & Q_LOW) != 0u ? 2 : 3;
    float far = smoothstep(9.0, 60.0, dist);
    for (int i = 0; i < used; i++) {
        if (k[i] < 0.04) continue;
        uint li = id[i];
        float sz = g.layer[li].x;
        if ((rock >> li & 1u) != 0u && gn.y < 0.86) {
            // rock on a slope: seen from the side it faces, so the picture is not stretched
            vec2 uv, ux, uy;
            if (abs(gn.x) > abs(gn.z)) { uv = w.zy; ux = dwx.zy; uy = dwy.zy; } else { uv = w.xy; ux = dwx.xy; uy = dwy.xy; }
            uv.y = -uv.y; ux.y = -ux.y; uy.y = -uy.y;
            ly[i] = fetch(li, uv / sz, ux / sz, uy / sz);
        } else {
            ly[i] = fetch(li, xz / sz, dx / sz, dy / sz);
        }
        if ((g.count.z & Q_LOW) == 0u && far > 0.0) {
            // farther away a second, larger copy hides the repetition
            vec2 u2 = vec2(xz.y, -xz.x) / (sz * 5.3) + 0.31;
            Layer f = fetch(li, u2, vec2(dx.y, -dx.x) / (sz * 5.3), vec2(dy.y, -dy.x) / (sz * 5.3));
            ly[i].a = mix(ly[i].a, f.a, far * 0.62);
            ly[i].n = mix(ly[i].n, f.n, far * 0.62);
        }
        b[i] = k[i] + ly[i].a.a * 0.55 * smoothstep(0.0, 0.12, k[i]);
    }
    float top = max(b.x, max(b.y, b.z)) - 0.26;
    vec3 mixw = max(b - top, vec3(0.0));
    mixw /= mixw.x + mixw.y + mixw.z;
    for (int i = 0; i < used; i++) if (mixw[i] > 0.0) { A += ly[i].a * mixw[i]; N += ly[i].n * mixw[i]; }

    Surface s;
    s.ng = gn;
    vec2 tn = (N.rg * 2.0 - 1.0) * mix(1.15, 0.7, far) * bumps;
    vec3 tx = normalize(vec3(gn.y, -gn.x, 0.0));
    vec3 tz = cross(tx, gn);
    s.n = normalize(tx * tn.x - tz * tn.y + gn * sqrt(max(1.0 - dot(tn, tn), 0.1)));
    s.albedo = A.rgb * mix(0.82, 1.18, n0.a) * mix(vec3(1.0), vec3(1.05, 1.0, 0.93), n0.b);
    s.rough = clamp(N.b, 0.2, 1.0);
    s.ao = N.a;
    s.metal = 0.0;
    s.spec = 0.45;
    float shine = 0.0;
    if (g.water.w > 0.0) {
        float t = g.view.w;
        float calm = w.y - g.water.x;
        float now = swash(xz, t);
        // the highest the last waves came: sand stays dark there and slowly loses its shine
        float reach = max(max(swash(xz, t - 1.2), swash(xz, t - 2.6)), max(swash(xz, t - 4.2), now));
        float hi = g.water.z * 0.62 + 0.10 + (n0.r - 0.5) * 0.25;
        float damp = 1.0 - smoothstep(hi - 0.05, hi + 0.35, calm);
        float film = 1.0 - smoothstep(reach - 0.10, reach + 0.05, calm);
        float under = smoothstep(0.02, -0.25, calm - now);
        s.albedo *= mix(1.0, 0.52, max(damp * 0.9, film) * soak);
        s.rough = mix(s.rough, mix(0.42, 0.16, film), max(damp * 0.7, film) * (1.0 - under));
        s.n = normalize(mix(s.n, gn, film * 0.55));
        shine = film;
        s.albedo = mix(s.albedo, s.albedo * vec3(0.9, 1.0, 0.98), under);
    }
    float rain = g.fog.w * sat(gn.y);
    s.albedo *= 1.0 - 0.38 * rain;
    s.rough = mix(s.rough, 0.3, rain * 0.7);
    s.spec += shine * 0.25;
    vec3 c = shade(s, v_p);
    o_color = vec4(apply_fog(c, v_p), 1.0);
}
