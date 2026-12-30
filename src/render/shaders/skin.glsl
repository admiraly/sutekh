// SPDX-FileCopyrightText: 2026 admiraly
// SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
// Skeletal skinning shared by the skinned vertex shaders. Include after frame.glsl with SU_SKINNED defined.
layout(location = 12) in uvec4 in_joints;
layout(location = 13) in vec4 in_weights;
layout(location = 14) in uvec4 i_skin; // first joint matrix, joint count (0: bind pose), 0, 0

// The blended joint matrix of this vertex; false keeps the bind pose.
bool skin_matrix(out mat4 sm) {
    sm = mat4(1.0);
    if (i_skin.y == 0u) {
        return false;
    }
    float wmax = max(max(in_weights.x, in_weights.y), max(in_weights.z, in_weights.w));
    if (!(wmax > 0.0)) {
        return false;
    }
    /* Split -exponent across two ldexp calls so each shift stays inside GLSL's
     * [-126, +128] guaranteed range even for FLT_MAX (128) or subnormals (-148). */
    int exponent;
    frexp(wmax, exponent);
    int half_exp = exponent / 2;
    vec4 weights = ldexp(ldexp(in_weights, ivec4(-half_exp)), ivec4(-(exponent - half_exp)));
    float wsum = weights.x + weights.y + weights.z + weights.w;
    if (!(wsum > 0.0)) {
        return false;
    }
    uvec4 j = i_skin.x + min(in_joints, uvec4(i_skin.y - 1u));
    sm = (skin_mats[j.x] * weights.x + skin_mats[j.y] * weights.y + skin_mats[j.z] * weights.z +
          skin_mats[j.w] * weights.w) / wsum;
    return true;
}

// Moves a vertex by its joints. Normals use the cofactor matrix; a mirroring joint flips the tangent handedness.
void skin_vertex(inout vec3 pos, inout vec3 normal, inout vec4 tangent) {
    mat4 sm;
    if (!skin_matrix(sm)) {
        return;
    }
    pos = (sm * vec4(pos, 1.0)).xyz;
    mat3 m = mat3(sm);
    vec3 c0 = cross(m[1], m[2]);
    vec3 c1 = cross(m[2], m[0]);
    vec3 c2 = cross(m[0], m[1]);
    float det = dot(m[0], c0);
    if (abs(det) > 1e-20) {
        normal = (c0 * normal.x + c1 * normal.y + c2 * normal.z) * (det < 0.0 ? -1.0 : 1.0);
    } else {
        normal = m * normal;
    }
    tangent = vec4(m * tangent.xyz, det < 0.0 ? -tangent.w : tangent.w);
}
