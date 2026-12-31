// SPDX-FileCopyrightText: 2026 admiraly
// SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
// Procedural terrain, one evaluation per art pixel: soil by style, organic rock masses, water, resource stains.
// STYLE is a specialization constant, so a driver compiles only the ground it shows. lit2d_copy.frag derives the normals.
#version 450
#extension GL_GOOGLE_include_directive : require
#include "lit2d.glsl"
layout(location = 0) out vec4 o_albedo;
layout(location = 1) out vec4 o_shape;
layout(location = 2) out vec4 o_emission;
layout(location = 3) out vec4 o_surface;

layout(constant_id = 0) const int STYLE = 1;
#define STYLE_NONE 0
#define STYLE_SCAR 1
#define STYLE_FROST 2
#define STYLE_INFERNO 3
#define STYLE_TIDES 4
#define STYLE_SHROUD 5
#define STYLE_MOON 6
#define STYLE_EDEN 7

struct Ground {
    vec3 albedo;
    float h;       // tiles
    vec3 emit;
    float gloss;
    float mat;
};

float g_void = 0.0; // beyond the map: no air either
float T() { return u.time.x; }

// Palette ramps with ordered dither: smooth noise becomes clean pixel-art bands.
float bands(float v, float n, ivec2 px) { return clamp(floor(v * n + (bayer4(px) - 0.5) * 0.42 + 0.5) / n, 0.0, 1.0); }
vec3 ramp(vec3 a, vec3 b, vec3 c, vec3 d, float t) {
    t = clamp(t, 0.0, 1.0) * 3.0;
    return t < 1.0 ? mix(a, b, t) : t < 2.0 ? mix(b, c, t - 1.0) : mix(c, d, t - 2.0);
}

// Tile occupancy interpolated between tile centres: 0.5 lies on the tile border, corners come out round.
vec4 g_stain; // iron, coal, oil, calm: built-up or worked ground
vec4 fields(vec2 w) { // rock, water, elevation, outside
    vec2 g = w - 0.5, i = floor(g), f = smoothstep(0.12, 0.88, g - i);
    vec4 s = vec4(0);
    g_stain = vec4(0);
    for (int k = 0; k < 4; k++) {
        ivec2 o = ivec2(k & 1, k >> 1);
        uint c = cell(ivec2(i) + o), dep = c_deposit(c);
        float k_w = (o.x == 1 ? f.x : 1.0 - f.x) * (o.y == 1 ? f.y : 1.0 - f.y);
        bool outside = (c & CELL_OUTSIDE) != 0u;
        s += k_w * vec4(c_rock(c) ? 1.0 : 0.0, c_water(c) > 0.0 || c_deposit(c) == 3u ? 1.0 : 0.0, c_elev(c), outside ? 1.0 : 0.0);
        g_stain += k_w * vec4(dep == 1u, dep == 2u, dep == 4u, (c & CELL_CALM) != 0u);
    }
    return s;
}

Ground scar(vec2 w, ivec2 px) {
    Ground g;
    float big = fbm(w * 0.16 + u.style.y), mid = fbm(w * 0.7 + 31.0), fine = vnoise(w * 5.0);
    float v = big * 0.55 + mid * 0.35 + fine * 0.22 - 0.06;
    g.albedo = ramp(vec3(0.028, 0.026, 0.029), vec3(0.052, 0.045, 0.044), vec3(0.086, 0.071, 0.060), vec3(0.132, 0.108, 0.085), bands(v, 7.0, px));
    g.h = mid * 0.10 + fine * 0.035;
    g.gloss = 0.12;
    g.mat = MAT_GROUND;
    g.emit = vec3(0);
    // lichen on the richer soil, with single blades
    float moss = smoothstep(0.53, 0.68, fbm(w * 0.33 + 71.0) + (h21(vec2(px)) - 0.5) * 0.16);
    vec3 green = ramp(vec3(0.026, 0.040, 0.030), vec3(0.044, 0.070, 0.040), vec3(0.075, 0.105, 0.050), vec3(0.120, 0.150, 0.070), bands(fbm2(w * 3.1) * 1.1, 5.0, px));
    g.albedo = mix(g.albedo, green, moss * 0.85);
    g.h += moss * h21(vec2(px) + 3.0) * 0.07;
    // dried cracks
    vec4 c = voronoi(w * 0.85 + 0.35 * vec2(fbm2(w * 1.7), fbm2(w * 1.7 + 40.0)));
    float dry = (1.0 - moss) * smoothstep(0.52, 0.36, big);
    float crack = smoothstep(0.055, 0.015, c.y) * dry;
    g.albedo *= 1.0 - 0.72 * crack;
    g.albedo *= 1.0 + (h21(c.zw) - 0.5) * 0.24 * dry;
    g.h -= crack * 0.12;
    // pebbles
    vec4 p = voronoi(w * 2.6 + 9.0);
    float keep = step(0.80, h21(p.zw + 5.0)), size = 0.12 + 0.20 * h21(p.zw + 8.0), stone = keep * smoothstep(size, size - 0.10, p.x);
    g.albedo = mix(g.albedo, mix(vec3(0.10, 0.10, 0.11), vec3(0.20, 0.19, 0.18), h21(p.zw)), stone * 0.9);
    g.h += stone * 0.12 * sqrt(max(0.0, 1.0 - p.x * p.x / (size * size)));
    return g;
}

Ground frost(vec2 w, ivec2 px) {
    Ground g;
    vec2 d = mat2(0.94, 0.34, -0.34, 0.94) * w;
    float drift = fbm(vec2(d.x * 0.22, d.y * 0.62) + u.style.y), mid = fbm(w * 0.9 + 12.0);
    float ripple = 0.5 + 0.5 * sin(d.y * 7.0 + fbm(d * vec2(0.5, 1.1)) * 9.0);
    float v = drift * 0.70 + mid * 0.22 + ripple * 0.16 - 0.03;
    g.albedo = ramp(vec3(0.17, 0.25, 0.39), vec3(0.32, 0.43, 0.58), vec3(0.52, 0.62, 0.74), vec3(0.74, 0.80, 0.86), bands(v, 8.0, px));
    g.h = drift * 0.45 + ripple * 0.035 + mid * 0.06;
    g.gloss = 0.30;
    g.mat = MAT_GROUND;
    g.emit = vec3(0);
    if (h21(vec2(px) + 77.0) > 0.991) { g.gloss = 0.97; g.albedo = vec3(0.92, 0.96, 1.0); }
    // wind-swept ice
    float ice = smoothstep(0.445, 0.40, fbm(w * 0.24 + 63.0) + (vnoise(w * 3.0) - 0.5) * 0.06);
    if (ice > 0.0) {
        vec4 c = voronoi(w * 0.75 + 0.3 * vec2(fbm2(w * 1.3), fbm2(w * 1.3 + 9.0)));
        float deep = fbm(w * 0.8 + 90.0);
        vec3 col = ramp(vec3(0.018, 0.048, 0.088), vec3(0.036, 0.084, 0.138), vec3(0.078, 0.155, 0.220), vec3(0.18, 0.30, 0.38), bands(deep, 6.0, px));
        float line = smoothstep(0.045, 0.0, c.y);
        vec4 c2 = voronoi(w * 2.1 + 5.0);
        line = max(line, 0.45 * smoothstep(0.05, 0.0, c2.y) * step(0.5, h21(c.zw)));
        col = mix(col, vec3(0.50, 0.68, 0.78), line * 0.75);
        float bubble = step(0.985, h21(vec2(px) + 200.0));
        col += bubble * vec3(0.12, 0.18, 0.2);
        g.albedo = mix(g.albedo, col, ice);
        g.h = mix(g.h, 0.10 + (h21(c.zw) - 0.5) * 0.03 - line * 0.02, ice);
        g.gloss = mix(g.gloss, 0.92 - line * 0.4, ice);
    }
    return g;
}

vec3 molten(float t) { return vec3(1.45, 0.17, 0.010) * t + vec3(1.60, 0.62, 0.035) * t * t * t; }

Ground inferno(vec2 w, ivec2 px) {
    Ground g;
    float region = fbm(w * 0.17 + u.style.y + 4.0) - 0.26 * g_stain.w, mid = fbm(w * 1.1 + 5.0), ash = fbm(w * 0.45 + 50.0);
    vec2 warp = 0.42 * vec2(fbm2(w * 1.5), fbm2(w * 1.5 + 30.0));
    vec4 c = voronoi(w * 0.72 + warp), c2 = voronoi(w * 2.2 + warp * 2.0);
    float heat = smoothstep(0.47, 0.70, region);
    float plate = h21(c.zw);
    float v = mid * 0.55 + plate * 0.35 + ash * 0.2 - 0.05;
    g.albedo = ramp(vec3(0.012, 0.010, 0.012), vec3(0.028, 0.022, 0.024), vec3(0.052, 0.041, 0.040), vec3(0.092, 0.072, 0.064), bands(v, 7.0, px));
    g.albedo = mix(g.albedo, vec3(0.115, 0.095, 0.088), smoothstep(0.56, 0.74, ash) * 0.6 * step(0.35, h21(vec2(px) + 9.0)));
    g.h = plate * 0.16 + mid * 0.09 + c2.y * 0.07;
    g.gloss = 0.34;
    g.mat = MAT_ROCK;
    float width = 0.035 + 0.12 * heat, seam = smoothstep(width, width * 0.25, c.y);
    float hair = smoothstep(0.055, 0.0, c2.y) * step(0.45, h21(c2.zw + 7.0));
    g.h -= seam * 0.22 + hair * 0.03;
    g.albedo *= 1.0 - 0.8 * max(seam, hair * 0.6);
    // magma creeping through the seams
    float flow = 0.62 + 0.38 * sin(T() * 0.7 + fbm2(w * 0.8 - T() * 0.05) * 12.0);
    float t = seam * (0.35 + 0.65 * smoothstep(width, 0.0, c.y)) * heat * flow + hair * heat * heat * 0.30 * flow;
    // open pools
    float pool = smoothstep(0.660, 0.685, region + (vnoise(w * 2.4) - 0.5) * 0.05);
    if (pool > 0.0) {
        vec2 q = w * 0.9 + vec2(T() * 0.06, T() * 0.035);
        vec4 skin = voronoi(q + 0.6 * vec2(fbm2(q * 1.3 + T() * 0.05), fbm2(q * 1.3 + 20.0)));
        float hot = mix(1.0, 0.22, smoothstep(0.02, 0.26, skin.y)) * (0.8 + 0.4 * vnoise(q * 3.0));
        t = mix(t, hot, pool);
        g.albedo = mix(g.albedo, vec3(0.03, 0.012, 0.008), pool);
        g.h = mix(g.h, -0.05 + skin.y * 0.10, pool);
    }
    t = bands(clamp(t, 0.0, 1.0), 9.0, px);
    g.emit = molten(t);
    return g;
}

Ground tides(vec2 w, ivec2 px, float elev) {
    Ground g;
    float big = fbm(w * 0.2 + u.style.y), mid = fbm(w * 0.9 + 8.0);
    float ripple = 0.5 + 0.5 * sin(w.y * 8.0 + w.x * 1.4 + fbm(w * vec2(0.55, 0.9)) * 10.0);
    float v = big * 0.45 + mid * 0.3 + ripple * 0.26;
    vec3 dry = ramp(vec3(0.150, 0.108, 0.066), vec3(0.235, 0.174, 0.108), vec3(0.330, 0.255, 0.165), vec3(0.450, 0.365, 0.245), bands(v, 7.0, px));
    vec3 wet = ramp(vec3(0.030, 0.034, 0.034), vec3(0.052, 0.055, 0.050), vec3(0.082, 0.082, 0.068), vec3(0.125, 0.118, 0.092), bands(v, 7.0, px));
    float shore = smoothstep(3.9, 5.0, elev + (mid - 0.5) * 1.6);
    g.albedo = mix(wet, dry, shore);
    g.h = ripple * 0.045 + mid * 0.09 + shore * 0.10;
    g.gloss = mix(0.80, 0.14, shore);
    g.mat = MAT_GROUND;
    g.emit = vec3(0);
    // weed below the tide line, shells above it
    float weed = (1.0 - shore) * smoothstep(0.56, 0.66, fbm(w * vec2(0.8, 0.5) + 33.0) + (h21(vec2(px)) - 0.5) * 0.18);
    g.albedo = mix(g.albedo, ramp(vec3(0.010, 0.026, 0.020), vec3(0.020, 0.052, 0.032), vec3(0.044, 0.088, 0.040), vec3(0.09, 0.13, 0.05), h21(vec2(px) + 2.0)), weed * 0.9);
    g.h += weed * 0.06 * h21(vec2(px) + 6.0);
    vec4 p = voronoi(w * 2.2 + 3.0);
    float keep = step(0.86, h21(p.zw + 5.0)), size = 0.10 + 0.17 * h21(p.zw + 8.0), stone = keep * smoothstep(size, size - 0.09, p.x);
    g.albedo = mix(g.albedo, mix(vec3(0.13, 0.13, 0.14), vec3(0.62, 0.55, 0.47), step(0.6, h21(p.zw))), stone);
    g.h += stone * 0.13;
    // tide pools glint between the ripples
    float pool = (1.0 - shore) * smoothstep(0.40, 0.35, fbm(w * 0.5 + 77.0));
    g.albedo = mix(g.albedo, vec3(0.018, 0.050, 0.060), pool * 0.85);
    g.gloss = mix(g.gloss, 0.97, pool);
    g.h = mix(g.h, 0.0, pool);
    return g;
}

Ground shroud(vec2 w, ivec2 px) {
    Ground g;
    float big = fbm(w * 0.2 + u.style.y), mid = fbm(w * 1.0 + 8.0), fine = h21(vec2(px));
    float v = big * 0.5 + mid * 0.45 + fine * 0.16 - 0.08;
    g.albedo = ramp(vec3(0.013, 0.020, 0.022), vec3(0.024, 0.038, 0.036), vec3(0.044, 0.064, 0.050), vec3(0.082, 0.102, 0.068), bands(v, 7.0, px));
    g.h = mid * 0.16 + fine * 0.05;
    g.gloss = 0.30;
    g.mat = MAT_GROUND;
    g.emit = vec3(0);
    float mire = smoothstep(0.42, 0.37, fbm(w * 0.38 + 21.0));
    g.albedo = mix(g.albedo, vec3(0.010, 0.022, 0.026), mire * 0.9);
    g.gloss = mix(g.gloss, 0.95, mire);
    g.h = mix(g.h, 0.0, mire);
    // mycelium: pulses travel along the veins
    float a = fbm(w * 0.62 + 5.0), b = fbm(w * 1.5 + 60.0);
    float vein = smoothstep(0.022, 0.004, abs(a - 0.5)) + 0.6 * smoothstep(0.020, 0.004, abs(b - 0.52)) * smoothstep(0.44, 0.56, big);
    float pulse = 0.30 + 0.70 * pow(0.5 + 0.5 * sin(T() * 1.1 - a * 60.0 - w.x * 1.3 + w.y * 0.9), 3.0);
    g.emit += vec3(0.02, 0.62, 0.46) * bands(vein, 3.0, px) * pulse * 0.42 * (1.0 - mire);
    g.albedo = mix(g.albedo, vec3(0.05, 0.13, 0.11), clamp(vein, 0.0, 1.0) * 0.6);
    // caps
    vec4 c = voronoi(w * 1.35 + 2.0);
    float keep = step(0.87, h21(c.zw + 4.0)), size = 0.13 + 0.17 * h21(c.zw + 9.0), cap = keep * smoothstep(size, size - 0.05, c.x);
    float glow = 0.55 + 0.45 * sin(T() * 0.8 + h21(c.zw) * 20.0);
    g.albedo = mix(g.albedo, vec3(0.22, 0.10, 0.30), cap);
    g.h += cap * 0.30 * sqrt(max(0.0, 1.0 - c.x * c.x / (size * size)));
    g.emit += cap * smoothstep(0.35, 0.95, c.x / size) * vec3(0.60, 0.16, 0.95) * glow * 1.1;
    return g;
}

float craters(vec2 w, float scale, float keep, out float inside) {
    vec2 p = w * scale, n = floor(p);
    float h = 0.0;
    inside = 0.0;
    for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) {
        vec2 c = n + vec2(i, j);
        if (h21(c + 40.0) > keep) continue;
        float r = 0.16 + 0.30 * h21(c + 11.0) * h21(c + 12.0) + 0.05, d = length(p - c - 0.25 - 0.5 * h22(c)) / r;
        if (d > 1.9) continue;
        float bowl = d < 1.0 ? (d * d - 1.0) * 0.40 : 0.0, rim = 0.20 * exp(-pow((d - 1.03) * 5.0, 2.0)) + 0.10 * max(0.0, 1.0 - abs(d - 1.0));
        h += (bowl + rim) * r / scale;
        inside = max(inside, smoothstep(1.0, 0.6, d));
    }
    return h;
}

Ground moon(vec2 w, ivec2 px) {
    Ground g;
    float big = fbm(w * 0.13 + u.style.y), mid = fbm(w * 1.0 + 8.0), fine = vnoise(w * 7.0), a, b, c;
    float calm = 1.0 - 0.85 * g_stain.w;
    float h = craters(w, 0.13, 0.62, a) * calm + craters(w + 31.0, 0.42, 0.40, b) * calm + craters(w + 77.0, 1.5, 0.30, c);
    float v = big * 0.6 + mid * 0.3 + fine * 0.2 - 0.05 - a * 0.10;
    g.albedo = ramp(vec3(0.090, 0.090, 0.098), vec3(0.140, 0.138, 0.142), vec3(0.205, 0.200, 0.198), vec3(0.300, 0.290, 0.280), bands(v, 7.0, px));
    g.h = 0.4 + h + mid * 0.10 + fine * 0.035;
    g.gloss = 0.05;
    g.mat = MAT_GROUND;
    g.emit = vec3(0);
    vec4 p = voronoi(w * 2.4 + 9.0);
    float keep = step(0.86, h21(p.zw + 5.0)), size = 0.09 + 0.22 * h21(p.zw + 8.0), stone = keep * smoothstep(size, size - 0.10, p.x);
    g.albedo = mix(g.albedo, vec3(0.26), stone * 0.8);
    g.h += stone * 0.16;
    return g;
}

Ground eden(vec2 w, ivec2 px) {
    Ground g;
    float big = fbm(w * 0.17 + u.style.y), mid = fbm(w * 0.8 + 8.0);
    float gust = fbm(w * vec2(0.30, 0.55) - vec2(T() * 0.55, T() * 0.16));
    float blade = h21(vec2(px.x, px.y + int(3.0 * h21(vec2(px.x, 9)))) );
    float v = big * 0.35 + mid * 0.30 + blade * 0.26 + (gust - 0.5) * 0.55 + 0.03;
    g.albedo = ramp(vec3(0.018, 0.042, 0.032), vec3(0.036, 0.076, 0.040), vec3(0.076, 0.118, 0.046), vec3(0.185, 0.180, 0.070), bands(v, 7.0, px));
    g.h = mid * 0.12 + blade * 0.055 + gust * 0.08;
    g.gloss = 0.22;
    g.mat = MAT_GROUND;
    g.emit = vec3(0);
    float path = smoothstep(0.045, 0.015, abs(fbm(w * 0.19 + 91.0) - 0.5) - 0.015 * vnoise(w * 4.0));
    g.albedo = mix(g.albedo, ramp(vec3(0.060, 0.044, 0.034), vec3(0.094, 0.070, 0.052), vec3(0.140, 0.106, 0.076), vec3(0.195, 0.152, 0.108), bands(mid + 0.2 * h21(vec2(px)), 5.0, px)), path);
    g.h = mix(g.h, mid * 0.05, path);
    float field = smoothstep(0.52, 0.62, fbm(w * 0.42 + 13.0)) * (1.0 - path);
    float kind = h21(floor(w * 0.31) + 6.0), bloom = step(0.945, h21(vec2(px) + 55.0)) * field;
    vec3 petal = kind < 0.4 ? vec3(0.72, 0.16, 0.34) : kind < 0.75 ? vec3(0.30, 0.42, 0.90) : vec3(0.95, 0.72, 0.22);
    g.albedo = mix(g.albedo, petal, bloom);
    g.h += bloom * 0.1;
    return g;
}

Ground soil(int style, vec2 w, ivec2 px, float elev) {
    switch (style) {
    case STYLE_FROST: return frost(w, px);
    case STYLE_INFERNO: return inferno(w, px);
    case STYLE_TIDES: return tides(w, px, elev);
    case STYLE_SHROUD: return shroud(w, px);
    case STYLE_MOON: return moon(w, px);
    case STYLE_EDEN: return eden(w, px);
    default: return scar(w, px);
    }
}

Ground rock(int style, vec2 w, ivec2 px, float field, Ground base) {
    Ground g;
    vec2 q = w * 1.15 + 0.35 * vec2(fbm2(w * 1.9 + 3.0), fbm2(w * 1.9 + 44.0));
    vec4 c = voronoi(q), c2 = voronoi(q * 2.3 + 11.0);
    float id = h21(c.zw + 1.0), rise = smoothstep(0.50, 0.68, field), core = smoothstep(0.60, 1.0, field);
    vec2 tilt = h22(c.zw + 20.0) - 0.5;
    float facet = dot(tilt, q - c.zw - 0.5) * 0.55 + id * 0.30, chip = dot(h22(c2.zw) - 0.5, q * 2.3 + 11.0 - c2.zw - 0.5) * 0.14;
    float seam = smoothstep(0.07, 0.01, c.y);
    g.h = rise * (0.88 + 0.22 * core + facet + chip) - seam * 0.16 * rise;
    g.h = max(g.h, base.h * (1.0 - rise));
    vec3 a, b, d;
    if (style == STYLE_FROST) { a = vec3(0.045, 0.065, 0.100); b = vec3(0.085, 0.120, 0.170); d = vec3(0.150, 0.200, 0.260); }
    else if (style == STYLE_INFERNO) { a = vec3(0.016, 0.012, 0.014); b = vec3(0.036, 0.027, 0.028); d = vec3(0.075, 0.055, 0.050); }
    else if (style == STYLE_TIDES) { a = vec3(0.045, 0.050, 0.050); b = vec3(0.090, 0.092, 0.084); d = vec3(0.160, 0.155, 0.130); }
    else if (style == STYLE_SHROUD) { a = vec3(0.018, 0.024, 0.032); b = vec3(0.036, 0.046, 0.054); d = vec3(0.066, 0.080, 0.080); }
    else if (style == STYLE_MOON) { a = vec3(0.100, 0.100, 0.108); b = vec3(0.170, 0.168, 0.172); d = vec3(0.270, 0.262, 0.256); }
    else if (style == STYLE_EDEN) { a = vec3(0.070, 0.062, 0.058); b = vec3(0.130, 0.112, 0.096); d = vec3(0.215, 0.185, 0.150); }
    else { a = vec3(0.042, 0.044, 0.054); b = vec3(0.080, 0.082, 0.094); d = vec3(0.140, 0.138, 0.146); }
    float v = id * 0.55 + fbm(w * 2.3 + 5.0) * 0.55 - 0.05;
    v = bands(v, 6.0, px);
    g.albedo = v < 0.5 ? mix(a, b, v * 2.0) : mix(b, d, v * 2.0 - 1.0);
    g.albedo *= 1.0 - 0.55 * seam;
    g.albedo *= mix(0.55, 1.0, smoothstep(0.50, 0.62, field));
    g.gloss = 0.26;
    g.mat = MAT_ROCK;
    g.emit = vec3(0);
    if (style == STYLE_FROST) { // snow lies on the flat tops
        float snow = smoothstep(0.50, 0.62, core * 0.55 + fbm(w * 1.4) * 0.55 - abs(tilt.x + tilt.y) * 0.25);
        g.albedo = mix(g.albedo, mix(vec3(0.46, 0.57, 0.70), vec3(0.80, 0.86, 0.92), bands(fbm2(w * 2.0), 3.0, px)), snow);
        g.h += snow * 0.10;
        g.gloss = mix(g.gloss, 0.32, snow);
    } else if (style == STYLE_INFERNO) {
        float hot = smoothstep(0.52, 0.72, fbm(w * 0.31 + 14.0)) * smoothstep(0.050, 0.0, c.y) * rise;
        g.emit = molten(bands(hot * (0.7 + 0.3 * sin(T() + id * 9.0)), 5.0, px));
    } else if (style == STYLE_SHROUD) {
        float moss = smoothstep(0.50, 0.62, fbm(w * 1.1 + 31.0));
        g.albedo = mix(g.albedo, vec3(0.030, 0.075, 0.055), moss * 0.8);
        g.emit = vec3(0.02, 0.55, 0.42) * step(0.985, h21(vec2(px))) * moss * (0.5 + 0.5 * sin(T() * 1.7 + h21(vec2(px) + 1.0) * 30.0));
    } else if (style == STYLE_EDEN || style == STYLE_SCAR) {
        float moss = smoothstep(0.54, 0.66, fbm(w * 1.2 + 31.0) + (style == STYLE_EDEN ? 0.06 : -0.03)) * core;
        g.albedo = mix(g.albedo, style == STYLE_EDEN ? vec3(0.075, 0.115, 0.040) : vec3(0.050, 0.070, 0.040), moss * 0.85);
        g.h += moss * 0.04 * h21(vec2(px));
    }
    return g;
}

Ground surface(vec2 w) {
    const int style = STYLE;
    ivec2 px = ivec2(floor(w * 16.0));
    // Rock keeps close to its tiles because it blocks the way; liquids and soils spread freely over tile borders.
    vec2 bend = vec2(fbm(w * 0.75 + 7.0), fbm(w * 0.75 + 57.0)) - 0.5;
    vec4 f = fields(w), loose = fields(w + bend * 1.9), stain = g_stain;
    f.yz = loose.yz;
    float wob = (fbm(w * 2.1 + 7.0) - 0.5) * 0.34;
    Ground g = soil(style, w, px, f.z);
    // water: deep and shallow tones, foam on the shore
    float water = f.y + wob * 0.7 * smoothstep(0.0, 0.25, f.y) * smoothstep(1.0, 0.75, f.y);
    if (water > 0.5) {
        float depth = smoothstep(0.5, 0.95, water), t = T();
        vec2 p = w * 1.3;
        float a = fbm2(p + vec2(t * 0.22, t * 0.10)), b = fbm2(p * 1.9 - vec2(t * 0.16, t * 0.25) + 30.0);
        float net = pow(1.0 - abs(a + b - 1.0), 9.0);
        g.albedo = mix(u.water2.rgb, u.water.rgb, bands(depth * 0.8 + a * 0.3, 6.0, px));
        g.albedo += u.water2.rgb * bands(net, 3.0, px) * 0.55 * (1.0 - depth * 0.6);
        float foam = smoothstep(0.60, 0.52, water + 0.05 * sin(t * 1.3 + w.x * 2.0 + w.y * 1.3)) * step(0.35, vnoise(w * 7.0 + t * 0.6));
        g.albedo = mix(g.albedo, vec3(0.62, 0.72, 0.74), foam * 0.8);
        g.h = (a * 0.14 + b * 0.09) * u.water.w;
        g.gloss = mix(0.985, 0.35, foam);
        g.mat = MAT_WATER;
        g.emit = vec3(0);
    } else if (water > 0.36) {
        g.albedo *= mix(1.0, 0.5, smoothstep(0.36, 0.46, water));
        g.gloss = max(g.gloss, 0.8 * smoothstep(0.36, 0.46, water));
    }
    // stains under ore, coal and oil so deposits sit in the soil
    uint c = cell(ivec2(floor(w)));
    if (stain.x + stain.y + stain.z > 0.01) {
        float ragged = wob * 0.8 + (h21(vec2(px) + 31.0) - 0.5) * 0.22;
        vec3 r = smoothstep(vec3(0.42, 0.42, 0.44), vec3(0.72, 0.72, 0.56), stain.xyz + ragged * vec3(1.0, 1.0, 0.45));
        g.albedo = mix(g.albedo, vec3(0.135, 0.060, 0.032) * (0.7 + 0.6 * h21(vec2(px))), r.x * 0.62);
        g.albedo = mix(g.albedo, vec3(0.016, 0.017, 0.022) * (0.7 + 0.6 * h21(vec2(px))), r.y * 0.66);
        if (r.z > 0.0) { // crude: a black mirror with a slow oily sheen
            float film = fbm2(w * 1.6 + vec2(T() * 0.07, -T() * 0.05));
            g.albedo = mix(g.albedo, vec3(0.010, 0.008, 0.011) + 0.020 * max(vec3(0), sin(film * 26.0 + vec3(0.0, 2.1, 4.2))) * smoothstep(0.55, 0.9, film), r.z);
            g.gloss = mix(g.gloss, 0.96, r.z);
            g.h = mix(g.h, 0.10 * film, r.z);
        }
    }
    float field = f.x + wob * smoothstep(0.02, 0.3, f.x);
    if (field > 0.40) {
        g.albedo *= mix(1.0, 0.45, smoothstep(0.40, 0.50, field));
        if (field > 0.5) g = rock(style, w, px, field, g);
    }
    if ((uint(c_lit(c)) & 2u) != 0u) { // sensor sweep
        vec2 o = abs(fract(w) - 0.5);
        float line = step(0.46, max(o.x, o.y)), sweep = pow(fract(T() * 0.45 - length(w - floor(w / 64.0) * 64.0) * 0.06), 6.0);
        g.emit += vec3(0.03, 0.30, 0.38) * (line * 0.5 + sweep * 0.7 + 0.06);
    }
    float void_edge = 1.0 - smoothstep(0.25, 1.0, f.w);
    g.albedo *= void_edge;
    g.emit *= void_edge;
    g_void = 1.0 - void_edge;
    return g;
}

void main() {
    vec2 w = u.scene.xy + gl_FragCoord.xy * u.scene.w;
    if (STYLE == STYLE_NONE) {
        o_albedo = vec4(0, 0, 0, 1);
        o_shape = vec4(0, 0, 0, 1);
        o_emission = vec4(0, 0, 0, 1);
        o_surface = vec4(0.1, 0, 1, 1);
        return;
    }
    Ground g = surface(w);
    o_albedo = vec4(g.albedo, 1.0);
    o_shape = vec4(0, 0, max(g.h, 0.0), 1.0);
    o_emission = vec4(g.emit * u.style.z, 1.0);
    o_surface = vec4(g.gloss, g.mat / 15.0, g_void, 1.0);
}
