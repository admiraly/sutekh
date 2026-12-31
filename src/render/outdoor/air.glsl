// SPDX-FileCopyrightText: 2026 admiraly
// SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
// The air: scattering per km by height (km).
const float R_EARTH = 6360.0, AIR_TOP = 80.0;
const vec3 RAYLEIGH = vec3(5.802, 13.558, 33.1) * 1e-3;
const float MIE_S = 3.996e-3, MIE_E = 4.44e-3;
const vec3 OZONE = vec3(0.650, 1.881, 0.085) * 1e-3;
void air(float h, out float ray, out float mie, out vec3 ext) {
    ray = exp(-max(h, 0.0) / 8.0);
    mie = exp(-max(h, 0.0) / 1.2) * (1.0 + 2.0 * g.fog.z + 4.0 * g.wind.w);
    ext = RAYLEIGH * ray + vec3(MIE_E) * mie + OZONE * max(0.0, 1.0 - abs(h - 25.0) / 15.0);
}
float ray_sphere(vec3 p, vec3 d, float r) { // far intersection
    float b = dot(p, d), c = dot(p, p) - r * r;
    return -b + sqrt(max(b * b - c, 0.0));
}
vec3 sun_through(float h, float mu) { // light left after the air above height h, towards cosine mu
    if (mu < -0.2) return vec3(0.0);
    vec2 uv = vec2((mu + 0.2) / 1.2, sqrt(sat(h / AIR_TOP)));
    float horizon = -sqrt(max(1.0 - pow(R_EARTH / (R_EARTH + max(h, 0.0)), 2.0), 0.0));
    return textureLod(t_trans, uv, 0.0).rgb * smoothstep(-0.012, 0.012, mu - horizon);
}
// Clear-air light from direction d seen near the ground, for one distant light.
vec3 air_glow(vec3 d, vec3 sun, float power, out vec3 through) {
    vec3 p = vec3(0.0, R_EARTH + 0.02, 0.0);
    d.y = max(d.y, 0.001);
    float len = ray_sphere(p, d, R_EARTH + AIR_TOP);
    float mu = dot(d, sun);
    float pr = 3.0 / (16.0 * PI) * (1.0 + mu * mu);
    float gg = 0.80;
    float pm = 3.0 / (8.0 * PI) * ((1.0 - gg * gg) * (1.0 + mu * mu)) / ((2.0 + gg * gg) * pow(1.0 + gg * gg - 2.0 * gg * mu, 1.5));
    vec3 sum = vec3(0.0), od = vec3(0.0);
    const int N = 20;
    float last = 0.0;
    for (int i = 0; i < N; i++) {
        float f = (float(i) + 1.0) / float(N);
        float t = len * f * f, dt = t - last, tm = last + dt * 0.5; last = t;
        vec3 q = p + d * tm;
        float qr = length(q), h = qr - R_EARTH;
        float r, m; vec3 e;
        air(h, r, m, e);
        vec3 mid = exp(-(od + e * dt * 0.5));
        od += e * dt;
        vec3 s = sun_through(h, dot(q / qr, sun));
        // the light's second and later bounces, close to even in all directions
        vec3 multi = vec3(0.055, 0.070, 0.095) * smoothstep(-0.16, 0.25, sun.y);
        sum += mid * dt * (s * (RAYLEIGH * r * pr + MIE_S * m * pm) + multi * (RAYLEIGH * r + MIE_S * m) * 0.9);
    }
    through = exp(-od);
    return sum * power;
}
