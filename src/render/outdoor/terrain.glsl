// SPDX-FileCopyrightText: 2026 admiraly
// SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
// One square of ground: a 33 x 33 grid placed by the CPU's quadtree. Squares of different size meet without cracks
// because the finer one slides its odd points onto the coarser grid before the switch.
layout(location = 0) in vec4 i_node; // xz corner (m, region space), size, unused
layout(push_constant) uniform Push { uint cascade; } pc;
const float REACH = 2.875; // OD_GROUND_REACH
vec3 terrain_point(out vec2 xz) {
    float n = 32.0;
    vec2 q = vec2(float(gl_VertexIndex % 33), float(gl_VertexIndex / 33));
    float step_ = i_node.z / n;
    xz = i_node.xy + q * step_;
    float range = REACH * i_node.z;
    float d = distance(vec3(xz.x, ground_height(clamp(xz, vec2(-g.ground.x), vec2(g.ground.x))), xz.y), g.cam.xyz);
    float m = smoothstep(0.72, 0.96, d / range);
    xz -= mod(q, 2.0) * step_ * m;
    vec2 inside = clamp(xz, vec2(-g.ground.x + 0.01), vec2(g.ground.x - 0.01));
    float h0 = ground_height(inside), h = h0;
    // past the region's edge the land keeps its height for a while and then rolls into hills, the sea floor drops
    float out_ = distance(xz, inside);
    if (out_ > 0.0) {
        float land = g.water.w > 0.0 ? smoothstep(1.0, 7.0, h - g.water.x) : 1.0;
        float hills = textureLod(t_noise, xz * 0.00093, 0.0).b * 120.0 + textureLod(t_noise, xz * 0.0041, 0.0).b * 26.0;
        h = mix(h - out_ * 0.25, h + (hills - 42.0) * 0.01 * g.absorb.w * smoothstep(0.0, 420.0, out_), land);
        h = max(h, (g.water.w > 0.0 ? min(g.water.x, h0) : h0) - 60.0);
    }
    return vec3(xz.x, h, xz.y) - g.cam.xyz;
}
