// SPDX-FileCopyrightText: 2026 admiraly
// SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
// The output pass's triangle: v_ndc is the clip-space position in the picture as the player sees it (y down); the
// position is turned by the display rotation when the swapchain is stored rotated (see pre_rotate in su_render_vk.c).
#version 450
layout(push_constant) uniform Output {
    layout(offset = 32) vec4 rot;   // x: cos, y: sin of the display rotation
} pc;
layout(location = 0) out vec2 v_ndc;

void main() {
    vec2 p = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2)) * 2.0 - 1.0;
    v_ndc = p;
    gl_Position = vec4(p.x * pc.rot.x - p.y * pc.rot.y, p.x * pc.rot.y + p.y * pc.rot.x, 0.0, 1.0);
}
