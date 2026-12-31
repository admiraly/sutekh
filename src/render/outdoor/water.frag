// SPDX-FileCopyrightText: 2026 admiraly
// SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
// The sea: mirrors the sky (and what stands on the shore), lets the bottom shine through where it is shallow, and
// breaks into foam on crests and along the beach.
#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
layout(set = 1, binding = 0) uniform sampler2D t_scene;  // what has been drawn so far, without haze or water
layout(set = 1, binding = 1) uniform sampler2D t_depth;
layout(location = 0) in vec3 v_p;
layout(location = 1) in vec4 v_rest;
layout(location = 2) in vec3 v_wave;
layout(location = 0) out vec4 o_color;
float eye_depth(float z) { return g.cam.w / max(z, 1e-7); }
vec3 unproject(vec2 uv, float z) { vec4 q = g.inv_vp * vec4(uv * 2.0 - 1.0, z, 1.0); return q.xyz / q.w; }
void main() {
    vec2 xz = v_rest.xy;
    float dist = length(v_p);
    vec3 v = -v_p / dist;
    vec2 uv = gl_FragCoord.xy / g.view.xy;
    float deep = smoothstep(0.1, 4.0, v_rest.z);
    // slopes of the three wave layers; what the distance averages away turns into roughness instead
    vec2 sl = vec2(0.0);
    float lost = 0.0;
    vec2 dx = dFdx(xz), dy = dFdy(xz);
    for (int i = 0; i < 3; i++) {
        vec4 w = textureGrad(t_wave_n, vec3(xz / g.wave_len[i], float(i)), dx / g.wave_len[i], dy / g.wave_len[i]);
        float k = i == 0 ? mix(0.12, 1.0, deep) : mix(0.30, 1.0, deep);
        sl += w.xy * k;
        lost += max(w.z + w.w - dot(w.xy, w.xy), 0.0) * k * k;
    }
    // fine ripples right in front of the camera
    float near = 1.0 - smoothstep(6.0, 40.0, dist);
    if (near > 0.0) {
        vec2 r = xz * 0.83 + g.wind.xy * g.view.w * 0.35, r2 = vec2(xz.y, -xz.x) * 0.61 - g.wind.xy * g.view.w * 0.27;
        sl += ((texture(t_noise, r).rg - 0.5) + (texture(t_noise, r2).gr - 0.5)) * 0.16 * near;
    }
    sl *= g.water.y;
    lost *= g.water.y * g.water.y;
    vec3 n = normalize(vec3(-sl.x, 1.0, -sl.y));
    vec3 face = normalize(cross(dFdy(v_p), dFdx(v_p)));
    if (face.y < 0.0) face = -face;
    n = normalize(n + (face - vec3(0.0, 1.0, 0.0)) * 0.5 * (1.0 - smoothstep(20.0, 90.0, dist)));
    if (dot(n, v) < 0.02) n = normalize(n + v * (0.02 - dot(n, v)));
    float a2 = clamp(0.0016 + lost * 0.55, 0.0016, 0.20);
    float rough = sqrt(sqrt(a2));

    // what lies below
    float z0 = textureLod(t_depth, uv, 0.0).r;
    float surf = eye_depth(gl_FragCoord.z);
    float behind = eye_depth(z0) - surf;
    vec2 bend = n.xz * vec2(1.0, -1.0) * clamp(behind, 0.0, 2.5) * 0.09 / max(surf * 0.12, 1.0);
    vec2 ruv = clamp(uv + bend, vec2(0.001), vec2(0.999));
    float z1 = textureLod(t_depth, ruv, 0.0).r;
    if (eye_depth(z1) - surf < 0.02) { ruv = uv; z1 = z0; }
    vec3 floor_ = unproject(ruv, z1);
    float path = z1 <= 0.0 ? 1000.0 : distance(floor_, v_p);
    float down = max(v_p.y - floor_.y, 0.0);
    vec3 below = textureLod(t_scene, ruv, 0.0).rgb;
    // light dancing on the bottom
    if (down < 7.0 && z1 > 0.0) {
        vec2 cx = floor_.xz + g.cam.xz;
        float c1 = texture(t_noise, cx * 0.19 + g.wind.xy * g.view.w * 0.05).g, c2 = texture(t_noise, cx.yx * 0.23 - g.wind.yx * g.view.w * 0.045 + 0.4).g;
        float ca = pow(sat(1.0 - abs(c1 + c2 - 1.0) * 3.4), 5.0);
        below *= 1.0 + ca * 1.5 * smoothstep(0.05, 0.5, down) * (1.0 - smoothstep(2.5, 7.0, down)) * sat(g.light.y * 2.0) * (1.0 - g.fog.z * 0.7);
    }
    // water swallows light on the way to the bottom and back, and sends back some of its own colour; a storm stirs it up
    vec3 drink = g.absorb.rgb * mix(vec3(1.0), vec3(1.19, 1.35, 1.36), g.wind.w);
    vec3 keep = exp(-drink * (path * 0.75 + down * 0.35));
    float shade_ = sun_shadow(v_p, vec3(0.0, 1.0, 0.0)) * cloud_shadow(v_p);
    vec3 glow = g.deep.rgb * mix(vec3(1.0), vec3(1.36, 0.79, 0.81), g.wind.w);
    vec3 inside = glow * (sky_diffuse(vec3(0.0, 1.0, 0.0)) * 1.1 + L.direct.rgb * sat(g.light.y) * shade_ / PI * 0.9);
    // sunlight through the thin top of a wave
    float thin = sat(v_wave.z * 0.9) * pow(sat(dot(-v, g.light.xyz) * 0.5 + 0.5), 3.0);
    inside += L.direct.rgb * g.deep.rgb * vec3(0.55, 0.91, 0.73) * thin * shade_ * (0.4 + 0.6 * deep);
    vec3 body = below * keep + inside * (1.0 - keep);

    // the mirror
    vec3 r = reflect(-v, n);
    r.y = abs(r.y);
    vec3 r0 = normalize(mix(r, vec3(r.x, r.y + 0.12, r.z), sat(rough * 1.6)));
    vec3 mirror = mix(sky_sharp(r0), sky_light(r0, rough * g.sky.y * 0.8), smoothstep(0.10, 0.32, rough));
    if ((g.count.z & Q_LOW) == 0u && dist < 260.0) {
        // follow the mirrored ray across the picture: hulls, piers and hills show up in the water
        vec3 rd = normalize(reflect(-v, normalize(mix(n, vec3(0.0, 1.0, 0.0), 0.55))));
        float len = mix(6.0, 90.0, sat(dist / 120.0));
        float j = 0.35 + 0.3 * ign(gl_FragCoord.xy); // a little noise hides the steps; more of it would show as dots
        vec3 hit = vec3(0.0);
        float ok = 0.0, was = 0.0;
        for (int i = 0; i < 14; i++) {
            float f = (float(i) + j) / 14.0, at = len * f * f * 1.6;
            vec4 cq = g.vp * vec4(v_p + rd * at + vec3(0.0, 0.05, 0.0), 1.0);
            vec2 quv = cq.xy / cq.w * 0.5 + 0.5;
            if (cq.w <= 0.0 || any(lessThan(quv, vec2(0.0))) || any(greaterThan(quv, vec2(1.0)))) break;
            float dz = textureLod(t_depth, quv, 0.0).r;
            float gap = cq.w - eye_depth(dz);
            if (gap > 0.0 && dz > 0.0) {
                // it went behind something between the last step and this one: find where
                float lo = was, hi = at;
                for (int k = 0; k < 4; k++) {
                    float mid = 0.5 * (lo + hi);
                    vec4 cm = g.vp * vec4(v_p + rd * mid + vec3(0.0, 0.05, 0.0), 1.0);
                    vec2 muv = cm.xy / cm.w * 0.5 + 0.5;
                    float mz = textureLod(t_depth, muv, 0.0).r, mg = cm.w - eye_depth(mz);
                    if (mg > 0.0 && mz > 0.0) { hi = mid; quv = muv; dz = mz; gap = mg; } else lo = mid;
                }
                float thick = 0.9 + len * f * 0.18;
                vec3 hp = unproject(quv, dz);
                if (gap < thick && hp.y > v_p.y - 0.05) {
                    vec2 e = smoothstep(vec2(0.0), vec2(0.08), quv) * smoothstep(vec2(1.0), vec2(0.92), quv);
                    hit = apply_fog(textureLod(t_scene, quv, 0.0).rgb, hp);
                    ok = e.x * e.y * (1.0 - smoothstep(thick * 0.6, thick, gap));
                    break;
                }
            }
            was = at;
        }
        mirror = mix(mirror, hit, ok * (1.0 - smoothstep(180.0, 260.0, dist)));
    }
    float nv = max(dot(n, v), 0.0);
    float fres = 0.02 + 0.98 * pow(1.0 - nv, 5.0) / (1.0 + 7.0 * rough);
    vec3 c = mix(body, mirror, fres);
    // glitter
    vec3 l = g.light.xyz;
    vec3 h = normalize(l + v);
    float nl = sat(dot(n, l));
    if (nl > 0.0) {
        float f = 0.02 + 0.98 * pow(1.0 - sat(dot(v, h)), 5.0);
        c += L.direct.rgb * shade_ * nl * f * min(ggx(sat(dot(n, h)), nl, max(nv, 0.05), max(a2, 0.0022)), 900.0);
    }
    c += point_lights(Surface(vec3(0.0), n, n, max(rough, 0.12), 0.0, 1.0, 0.25), v_p, v, vec3(0.02));

    // foam: broken by a moving lace pattern so it never looks painted on
    float t = g.view.w;
    vec2 fu = xz * 0.16;
    vec4 fa = texture(t_noise, fu + g.wind.xy * t * 0.012), fb = texture(t_noise, fu * 2.7 - g.wind.xy * t * 0.02 + 0.3), fc = texture(t_noise, fu * 7.9 + 0.7);
    float lace = 1.0 - abs(fa.g * 0.55 + fb.g * 0.3 + fc.g * 0.15 - 0.5) * 2.0;
    float bub = fb.r * 0.5 + fc.r * 0.5;
    float foam = smoothstep(0.42, 1.05, v_wave.x * 1.15 + (lace - 0.6) * 0.8) * 0.85;
    float depth_now = max(v_rest.z + v_wave.z, 0.0);
    float edge = (1.0 - smoothstep(0.0, 0.55, depth_now)) * step(-4.0, v_rest.w);
    float line = smoothstep(0.25, 0.0, min(down, depth_now)) * smoothstep(0.0, 0.02, min(down, depth_now));
    float shorefoam = v_wave.y * 1.05 + edge * 0.42 + (v_rest.w > -7.0 ? 0.20 * smoothstep(-7.0, -1.0, v_rest.w) : 0.0);
    foam = max(foam, smoothstep(0.62, 1.10, shorefoam * (0.7 + 0.5 * g.water.z) + (lace - 0.5) * 0.95 + (bub - 0.5) * 0.35));
    foam = max(foam, line * smoothstep(0.35, 0.62, bub + 0.12));
    // around posts and hulls that stand in the water
    if (v_rest.z > 0.5) foam = max(foam, (1.0 - smoothstep(0.0, 0.30, behind)) * smoothstep(0.40, 0.70, bub + 0.1) * 0.8);
    foam = sat(foam);
    if (foam > 0.0) {
        vec3 fn = normalize(n + vec3((fc.r - 0.5) * 0.7, 0.4, (fc.g - 0.5) * 0.7));
        // froth is thick in some places and only a film in others
        float froth = texture(t_noise, xz * 0.83 + g.wind.xy * t * 0.03).g * 0.5 + texture(t_noise, xz.yx * 2.3 + 0.21).r * 0.5;
        froth = smoothstep(0.30, 0.68, froth * 0.75 + bub * 0.25 + (v_wave.y - 0.5) * 0.10);
        foam *= mix(0.52, 1.0, froth);
        vec3 fcol = vec3(0.72, 0.75, 0.76) * mix(0.62, 1.0, froth);
        vec3 fl = fcol * (L.direct.rgb * shade_ * sat(dot(fn, l)) / PI + sky_diffuse(fn));
        c = mix(c, fl, foam * 0.93);
    }
    // a film at the very edge, thinner than a finger, lets the sand through
    float show = smoothstep(0.0, 0.035, min(down, depth_now + 0.01));
    vec3 res = apply_fog(c, v_p);
    o_color = vec4(res, max(show, foam * smoothstep(0.0, 0.012, down)));
}
