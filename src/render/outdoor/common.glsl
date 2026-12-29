// SPDX-FileCopyrightText: 2026 admiraly
// SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
// Shared by every outdoor shader: the frame's constants, the global set, lighting, fog and small helpers.
// Space: "region" space is metres around the region's origin (a few km at most); shading positions are region space
// minus the camera, so the camera sits at 0.
#extension GL_EXT_nonuniform_qualifier : require
const float PI = 3.14159265;

layout(set = 0, binding = 0, std140) uniform Globals {
    mat4 vp;             // camera-relative position -> clip (reversed Z, infinite far)
    mat4 inv_vp;
    vec4 cam;            // xyz camera in region space, w near plane
    vec4 view;           // xy render size, z proj_y (1 / tan(fov_y / 2)), w time in seconds
    vec4 fwd;            // xyz camera forward, w exposure bias
    vec4 light;          // xyz direction towards the light that casts shadows (sun or moon), w 1 = sun, 0 = moon
    vec4 sun;            // xyz direction towards the sun, w sun strength
    vec4 moon;           // xyz direction towards the moon, w moon strength
    vec4 wind;           // xy direction, z strength 0..1, w storm 0..1
    vec4 fog;            // x density at sea level (1/m), y falloff height (m), z cloud cover 0..1, w wetness 0..1 (rain)
    vec4 ground;         // x half size of the region (m), y height grid spacing (m), z grid points per side, w detail quality
    vec4 water;          // x level, y wave height scale, z shore wave height, w 1 when there is a sea
    vec4 wave_len;       // xyz tile length of each wave layer (m), w seconds between the two sky maps
    vec4 storm;          // xy direction towards the storm at sea (unit), z its strength, w lightning flash
    vec4 sky;            // x blend between the two sky maps, y last mip, zw cloud drift since the newer map (m)
    vec4 shadow;         // x map texel (1 / size), y cascades, z distance the shadows fade out, w softness quality
    mat4 shadow_vp[4];   // region space minus the camera -> cascade clip space
    vec4 shadow_size;    // metres per texel of each cascade
    vec4 lights[64];     // point lights: xyz camera-relative, w radius; then rgb, w spare
    vec4 layer[8];       // kinds of ground: x metres one picture covers, y strength of the normals, z soaks up water, w grass
    vec4 grass;          // rgb, w height of the tallest blades (m)
    vec4 dry_grass;      // rgb
    vec4 absorb;         // rgb light lost per metre of water, w height of the hills outside of the region (m)
    vec4 deep;           // rgb what deep water sends back
    uvec4 count;         // x point lights, y frame number, z quality flags, w layers: 8 bits their number, 8 bits which are rock, 8 bits the one on slopes
} g;
#define Q_LOW 1u         // built-in graphics: fewer texture reads

#ifndef LIGHT_WRITE
#define LIGHT_WRITE readonly
#endif
layout(set = 0, binding = 1, std430) LIGHT_WRITE buffer LightState {
    vec4 sh[9];          // sky light, irradiance / pi as spherical harmonics
    vec4 direct;         // rgb: light reaching the ground from g.light, before clouds; w exposure
    vec4 horizon;        // average sky colour near the horizon
    vec4 meter;          // x log luminance target, y smoothed
} L;

struct Inst { vec4 rot; vec3 pos; float scale; uint mesh; uint tint; float seed; uint flags; };
layout(set = 0, binding = 2, std430) readonly buffer Insts { Inst insts[]; };
struct Draw { uint material; uint lod; float near_size; float far_size; vec4 sphere; };
layout(set = 0, binding = 3, std430) readonly buffer Draws { Draw draws[]; };
layout(set = 0, binding = 4, std430) readonly buffer Visible { uint visible[]; };
struct Material {
    vec4 color;          // linear rgba
    uint albedo, normal, arm, flags;   // texture numbers (0xFFFFFFFF none), MAT_*
    float rough, metal, normal_scale, cutoff;
    vec4 emissive;       // rgb, w: wind strength
};
layout(set = 0, binding = 5, std430) readonly buffer Materials { Material materials[]; };
#define MAT_FOLIAGE 1u
#define MAT_WIND 2u
#define MAT_IMPOSTOR 4u
#define MAT_SKIN 8u
#define MAT_CLOTH 16u
#define MAT_TINT_MASK 32u   // the instance tint applies where the vertex colour's blue says so
#define MAT_HAIR 64u
#define NONE 0xFFFFFFFFu

layout(set = 0, binding = 6) uniform sampler2DArrayShadow t_shadow;
layout(set = 0, binding = 7) uniform sampler2D t_sky[2];       // half-sphere, octahedral, with mips
layout(set = 0, binding = 8) uniform sampler2D t_height;       // r: ground height, g: metres to the shoreline (+ land)
layout(set = 0, binding = 9) uniform sampler2D t_shares0;
layout(set = 0, binding = 10) uniform sampler2D t_shares1;
layout(set = 0, binding = 11) uniform sampler2DArray t_ground_a; // rgb albedo, a height
layout(set = 0, binding = 12) uniform sampler2DArray t_ground_n; // rg normal, b roughness, a occlusion
layout(set = 0, binding = 13) uniform sampler2DArray t_wave_d; // xyz displacement, w crest foam
layout(set = 0, binding = 14) uniform sampler2DArray t_wave_n; // rg slope, ba slope squared
layout(set = 0, binding = 15) uniform sampler2D t_noise;       // rgba tiling noise at four scales
layout(set = 0, binding = 16) uniform sampler2D t_shade;       // r sky visibility at the ground, g top of the canopy (m / 40), b canopy cover
layout(set = 0, binding = 17) uniform sampler2D t_trans;       // atmosphere transmittance
layout(set = 0, binding = 18, std430) readonly buffer Blades { uvec4 blades[]; };
layout(set = 0, binding = 20) uniform sampler2D tex[];

float sat(float x) { return clamp(x, 0.0, 1.0); }
vec3 rotate(vec4 q, vec3 v) { return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v); }
// Interleaved gradient noise: a stable screen pattern whose neighbours differ as much as possible.
float ign(vec2 p) { return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715)))); }
// Scattered numbers from a place, without a sine (after D. Hoskins).
vec2 hash2(vec2 p) { vec3 q = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973)); q += dot(q, q.yzx + 33.33); return fract((q.xx + q.yz) * q.zy); }
float hash1(vec2 p) { vec3 q = fract(vec3(p.xyx) * 0.1031); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }

/* ---- sky map: directions of the upper half-sphere on a square ---- */
vec2 sky_uv(vec3 d) {
    d.y = max(d.y, 0.0);
    vec2 p = d.xz / (abs(d.x) + d.y + abs(d.z));
    return vec2(p.x + p.y, p.x - p.y) * 0.5 + 0.5;
}
vec3 sky_dir(vec2 uv) {
    vec2 e = uv * 2.0 - 1.0;
    vec2 p = vec2(e.x + e.y, e.x - e.y) * 0.5;
    return normalize(vec3(p.x, 1.0 - abs(p.x) - abs(p.y), p.y));
}
vec3 sky_light(vec3 d, float lod) {
    vec2 uv = sky_uv(d);
    return mix(textureLod(t_sky[0], uv, lod).rgb, textureLod(t_sky[1], uv, lod).rgb, g.sky.x);
}
// Sky for the background and mirror-like water: the clouds keep drifting between two updates of the map.
vec3 sky_sharp(vec3 d) {
    vec3 c = d;
    if (d.y > 0.02) {
        c = normalize(vec3(d.x, d.y, d.z) + vec3(g.sky.z, 0.0, g.sky.w) * (d.y / 1800.0));
    }
    vec3 o = d;
    if (d.y > 0.02) {
        o = normalize(vec3(d.x, d.y, d.z) + vec3(g.sky.z, 0.0, g.sky.w) * (d.y / 1800.0) - vec3(g.wind.x, 0.0, g.wind.y) * (d.y / 1800.0) * 14.0 * g.wave_len.w);
    }
    return mix(textureLod(t_sky[0], sky_uv(o), 0.0).rgb, textureLod(t_sky[1], sky_uv(c), 0.0).rgb, g.sky.x);
}

vec3 sky_diffuse(vec3 n) { // irradiance / pi from the sky and the ground's bounce
    return g.storm.w * vec3(0.016, 0.021, 0.032) + max(L.sh[0].rgb + L.sh[1].rgb * n.y + L.sh[2].rgb * n.z + L.sh[3].rgb * n.x + L.sh[4].rgb * (n.x * n.y) +
               L.sh[5].rgb * (n.y * n.z) + L.sh[6].rgb * (3.0 * n.z * n.z - 1.0) + L.sh[7].rgb * (n.x * n.z) +
               L.sh[8].rgb * (n.x * n.x - n.y * n.y), vec3(0.0));
}

/* ---- haze ---- */
// How much of the light from p (camera-relative) reaches the camera, through haze that thins with height.
float fog_keep(vec3 p) {
    float dist = length(p);
    float h = g.fog.y;
    float a = exp(-max(g.cam.y - g.water.x, 0.0) / h);
    float t = p.y / h;
    float k = abs(t) > 1e-3 ? (1.0 - exp(-t)) / t : 1.0;
    return exp(-g.fog.x * dist * a * k);
}
vec3 fog_color(vec3 d) {
    d.y = max(d.y, 0.0) * 0.6 + 0.02;
    return sky_light(normalize(d), 4.0);
}
vec3 apply_fog(vec3 c, vec3 p) {
    float k = fog_keep(p);
    return c * k + fog_color(normalize(p)) * (1.0 - k);
}

/* ---- the region's ground ---- */
vec2 region_uv(vec2 xz) { return (xz + g.ground.x) / (g.ground.y * (g.ground.z - 1.0)) * ((g.ground.z - 1.0) / g.ground.z) + 0.5 / g.ground.z; }
// Exactly the two triangles per cell that sutekh/outdoor.h promises, so feet touch what is drawn.
float ground_height(vec2 xz) {
    vec2 gp = clamp((xz + g.ground.x) / g.ground.y, vec2(0.0), vec2(g.ground.z - 1.001));
    ivec2 i = ivec2(gp);
    vec2 f = gp - vec2(i);
    float h10 = texelFetch(t_height, i + ivec2(1, 0), 0).r;
    float h01 = texelFetch(t_height, i + ivec2(0, 1), 0).r;
    if (f.x + f.y <= 1.0) {
        float h00 = texelFetch(t_height, i, 0).r;
        return h00 + (h10 - h00) * f.x + (h01 - h00) * f.y;
    }
    float h11 = texelFetch(t_height, i + ivec2(1, 1), 0).r;
    return h11 + (h01 - h11) * (1.0 - f.x) + (h10 - h11) * (1.0 - f.y);
}
vec3 ground_normal(vec2 xz) {
    vec2 uv = region_uv(xz);
    float e = 1.0 / g.ground.z;
    float l = texture(t_height, uv - vec2(e, 0.0)).r, r = texture(t_height, uv + vec2(e, 0.0)).r;
    float d = texture(t_height, uv - vec2(0.0, e)).r, u = texture(t_height, uv + vec2(0.0, e)).r;
    return normalize(vec3(l - r, 2.0 * g.ground.y, d - u));
}

/* ---- the sea's edge ---- */
// The swash: how far above the calm level the water currently runs up the beach at xz (m), and how wet the sand is.
float swash(vec2 xz, float t) {
    float a = textureLod(t_noise, xz * 0.0043, 0.0).b;
    float b = textureLod(t_noise, xz * 0.019 + 0.37, 0.0).b;
    float ph = t * 0.62 + a * 9.0 + b * 1.7;
    float w = sin(ph);
    float s = w * 0.62 + 0.38 * sin(ph * 0.53 + 1.3);
    return g.water.z * (0.42 * s + 0.12 + 0.18 * (b - 0.5));
}

/* ---- shadows ---- */
float shadow_tap(vec3 uvc, float ref) { return texture(t_shadow, vec4(uvc, ref)); }
// 5 x 5 texel tent out of nine hardware-filtered reads (I. Castano's weights): smooth, no noise.
float shadow_soft(vec2 uv, float layer, float z) {
    float ts = g.shadow.x;
    vec2 st = uv / ts;
    vec2 base = floor(st + 0.5);
    vec2 s = st + 0.5 - base;
    base = (base - 0.5) * ts;
    if (g.shadow.w < 0.5) {
        vec2 w0 = 3.0 - 2.0 * s, w1 = 1.0 + 2.0 * s;
        vec2 u = vec2((2.0 - s.x) / w0.x - 1.0, s.x / w1.x + 1.0) * ts;
        vec2 v = vec2((2.0 - s.y) / w0.y - 1.0, s.y / w1.y + 1.0) * ts;
        return (w0.x * w0.y * shadow_tap(vec3(base + vec2(u.x, v.x), layer), z) + w1.x * w0.y * shadow_tap(vec3(base + vec2(u.y, v.x), layer), z) +
                w0.x * w1.y * shadow_tap(vec3(base + vec2(u.x, v.y), layer), z) + w1.x * w1.y * shadow_tap(vec3(base + vec2(u.y, v.y), layer), z)) / 16.0;
    }
    vec2 w0 = 4.0 - 3.0 * s, w1 = vec2(7.0), w2 = 1.0 + 3.0 * s;
    vec3 u = vec3((3.0 - 2.0 * s.x) / w0.x - 2.0, (3.0 + s.x) / w1.x, s.x / w2.x + 2.0) * ts;
    vec3 v = vec3((3.0 - 2.0 * s.y) / w0.y - 2.0, (3.0 + s.y) / w1.y, s.y / w2.y + 2.0) * ts;
    vec3 wx = vec3(w0.x, w1.x, w2.x), wy = vec3(w0.y, w1.y, w2.y);
    float sum = 0.0;
    for (int j = 0; j < 3; j++) {
        for (int i = 0; i < 3; i++) {
            sum += wx[i] * wy[j] * shadow_tap(vec3(base + vec2(u[i], v[j]), layer), z);
        }
    }
    return sum / 144.0;
}
// Fraction of g.light that reaches p (camera-relative) on a surface with normal n.
float sun_shadow(vec3 p, vec3 n) {
    float d = length(p);
    if (d > g.shadow.z) {
        return 1.0;
    }
    float slope = 1.0 - sat(dot(n, g.light.xyz));
    int count = int(g.shadow.y);
    for (int c = 0; c < count; c++) {
        vec4 s = g.shadow_vp[c] * vec4(p + n * (g.shadow_size[c] * (0.8 + 1.8 * slope)), 1.0);
        vec2 e = abs(s.xy);
        if (max(e.x, e.y) < 0.97 && s.z > 0.0 && s.z < 1.0) {
            float lit = shadow_soft(s.xy * 0.5 + 0.5, float(c), s.z);
            return mix(lit, 1.0, smoothstep(g.shadow.z * 0.8, g.shadow.z, d));
        }
    }
    return 1.0;
}
// Shadows of the clouds, drifting over the land.
float cloud_shadow(vec3 p) {
    vec2 w = (p.xz + g.cam.xz + g.light.xz / max(g.light.y, 0.15) * -(p.y + g.cam.y)) + g.wind.xy * g.view.w * 14.0;
    float n = textureLod(t_noise, w * 0.00061, 1.0).b * 0.65 + textureLod(t_noise, w * 0.0019, 1.0).b * 0.35;
    float c = g.fog.z;
    return mix(1.0, 0.16, smoothstep(0.72 - c * 0.55, 0.86 - c * 0.30, n) * smoothstep(0.05, 0.3, c)) * (1.0 - 0.8 * g.wind.w);
}
// Light of the sky that reaches p under trees, eaves and cliffs, from the map made when the region was loaded.
float sky_reach(vec3 p) {
    vec2 xz = p.xz + g.cam.xz;
    vec4 s = textureLod(t_shade, region_uv(xz), 0.0);
    float h = p.y + g.cam.y - textureLod(t_height, region_uv(xz), 0.0).r;
    float top = max(s.g * 40.0, 0.5);
    return mix(1.0, s.r, 1.0 - sat(h / 6.0)) * mix(1.0, 1.0 - 0.58 * s.b, 1.0 - smoothstep(0.35, 1.0, h / top));
}

/* ---- surfaces ---- */
struct Surface { vec3 albedo; vec3 n; vec3 ng; float rough; float metal; float ao; float spec; };

// Environment BRDF, B. Karis' analytic fit, as in the other surface shaders.
vec2 env_brdf(float rough, float nv) {
    vec4 r = rough * vec4(-1.0, -0.0275, -0.572, 0.022) + vec4(1.0, 0.0425, 1.04, -0.04);
    float a = min(r.x * r.x, exp2(-9.28 * nv)) * r.x + r.y;
    return vec2(-1.04, 1.04) * a + r.zw;
}
float ggx(float nh, float nl, float nv, float a2) {
    float d = nh * nh * (a2 - 1.0) + 1.0;
    float vis = 0.5 / max(nl * sqrt(nv * nv * (1.0 - a2) + a2) + nv * sqrt(nl * nl * (1.0 - a2) + a2), 1e-5);
    return a2 / (PI * d * d) * vis;
}
vec3 point_lights(Surface s, vec3 p, vec3 v, vec3 f0) {
    vec3 sum = vec3(0.0);
    float nv = max(dot(s.n, v), 1e-3);
    float a2 = s.rough * s.rough; a2 *= a2;
    for (uint i = 0u; i < g.count.x; i++) {
        vec4 lp = g.lights[i * 2u];
        vec3 d = lp.xyz - p;
        float r2 = dot(d, d);
        if (r2 > lp.w * lp.w) continue;
        vec3 l = d * inversesqrt(r2);
        float nl = dot(s.n, l);
        if (nl <= 0.0) continue;
        float w = r2 / (lp.w * lp.w);
        float att = (1.0 - w * w); att = att * att / (r2 + 0.35);
        vec3 h = normalize(l + v);
        float f = pow(1.0 - max(dot(v, h), 0.0), 5.0);
        sum += g.lights[i * 2u + 1u].rgb * (nl * att) * (s.albedo * (1.0 - s.metal) / PI + (f0 + (1.0 - f0) * f) * ggx(max(dot(s.n, h), 0.0), nl, nv, a2));
    }
    return sum;
}
// Light from the sun or moon, the sky and lamps on a solid surface. p: camera-relative.
vec3 shade(Surface s, vec3 p) {
    vec3 v = normalize(-p);
    vec3 l = g.light.xyz;
    vec3 f0 = mix(vec3(0.08 * s.spec), s.albedo, s.metal);
    float nl = sat(dot(s.n, l));
    float nv = max(dot(s.n, v), 1e-3);
    vec3 c = vec3(0.0);
    float reach = sky_reach(p);
    if (nl > 0.0) {
        float lit = sun_shadow(p, s.ng) * cloud_shadow(p);
        if (lit > 0.0) {
            vec3 h = normalize(v + l);
            float a2 = s.rough * s.rough; a2 *= a2;
            vec3 f = f0 + (1.0 - f0) * pow(1.0 - max(dot(v, h), 0.0), 5.0);
            float spec = ggx(max(dot(s.n, h), 0.0), nl, nv, max(a2, 1e-5));
            c += L.direct.rgb * (lit * nl) * ((1.0 - f) * (1.0 - s.metal) * s.albedo / PI + f * spec);
        }
    }
    vec2 ab = env_brdf(s.rough, nv);
    vec3 r = reflect(-v, s.n);
    float up = sat(r.y * 1.4 + 0.5);
    float occ = s.ao * reach;
    vec3 env = sky_light(vec3(r.x, abs(r.y), r.z), s.rough * g.sky.y * 0.85) * mix(0.22, 1.0, up);
    // corners seen from the front reflect less than their open neighbours
    float so = sat(pow(nv + occ, exp2(-16.0 * s.rough - 1.0)) - 1.0 + occ);
    c += (sky_diffuse(s.n) * s.albedo * (1.0 - s.metal) + env * (f0 * ab.x + ab.y) * (so / max(s.ao, 0.3) * s.ao)) * occ;
    c += point_lights(s, p, v, f0);
    return c;
}
