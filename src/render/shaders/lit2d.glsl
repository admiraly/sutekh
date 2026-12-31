// SPDX-FileCopyrightText: 2026 admiraly
// SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
// Shared declarations of the lit 2D pipeline (su_render_lit2d.c). World units are tiles, x right, y DOWN; heights are
// tiles above the ground. One descriptor set serves every pass.
#ifndef LIT2D_GLSL
#define LIT2D_GLSL

layout(std140, set = 0, binding = 0) uniform Lit {
    vec4 view;        // view rectangle: min.xy, size.xy (tiles)
    vec4 screen;      // target size in pixels, 1 / size
    vec4 scene;       // scene field: origin.xy (tiles), texels per tile, 1 / texels per tile
    vec4 scene_dim;   // used texels, 1 / allocated texels
    ivec4 cells;      // cell window: origin.xy, size.xy
    ivec4 misc;       // light count, previous light field valid, cascades, reserved
    // ---- SuLit2dLook, verbatim ----
    vec4 sun_dir;     // to the light (y down, z up), w: penumbra
    vec4 sun_color;   // rgb, w: volumetric share
    vec4 ambient;     // rgb, w: ambient occlusion strength
    vec4 gi;          // gain, bounce, air extinction per tile, volumetric share
    vec4 fog;         // rgb, density
    vec4 fog_flow;    // noise scale, drift.xy (tiles per second), light scatter
    vec4 lift;        // rgb, saturation
    vec4 gamma;       // rgb, contrast
    vec4 gain;        // rgb, vignette
    vec4 weather;     // kind, density, wind.xy (tiles per second)
    vec4 time;        // seconds, heat haze (pixels), grain, lightning 0..1
    vec4 style;       // ground style, seed, emission gain, wetness
    vec4 water;       // deep rgb, wave strength
    vec4 water2;      // shallow rgb, glint
    vec4 gas;         // rgb, density
    vec4 rim;         // creature rim light rgb, power
} u;

struct Light {
    vec4 pos;         // xy, height, radius
    vec4 color;       // rgb, inner radius without shadows
    vec4 cone;        // direction.xy, cos(outer), cos(inner); cos(outer) <= -1: a point light
};

layout(std430, set = 0, binding = 1) readonly buffer Cells { uint cell_data[]; };
layout(std430, set = 0, binding = 2) readonly buffer Lights { Light lights[]; };

layout(set = 0, binding = 3) uniform sampler2D t_albedo;
layout(set = 0, binding = 4) uniform sampler2D t_emissive;
layout(set = 0, binding = 5) uniform sampler2D t_normal;
// surfaces: 0 albedo, 1 normal.xy + height, 2 emission, 3 gloss, material, rim
layout(set = 0, binding = 6) uniform sampler2D t_ground[4];
layout(set = 0, binding = 7) uniform sampler2D t_scene[4];
layout(set = 0, binding = 8) uniform sampler2D t_view[4];
layout(set = 0, binding = 9) uniform sampler2D t_field[2];   // 0: emission + extinction, 1: height + albedo (mipmapped)
layout(set = 0, binding = 10) uniform sampler2D t_cascade[2];
layout(set = 0, binding = 11) uniform sampler2D t_fluence[3]; // total, x and y moments
layout(set = 0, binding = 12) uniform sampler2D t_light[4];   // z, x, y irradiance vectors, volumetric; .a: AO, sun, -, -

#define MAT_GROUND 0.0
#define MAT_METAL 1.0
#define MAT_ROCK 2.0
#define MAT_WATER 3.0
#define MAT_CREATURE 4.0
#define MAT_CRYSTAL 5.0

#define PI 3.14159265
#define TAU 6.28318531

float lum(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }

float h21(vec2 p) {
    uvec2 q = uvec2(ivec2(p)) * uvec2(1597334673u, 3812015801u);
    uint n = (q.x ^ q.y) * 1597334673u;
    n ^= n >> 15;
    n *= 2246822519u;
    return float(n >> 8) * (1.0 / 16777216.0);
}
vec2 h22(vec2 p) { return vec2(h21(p), h21(p + vec2(127.0, 311.0))); }

float vnoise(vec2 p) {
    vec2 i = floor(p), f = p - i;
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(h21(i), h21(i + vec2(1, 0)), f.x), mix(h21(i + vec2(0, 1)), h21(i + vec2(1, 1)), f.x), f.y);
}
float fbm(vec2 p) {
    float s = 0.0, a = 0.5;
    for (int i = 0; i < 4; i++) {
        s += a * vnoise(p);
        p = mat2(1.6, 1.2, -1.2, 1.6) * p + 17.3;
        a *= 0.5;
    }
    return s * (1.0 / 0.9375);
}
float fbm2(vec2 p) { return (vnoise(p) * 0.66 + vnoise(mat2(1.6, 1.2, -1.2, 1.6) * p + 9.7) * 0.34); }

// x: distance to the nearest point, y: distance to the cell border, zw: cell id
vec4 voronoi(vec2 p) {
    vec2 n = floor(p), f = p - n, mg = vec2(0), mr = vec2(0);
    float md = 8.0;
    for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) {
        vec2 g = vec2(i, j), r = g + 0.15 + 0.7 * h22(n + g) - f;
        float d = dot(r, r);
        if (d < md) { md = d; mr = r; mg = g; }
    }
    float me = 8.0;
    for (int j = -2; j <= 2; j++) for (int i = -2; i <= 2; i++) {
        vec2 g = mg + vec2(i, j), r = g + 0.15 + 0.7 * h22(n + g) - f;
        if (dot(mr - r, mr - r) > 1e-5) me = min(me, dot(0.5 * (mr + r), normalize(r - mr)));
    }
    return vec4(sqrt(md), me, n + mg);
}

float bayer4(ivec2 p) {
    const int m[16] = int[16](0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5);
    return (float(m[(p.x & 3) + ((p.y & 3) << 2)]) + 0.5) / 16.0;
}

#define CELL_OUTSIDE (1u << 20)
#define CELL_CALM (1u << 21)
uint cell(ivec2 t) {
    ivec2 c = t - u.cells.xy;
    if (any(lessThan(c, ivec2(0))) || any(greaterThanEqual(c, u.cells.zw))) return CELL_OUTSIDE;
    return cell_data[c.y * u.cells.z + c.x];
}
bool c_rock(uint c) { return (c & 15u) == 1u; }
float c_elev(uint c) { return float((c >> 4) & 15u); }
float c_water(uint c) { return float((c >> 8) & 15u); }
float c_gas(uint c) { return float((c >> 12) & 3u); }
float c_lit(uint c) { return float((c >> 14) & 3u); }
uint c_deposit(uint c) { return (c >> 16) & 15u; }

vec2 screen_to_world(vec2 px) { return u.view.xy + px * u.screen.zw * u.view.zw; }
vec2 scene_uv(vec2 w) { return (w - u.scene.xy) * u.scene.z * u.scene_dim.zw; }
#endif
