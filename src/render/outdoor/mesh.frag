// SPDX-FileCopyrightText: 2026 admiraly
// SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
// Every placed mesh: props, buildings, rock, bark, leaves, skin and cloth.
#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
layout(constant_id = 0) const bool CUTOUT = false; // leaves and other cut-out pictures: mesh_depth.frag has cut them out already
layout(constant_id = 1) const bool COVERAGE = false; // the target has several samples per pixel
layout(location = 0) in vec3 v_p;
layout(location = 1) in vec3 v_n;
layout(location = 2) in vec4 v_t;
layout(location = 3) in vec2 v_uv;
layout(location = 4) in vec4 v_color;
layout(location = 5) flat in uvec2 v_id;
layout(location = 6) flat in vec2 v_fade;
layout(location = 7) flat in vec4 v_mix;
layout(location = 0) out vec4 o_color;

void main() {
    if (!CUTOUT && v_fade.x < 1.0) {
        // hand over between two levels of detail with a pattern both sides share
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
    } else if (!CUTOUT && COVERAGE) {
        gl_SampleMask[0] = -1;
    }
    Material m = materials[v_id.x];
    vec4 base = m.color;
    vec2 uv = v_uv, uv2 = v_uv;
    bool imp = CUTOUT && (m.flags & MAT_IMPOSTOR) != 0u;
    if (imp) {
        uv = vec2((v_mix.x + v_uv.x) / 8.0, v_uv.y);
        uv2 = vec2((v_mix.y + v_uv.x) / 8.0, v_uv.y);
    }
    vec2 dx = dFdx(v_uv), dy = dFdy(v_uv);
    if (imp) { dx.x /= 8.0; dy.x /= 8.0; }
    if (m.albedo != NONE) {
        vec4 t = textureGrad(tex[nonuniformEXT(m.albedo)], uv, dx, dy);
        if (imp) t = mix(t, textureGrad(tex[nonuniformEXT(m.albedo)], uv2, dx, dy), smoothstep(0.35, 0.65, v_mix.z));
        base *= t;
    }
    Surface s;
    s.ng = normalize(v_n);
    bool back = !gl_FrontFacing && !imp;
    if (back && (m.flags & MAT_FOLIAGE) == 0u) s.ng = -s.ng;
    s.n = s.ng;
    vec3 arm = vec3(1.0, 1.0, 1.0);
    if (m.arm != NONE) arm = textureGrad(tex[nonuniformEXT(m.arm)], uv, dx, dy).rgb;
    if (m.normal != NONE) {
        vec3 tn;
        tn.xy = textureGrad(tex[nonuniformEXT(m.normal)], uv, dx, dy).xy;
        if (imp) tn.xy = mix(tn.xy, textureGrad(tex[nonuniformEXT(m.normal)], uv2, dx, dy).xy, v_mix.z);
        tn.xy = (tn.xy * 2.0 - 1.0) * m.normal_scale;
        tn.z = sqrt(max(1.0 - dot(tn.xy, tn.xy), 0.02));
        vec3 t = v_t.xyz - s.ng * dot(s.ng, v_t.xyz);
        float tl = dot(t, t);
        if (tl > 1e-10) {
            t *= inversesqrt(tl);
            s.n = normalize(t * tn.x + cross(s.ng, t) * (tn.y * (v_t.w < 0.0 ? -1.0 : 1.0)) + s.ng * tn.z);
        }
    }
    vec4 tint = unpackUnorm4x8(v_id.y);
    tint.rgb *= tint.rgb;
    if ((m.flags & MAT_TINT_MASK) != 0u) {
        base.rgb = mix(base.rgb, base.rgb * tint.rgb * 2.0, v_color.b);
    } else if ((m.flags & MAT_FOLIAGE) != 0u) {
        base.rgb *= mix(vec3(0.82, 0.90, 0.80), vec3(1.16, 1.06, 0.92), fract(v_fade.y * 7.31)); // no two plants quite alike
    } else {
        base.rgb *= tint.rgb;
    }
    s.albedo = base.rgb;
    s.rough = clamp(arm.g * m.rough, 0.05, 1.0);
    s.metal = arm.b * m.metal;
    s.ao = arm.r * v_color.a;
    s.spec = 0.5;
    vec2 xz = v_p.xz + g.cam.xz;
    float y = v_p.y + g.cam.y;
    // sea spray and rain darken and polish whatever they reach
    if (g.water.w + g.fog.w > 0.0) {
        float wet = g.fog.w * sat(s.n.y * 1.5) * 0.8;
        if (g.water.w > 0.0) wet = max(wet, 1.0 - smoothstep(g.water.x + 0.1, g.water.x + 0.55, y + (textureLod(t_noise, xz * 0.31 + y * 0.4, 0.0).r - 0.5) * 0.35));
        if (wet > 0.0 && (m.flags & (MAT_FOLIAGE | MAT_SKIN)) == 0u) {
            s.albedo *= mix(1.0, 0.45, wet);
            s.rough = mix(s.rough, min(s.rough, 0.28), wet);
        }
    }
    vec3 c;
    if ((m.flags & MAT_FOLIAGE) != 0u) {
        vec3 l = g.light.xyz, v = normalize(-v_p);
        s.spec = 0.35;
        s.rough = max(s.rough, 0.42);
        float lit = dot(s.n, l);
        float shadow = sun_shadow(v_p, vec3(0.0, 1.0, 0.0)) * cloud_shadow(v_p);
        float reach = sky_reach(v_p);
        float wrap = sat(lit * 0.7 + 0.3);
        // light that shines through the leaf towards the eye
        float through = pow(sat(dot(-v, l) * 0.55 + 0.45), 3.0) * 0.85 + sat(-lit) * 0.35;
        vec3 leaf = s.albedo * vec3(0.92, 1.05, 0.48);
        vec3 h = normalize(l + v);
        float a2 = pow(s.rough, 4.0);
        float spec = ggx(sat(dot(s.n, h)), sat(lit), max(dot(s.n, v), 0.05), a2);
        c = L.direct.rgb * shadow * ((s.albedo * wrap + leaf * through * 0.9) / PI + sat(lit) * spec * 0.04 * s.ao);
        vec3 up = normalize(s.n + vec3(0.0, 0.35, 0.0));
        c += (sky_diffuse(up) * s.albedo + sky_diffuse(-up) * leaf * 0.35) * s.ao * reach;
        c += point_lights(s, v_p, v, vec3(0.03));
    } else {
        if ((m.flags & MAT_HAIR) != 0u) {
            // strands reflect in a ring around the head, not in a spot: the highlight follows the strand's direction
            vec3 l = g.light.xyz, v = normalize(-v_p), h = normalize(l + v);
            vec3 along = normalize(cross(s.ng, v_t.xyz) + s.n * 0.35 * (dot(base.rgb, vec3(1.0)) - 0.4));
            float th = dot(along, h), ring = pow(sqrt(max(1.0 - th * th, 0.0)), 60.0), broad = pow(sqrt(max(1.0 - th * th, 0.0)), 14.0);
            s.spec = 0.12;
            s.rough = 0.85;
            c = shade(s, v_p);
            c += L.direct.rgb * sun_shadow(v_p, s.ng) * sat(dot(s.ng, l) * 0.8 + 0.2) * (ring * 0.035 + broad * s.albedo * 0.35) * s.ao;
        } else if ((m.flags & MAT_SKIN) != 0u) {
            // a little of the light travels under the skin and comes out red at the shadow's edge
            s.spec = 0.42;
            c = shade(s, v_p);
            float nl = dot(s.n, g.light.xyz);
            float edge = sat(nl * 0.5 + 0.5) - sat(nl);
            c += L.direct.rgb * s.albedo * vec3(0.42, 0.11, 0.05) * edge * 0.55 / PI * (0.35 + 0.65 * sun_shadow(v_p, s.ng));
        } else {
            c = shade(s, v_p);
            if ((m.flags & MAT_CLOTH) != 0u) {
                float rim = pow(1.0 - sat(dot(s.n, normalize(-v_p))), 4.0);
                c += sky_diffuse(s.n) * s.albedo * rim * 0.9 * s.ao;
            }
        }
    }
    c += m.emissive.rgb;
    o_color = vec4(apply_fog(c, v_p), 1.0);
}
