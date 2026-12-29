// SPDX-FileCopyrightText: 2026 admiraly
// SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
// Vertex side of every placed mesh: picks the instance the culling pass chose, moves plants in the wind, turns
// far-away plants into a picture that faces the camera.
layout(location = 0) in vec3 in_pos;
layout(location = 1) in vec4 in_normal;
layout(location = 2) in vec4 in_tangent;
layout(location = 3) in vec2 in_uv;
layout(location = 4) in vec4 in_color; // r bend, g flutter, b tint, a occlusion

struct Placed { vec3 p; vec3 n; vec4 t; vec2 uv; uint material; uint tint; float fade; float seed; vec4 view_mix; };

vec3 sway(vec3 p, vec3 root, float bend, float flutter, float seed, float strength) {
    float t = g.view.w;
    float gust = textureLod(t_noise, (root.xz - g.wind.xy * t * 5.0) * 0.011, 0.0).b;
    float s = strength * g.wind.z * (0.35 + 1.3 * gust);
    vec2 lean = g.wind.xy * (0.55 + 0.45 * sin(t * 1.15 + seed * 40.0)) * s;
    vec2 cross_wind = vec2(-g.wind.y, g.wind.x) * sin(t * 1.9 + seed * 57.0) * 0.25 * s;
    p.xz += (lean + cross_wind) * bend;
    float ph = dot(p, vec3(2.1, 1.3, 1.7)) + seed * 20.0;
    p += vec3(sin(t * 5.3 + ph), 0.6 * sin(t * 6.1 + ph * 1.3), cos(t * 4.7 + ph * 0.7)) * (0.035 * flutter * s);
    return p;
}

Placed place(uint entry, float proj) {
    Placed o;
    Inst i = insts[entry & 0xFFFFFu];
    Draw d = draws[entry >> 20];
    Material m = materials[d.material];
    vec3 root = i.pos - g.cam.xyz;
    o.material = d.material;
    o.tint = i.tint;
    o.seed = i.seed;
    o.uv = in_uv;
    o.view_mix = vec4(0.0);
    vec3 c = root + rotate(i.rot, d.sphere.xyz * i.scale);
    // blend between two levels of detail by size on screen
    float size = d.sphere.w * i.scale * proj / max(length(c), 1e-3);
    o.fade = 1.0;
    if (d.near_size > 0.0) o.fade = min(o.fade, sat((d.near_size * 1.12 - size) / (d.near_size * 0.12)));
    if (d.far_size > 0.0 && size < d.far_size * 1.12) o.fade = -sat((size - d.far_size) / (d.far_size * 0.12)) - 1e-4;
    if ((m.flags & MAT_IMPOSTOR) != 0u) {
        // eight pictures around the trunk; the nearest two are mixed
        vec3 to = normalize(-c * vec3(1.0, 0.0, 1.0) + vec3(1e-4, 0.0, 0.0));
        if (PROJ_LIGHT) to = normalize(g.light.xyz * vec3(1.0, 0.0, 1.0) + vec3(1e-4, 0.0, 0.0));
        vec3 side = vec3(to.z, 0.0, -to.x);
        float r = d.sphere.w * i.scale;
        o.p = c + side * (in_pos.x * r) + vec3(0.0, in_pos.y * r, 0.0);
        vec3 local = rotate(vec4(-i.rot.xyz, i.rot.w), to);
        float a = atan(local.x, local.z) / (2.0 * PI) * 8.0;
        float a0 = floor(a);
        o.view_mix = vec4(mod(a0, 8.0), mod(a0 + 1.0, 8.0), a - a0, 0.0);
        o.n = to;
        o.t = vec4(side, 1.0);
        return o;
    }
    vec3 lp = in_pos * i.scale;
    o.p = root + rotate(i.rot, lp);
    if ((m.flags & MAT_WIND) != 0u) o.p = sway(o.p, i.pos, in_color.r, in_color.g, i.seed, m.emissive.w);
    o.n = rotate(i.rot, in_normal.xyz);
    o.t = vec4(rotate(i.rot, in_tangent.xyz), in_tangent.w);
    return o;
}
