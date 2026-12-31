// SPDX-FileCopyrightText: 2026 admiraly
// SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
// Final shading of the lit 2D pipeline into the HDR scene: surfaces, reflections, atmosphere, weather, colour grading.
#version 450
#extension GL_GOOGLE_include_directive : require
#include "lit2d.glsl"
layout(location = 0) out vec4 o_color;

// Upsamples the half-resolution light without bleeding across height edges.
void light_at(vec2 px, float h, out vec4 a, out vec4 b, out vec4 c, out vec4 d) {
    vec2 q = px * 0.5 - 0.5, i = floor(q), f = q - i;
    ivec2 top = (ivec2(u.screen.xy) + 1) / 2 - 1, full = ivec2(u.screen.xy) - 1;
    a = b = c = d = vec4(0);
    float sum = 0.0;
    for (int k = 0; k < 4; k++) {
        ivec2 o = ivec2(k & 1, k >> 1), s = clamp(ivec2(i) + o, ivec2(0), top);
        float w = (o.x == 1 ? f.x : 1.0 - f.x) * (o.y == 1 ? f.y : 1.0 - f.y);
        float dh = abs(texelFetch(t_view[1], min(s * 2 + 1, full), 0).z - h);
        w = w / (1.0 + dh * dh * 400.0) + 1e-5;
        a += w * texelFetch(t_light[0], s, 0);
        b += w * texelFetch(t_light[1], s, 0);
        c += w * texelFetch(t_light[2], s, 0);
        d += w * texelFetch(t_light[3], s, 0);
        sum += w;
    }
    sum = 1.0 / sum;
    a *= sum; b *= sum; c *= sum; d *= sum;
}

vec3 fluence(vec2 w) { return textureLod(t_fluence[0], scene_uv(w), 0.0).rgb * u.gi.x; }

float gas_field(vec2 w) {
    vec2 g = w - 0.5, i = floor(g), f = smoothstep(0.0, 1.0, g - i);
    float s = 0.0;
    for (int k = 0; k < 4; k++) {
        ivec2 o = ivec2(k & 1, k >> 1);
        s += (o.x == 1 ? f.x : 1.0 - f.x) * (o.y == 1 ? f.y : 1.0 - f.y) * c_gas(cell(ivec2(i) + o));
    }
    return s / 3.0;
}

// One layer of drifting square motes, an art pixel or two wide. depth > 0 floats above the ground (parallax).
float motes(vec2 w, float scale, float depth, vec2 wind, float size, float keep, float sway, float seed, out float id) {
    vec2 c = u.view.xy + u.view.zw * 0.5, p = (w - c) / (1.0 + depth) + c;
    p -= wind * u.time.x;
    p += seed * 7.31;
    p.x += sway * sin(u.time.x * 0.9 + floor(p.y / scale) * 2.4 + seed);
    vec2 q = p / scale, n = floor(q), f = (q - n) * scale;
    id = h21(n + seed * 57.0);
    if (id > keep) return 0.0;
    vec2 at = (0.15 + 0.7 * h22(n + seed * 13.0 + 3.0)) * scale, d = abs(f - at);
    float s = size * (0.6 + 0.8 * h21(n + seed + 91.0));
    float aa = u.view.z * u.screen.z;
    return clamp((s - max(d.x, d.y)) / aa + 0.5, 0.0, 1.0);
}

void main() {
    vec2 px = gl_FragCoord.xy;
    float t = u.time.x;
    vec2 w = screen_to_world(px);
    if (u.time.y > 0.0) { // heat haze, stronger over hot ground
        float hot = clamp(lum(fluence(w)) * 0.9, 0.0, 1.5) + 0.25;
        vec2 q = w * 1.7 + vec2(0.0, t * 1.1);
        vec2 k = vec2(vnoise(q) + 0.5 * vnoise(q * 2.7 + t), vnoise(q + 40.0) + 0.5 * vnoise(q * 2.7 + 13.0 - t)) - 0.75;
        px = clamp(px + k * u.time.y * hot, vec2(0.5), u.screen.xy - 0.5);
        w = screen_to_world(px);
    }
    ivec2 p = ivec2(px);
    vec3 albedo = texelFetch(t_view[0], p, 0).rgb;
    vec4 shape = texelFetch(t_view[1], p, 0), surf = texelFetch(t_view[3], p, 0);
    vec3 emission = texelFetch(t_view[2], p, 0).rgb;
    float h = shape.z, gloss = surf.x, mat = floor(surf.y * 15.0 + 0.5);
    vec3 n = vec3(shape.xy, sqrt(max(0.04, 1.0 - dot(shape.xy, shape.xy))));
    if (u.style.w > 0.0 && mat != MAT_WATER) { // rain or meltwater darkens and polishes everything
        albedo *= 1.0 - 0.35 * u.style.w;
        gloss = mix(gloss, 0.95, 0.65 * u.style.w);
    }
    vec4 lz, lx, ly, air;
    light_at(px, h, lz, lx, ly, air);
    float ao = lz.a;
    vec3 direct = max(lz.rgb * n.z + lx.rgb * n.x + ly.rgb * n.y, vec3(0));
    vec3 ambient = u.ambient.rgb * ao * (0.72 + 0.28 * n.z - 0.18 * n.y);
    vec3 color = albedo * (direct + ambient);

    // highlights along the dominant light direction, with the light's own colour
    vec3 dom = vec3(lum(lx.rgb), lum(ly.rgb), lum(lz.rgb));
    float power = length(dom);
    if (power > 1e-4) {
        vec3 half_v = normalize(dom / power + vec3(0, 0, 1));
        float e = mix(6.0, 240.0, gloss * gloss), s = pow(max(dot(n, half_v), 0.0), e) * (e + 8.0) * 0.04;
        vec3 tone = max(lz.rgb * dom.z + lx.rgb * dom.x + ly.rgb * dom.y, vec3(0)) / power;
        vec3 f0 = mat == MAT_METAL ? mix(vec3(0.10), albedo * 3.2, 0.7) : mat == MAT_CRYSTAL ? vec3(0.35) + albedo : vec3(0.05);
        color += tone * f0 * s * gloss * mix(0.5, 1.0, ao);
    }
    if (mat == MAT_WATER || gloss > 0.8) { // wet surfaces mirror the glow around them
        float mirror = smoothstep(0.75, 1.0, gloss);
        vec2 r = n.xy * 1.6;
        vec3 env = fluence(w + r + vec2(0.0, -0.45)) * 0.9 + fluence(w + r * 2.0 + vec2(0.0, -1.3)) * 0.6 + u.ambient.rgb * 0.55 + u.sun_color.rgb * 0.03;
        env /= 1.0 + 1.6 * lum(env); // a mirror never outshines what it mirrors
        if (mat == MAT_WATER) env = mix(env, u.water2.rgb * (lum(env) / max(lum(u.water2.rgb), 1e-3)), 0.55); // water tints its reflections
        float fres = 0.10 + 0.9 * pow(1.0 - n.z, 2.0);
        color = mix(color, color * 0.75, mirror) + env * fres * mirror * (mat == MAT_WATER ? 1.15 : 0.55);
        if (mat == MAT_WATER) {
            vec2 g = floor(w * 16.0);
            float tw = step(0.9965, h21(g + floor(t * 3.0 + h21(g) * 7.0) * 17.0));
            color += tw * (u.sun_color.rgb * lx.a * 0.5 + fluence(w)) * u.water2.w;
        }
    }
    if (mat == MAT_CREATURE) { // silhouettes stay readable between pools of light
        float edge = pow(clamp(length(n.xy) * 1.15, 0.0, 1.0), max(u.rim.w, 0.5));
        color += (albedo * 0.45 + 0.05) * u.rim.rgb * (0.30 + edge);
    } else { // one dark art pixel around them, which only shows where the ground is bright
        int a = max(int(u.screen.x / (u.view.z * 16.0) + 0.5), 1);
        ivec2 top = ivec2(u.screen.xy) - 1;
        float near = 0.0;
        for (int k = 0; k < 8; k++) {
            ivec2 o = ivec2(k < 4 ? (k & 1) * 2 - 1 : 0, k < 4 ? (k >> 1) * 2 - 1 : 0);
            if (k == 4) o = ivec2(1, 0);
            if (k == 5) o = ivec2(-1, 0);
            if (k == 6) o = ivec2(0, 1);
            if (k == 7) o = ivec2(0, -1);
            float m = floor(texelFetch(t_view[3], clamp(p + o * a, ivec2(0), top), 0).y * 15.0 + 0.5);
            if (m == MAT_CREATURE) near = max(near, k < 4 ? 0.55 : 1.0);
        }
        color *= 1.0 - 0.86 * near * smoothstep(0.02, 0.45, lum(color));
    }
    color += emission;

    // ---- atmosphere ----
    vec3 glow = air.rgb;
    float open = 1.0 - surf.z;
    if (u.gas.a > 0.0) {
        float g = gas_field(w);
        if (g > 0.001) {
            vec2 q = w * 0.55;
            float a = fbm(q + vec2(t * 0.10, -t * 0.06)), b = fbm(q * 1.7 + a * 2.2 - vec2(t * 0.07, 0.0));
            float dens = smoothstep(0.25, 0.95, g * 0.9 + (b - 0.5) * 1.0) * u.gas.a;
            float edge = fbm(q * 1.7 + a * 2.2 - vec2(t * 0.07, 0.0) + vec2(0.10, 0.12)) - b;
            vec3 lit = u.gas.rgb * (u.ambient.rgb * 2.0 + glow * 1.3 + 0.10 + max(edge * 2.0, 0.0));
            color = mix(color, lit, clamp(dens, 0.0, 0.88) * (1.0 - 0.35 * clamp(h, 0.0, 1.0)));
        }
    }
    if (u.fog.a > 0.0) {
        float dens = open * u.fog.a * air.a * (1.0 - 0.55 * clamp(h * 0.7, 0.0, 1.0));
        float veil = 1.0 - exp(-dens);
        vec3 lit = u.fog.rgb * (u.ambient.rgb * 1.6 + 0.012) + glow * u.fog_flow.w * mix(vec3(1), u.fog.rgb * 1.6, 0.35);
        color = color * (1.0 - veil) + lit * veil;
    }

    // ---- weather ----
    int kind = int(u.weather.x);
    if (kind != 0 && u.weather.y * open > 0.0) {
        float k = u.weather.y * open, id;
        vec2 wind = u.weather.zw;
        vec3 lamp = u.ambient.rgb * 1.5 + glow * 0.9 + u.sun_color.rgb * 0.18;
        if (kind == 1) { // snow
            float s = motes(w, 0.55, 0.02, wind * 0.8, 0.026, 0.55 * k, 0.10, 1.0, id) * 0.55;
            s += motes(w, 0.95, 0.10, wind, 0.036, 0.60 * k, 0.16, 2.0, id) * 0.75;
            s += motes(w, 1.60, 0.24, wind * 1.25, 0.052, 0.55 * k, 0.22, 3.0, id) * 0.85;
            s += motes(w, 3.10, 0.50, wind * 1.7, 0.085, 0.40 * k, 0.30, 4.0, id) * 0.5;
            color = mix(color, lamp * vec3(0.92, 0.97, 1.05) + 0.02, clamp(s, 0.0, 0.92));
            if (k > 1.0) { // whiteout streamers
                color = mix(color, lamp * vec3(0.82, 0.90, 1.0) * 0.85, ly.a * clamp((k - 1.0) * 0.75, 0.0, 0.8));
            }
        } else if (kind == 2) { // embers and ash
            float a = motes(w, 1.05, 0.05, wind * 0.7, 0.024, 0.45 * k, 0.30, 5.0, id);
            float fl = 0.45 + 0.55 * sin(t * 6.0 + id * 90.0);
            color += a * vec3(3.4, 0.85, 0.12) * fl;
            a = motes(w, 1.9, 0.20, wind, 0.034, 0.50 * k, 0.45, 6.0, id);
            fl = 0.45 + 0.55 * sin(t * 4.0 + id * 120.0);
            color += a * vec3(4.2, 1.10, 0.16) * fl;
            a = motes(w, 0.85, 0.12, wind * 0.6, 0.026, 0.40 * k, 0.25, 7.0, id);
            color = mix(color, lamp * 0.35, a * 0.7);
        } else if (kind == 3) { // rain
            vec2 r = vec2(w.x + w.y * 0.16, w.y);
            for (int i = 0; i < 3; i++) {
                float sc = 0.30 + 0.17 * float(i), sp = 9.0 + 3.0 * float(i);
                vec2 q = vec2(r.x / sc, (r.y - t * sp) / (sc * 4.5)), c = floor(q);
                q.y += h21(vec2(c.x, float(i) * 9.0)) * 5.0;
                c = floor(q);
                vec2 f = q - c;
                float on = step(h21(c + float(i) * 31.0), 0.42 * k), line = smoothstep(0.055, 0.0, abs(f.x - 0.5)) * smoothstep(0.0, 0.35, f.y) * step(f.y, 0.40);
                color += lamp * on * line * (0.22 + 0.10 * float(i));
            }
            vec2 q = w * 2.2, c = floor(q), f = q - c - 0.2 - 0.6 * h22(c + 5.0); // splashes
            float age = fract(t * 1.7 + h21(c) * 9.0), ring = smoothstep(0.05, 0.0, abs(length(f) - age * 0.30)) * (1.0 - age);
            color += lamp * ring * step(h21(c + floor(t * 1.7 + h21(c) * 9.0) * 3.0), 0.35 * k) * 0.45 * step(h, 0.3);
        } else if (kind == 4) { // spores
            float a = motes(w, 1.25, 0.06, wind, 0.026, 0.45 * k, 0.40, 8.0, id);
            float fl = 0.35 + 0.65 * pow(0.5 + 0.5 * sin(t * 1.4 + id * 70.0), 2.0);
            color += a * mix(vec3(0.05, 0.95, 0.65), vec3(0.65, 0.20, 1.0), step(0.30 * k, id)) * fl * 1.1;
            a = motes(w, 2.3, 0.22, wind * 1.4, 0.044, 0.45 * k, 0.60, 9.0, id);
            fl = 0.35 + 0.65 * pow(0.5 + 0.5 * sin(t * 1.1 + id * 50.0), 2.0);
            color += a * vec3(0.05, 0.90, 0.62) * fl * 0.8;
        } else if (kind == 5) { // dust and pollen in the light
            float a = motes(w, 1.1, 0.05, wind, 0.018, 0.50 * k, 0.25, 10.0, id) + motes(w, 1.9, 0.18, wind * 1.3, 0.026, 0.50 * k, 0.40, 11.0, id);
            color += a * (glow * 0.55 + u.sun_color.rgb * 0.10 * lx.a);
        }
    }
    color += u.time.w * vec3(0.55, 0.65, 0.95) * (albedo * 1.4 + 0.02) * (0.5 + 0.5 * ao);

    // ---- grade ----
    float g = lum(color);
    color = max(mix(vec3(g), color, u.lift.a), vec3(0));
    color = pow(color / 0.18, vec3(u.gamma.a) * u.gamma.rgb) * 0.18; // contrast and per-channel gamma around mid grey
    color = color * u.gain.rgb + u.lift.rgb * exp(-g * 6.0);
    vec2 v = gl_FragCoord.xy * u.screen.zw - 0.5;
    v.x *= mix(1.0, u.screen.x * u.screen.w, 0.35);
    color *= 1.0 - u.gain.a * smoothstep(0.22, 0.95, length(v) * 1.15);
    float grain = h21(gl_FragCoord.xy + floor(t * 24.0) * vec2(37.0, 91.0)) - 0.5;
    color *= 1.0 + grain * u.time.z;
    o_color = vec4(max(color, vec3(0)), 1.0);
}
