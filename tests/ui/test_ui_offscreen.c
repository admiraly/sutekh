/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#include "sutekh/ui.h"

#include <stdio.h>
#include <stdlib.h>

#include "../render/hud_font_fixture.h"

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "%d: %s\n", __LINE__, #expr); exit(1); } } while (0)

#define EXTENT 64u
#define WHITE UINT32_C(0xffffffff)
#define RED UINT32_C(0xff0000ff)
#define BLUE UINT32_C(0xffff0000)
#define BLACK UINT32_C(0xff000000)

static uint8_t image[EXTENT * EXTENT * 16u];

static SuUiNode node(uint32_t id, float width, float height, uint32_t color) {
    SuUiNode n = {0};
    n.id = id;
    n.width = (SuUiSize){SU_UI_FIXED, width};
    n.height = (SuUiSize){SU_UI_FIXED, height};
    n.rgba = color;
    return n;
}

static void layout(SuUi *ui, SuRenderHandle icon_texture, int show_tip, float *scroll_y) {
    SuUiNode root = node(1u, 64.0f, 64.0f, BLUE);
    root.direction = SU_UI_COLUMN;
    root.padding = 4u;
    REQUIRE(su_ui_push(ui, &root) == SU_OK);
    SuUiNode bar = node(2u, 0.0f, 12.0f, WHITE);
    bar.width = (SuUiSize){SU_UI_GROW, 0.0f};
    REQUIRE(su_ui_push(ui, &bar) == SU_OK);
    SuUiNode icon = node(3u, 12.0f, 12.0f, WHITE);
    icon.texture = icon_texture;
    REQUIRE(su_ui_push(ui, &icon) == SU_OK);
    if (show_tip) {
        SuUiNode tip = node(4u, 24.0f, 13.0f, BLACK);
        tip.kind = SU_UI_OVERLAY;
        tip.offset_x = 22.0f;
        tip.border = 1.0f;
        tip.border_rgba = WHITE;
        tip.padding = 2u;
        tip.label = "\xc3\xa4\xc3\xb6\xc3\xbc";
        tip.text_size = 8.0f;
        tip.text_rgba = WHITE;
        REQUIRE(su_ui_add(ui, &tip) == SU_OK);
    }
    REQUIRE(su_ui_pop(ui) == SU_OK);
    REQUIRE(su_ui_pop(ui) == SU_OK);
    SuUiNode scroll = node(5u, 20.0f, 22.0f, BLACK);
    scroll.kind = SU_UI_SCROLL;
    scroll.direction = SU_UI_COLUMN;
    scroll.value = scroll_y;
    REQUIRE(su_ui_push(ui, &scroll) == SU_OK);
    for (uint32_t i = 0; i < 3u; ++i) {
        SuUiNode entry = node(6u + i, 20.0f, 14.0f, RED);
        REQUIRE(su_ui_add(ui, &entry) == SU_OK);
    }
    REQUIRE(su_ui_pop(ui) == SU_OK);
    REQUIRE(su_ui_pop(ui) == SU_OK);
}

static SuRenderFrameDesc base_frame(void) {
    SuRenderFrameDesc f = {0};
    f.struct_size = sizeof f;
    f.camera.rot.w = 1.0f;
    f.camera.fov_y = 1.0471976f;
    f.camera.near_z = 0.05f;
    f.light.sun_dir.z = -1.0f;
    f.light.up.y = 1.0f;
    f.light.tonemap = SU_TONEMAP_CLAMP;
    f.light.no_sky = 1u;
    f.light.exposure = 1.0f;
    f.light.clear_color[3] = 1.0f;
    return f;
}

static SuRenderHandle upload(SuRenderer *renderer, uint32_t width, uint32_t height, const uint8_t *rgba) {
    SuRenderTextureDesc desc = {0};
    desc.width = width;
    desc.height = height;
    desc.format = SU_TEX_RGBA8_UNORM;
    desc.mip_count = 1u;
    desc.mip_data = &rgba;
    desc.flags = SU_RENDER_UPLOAD_COPY;
    SuRenderHandle handle = 0u;
    REQUIRE(su_render_texture_create(renderer, &desc, &handle) == SU_OK);
    SuRenderFrameDesc frame = base_frame();
    for (uint32_t i = 0; i < 40u && su_render_resource_state(renderer, handle) == SU_RENDER_STATE_PENDING; ++i) {
        REQUIRE(su_render_frame_ex(renderer, &frame) == SU_OK);
    }
    REQUIRE(su_render_resource_state(renderer, handle) == SU_RENDER_STATE_READY);
    return handle;
}

static const uint8_t *pixel(uint32_t width, uint32_t x, uint32_t y) {
    return image + ((size_t)y * width + x) * 4u;
}

static void sample(uint32_t density, uint32_t x, uint32_t y, uint32_t color) {
    const uint8_t *p = pixel(EXTENT * density, x * density, y * density);
    for (uint32_t i = 0; i < 3u; ++i) {
        REQUIRE(abs((int)p[i] - (int)((color >> (8u * i)) & 0xffu)) <= 2);
    }
}

static void run_density(uint32_t density) {
    uint32_t extent = EXTENT * density;
    SuRenderDesc desc = {0};
    desc.struct_size = sizeof desc;
    desc.flags = SU_RENDER_FLAG_VALIDATION;
    desc.width = extent;
    desc.height = extent;
    desc.device_index = -1;
    SuRenderer *renderer = NULL;
    char message[256] = {0};
    uint32_t status = su_render_create(&desc, &renderer, message);
    if (status != SU_OK) {
        fprintf(stderr, "renderer create: %s\n", message);
        exit(1);
    }

    static const uint8_t green[4] = {0u, 255u, 0u, 255u};
    SuRenderHandle icon = upload(renderer, 1u, 1u, green);
    uint8_t font_bytes[FONT_BYTES], font_rgba[FONT_W * FONT_H * 4u];
    SuHudFont font;
    fixture_font(font_bytes);
    REQUIRE(su_hud_font_open(font_bytes, sizeof font_bytes, &font) == SU_OK);
    REQUIRE(su_hud_font_rgba(&font, font_rgba, sizeof font_rgba) == SU_OK);
    SuRenderHandle atlas = upload(renderer, FONT_W, FONT_H, font_rgba);

    size_t bytes = su_ui_memory_size(12u);
    void *arena = malloc(bytes);
    SuUi *ui = NULL;
    REQUIRE(su_ui_init(arena, bytes, 12u, &ui) == SU_OK);
    SuInputState input = {.flags = SU_INPUT_FLAG_POINTER_VALID, .pointer_inside = 1u, .pointer_x = 6, .pointer_y = 6};
    SuUiFrame frame = {
        .input = &input, .font = &font, .font_texture = atlas, .pixel_width = extent,
        .pixel_height = extent, .pixel_density = (float)density
    };
    SuHudVertex vertices[128];
    SuHud hud;
    SuHudBatch batches[16];
    uint32_t count = 0u;
    REQUIRE(su_ui_begin(ui, &frame) == SU_OK);
    float scroll_y = 5.0f;
    layout(ui, icon, 0, &scroll_y);
    REQUIRE(su_ui_end(ui, NULL, NULL, 0u, NULL) == SU_OK);
    SuUiResult pointer;
    REQUIRE(su_ui_result(ui, 3u, &pointer) == SU_OK && (pointer.flags & SU_UI_HOVERED) != 0u);
    REQUIRE(su_ui_begin(ui, &frame) == SU_OK);
    layout(ui, icon, 1, &scroll_y);
    su_hud_begin(&hud, vertices, 128u, extent, extent);
    REQUIRE(su_ui_end(ui, &hud, batches, 16u, &count) == SU_OK);
    REQUIRE(count >= 4u && batches[count - 1u].texture == atlas);
    REQUIRE(batches[count - 1u].vertex_count == 18u); /* three UTF-8 scalars */
    SuRenderFrameDesc render = base_frame();
    render.hud = vertices;
    render.hud_vertex_count = hud.count;
    render.hud_batches = batches;
    render.hud_batch_count = count;
    REQUIRE(su_render_frame_ex(renderer, &render) == SU_OK);
    REQUIRE(su_render_readback(renderer, image, (size_t)extent * extent * 4u) == SU_OK);
    sample(density, 6u, 6u, UINT32_C(0xff00ff00)); /* textured icon */
    sample(density, 6u, 15u, UINT32_C(0xff00ff00)); /* upper scissor stops row from covering icon */
    sample(density, 6u, 16u, RED);
    sample(density, 6u, 37u, RED);
    sample(density, 6u, 38u, BLUE); /* row below viewport clipped */
    sample(density, 26u, 16u, WHITE); /* overlay border */
    sample(density, 44u, 24u, BLACK); /* overlay interior */
    for (uint32_t i = 0; i < 3u; ++i) {
        uint32_t lit = 0u;
        for (uint32_t y = 18u * density; y < 24u * density; ++y) {
            for (uint32_t x = (28u + 4u * i) * density; x < (31u + 4u * i) * density; ++x) {
                lit += pixel(extent, x, y)[0] > 100u ? 1u : 0u;
            }
        }
        REQUIRE(lit >= 4u * density);
    }
    SuRenderStats stats;
    REQUIRE(su_render_stats(renderer, &stats) == SU_OK);
    REQUIRE(stats.hud_batches_drawn == count && stats.hud_batches_skipped == 0u);
    REQUIRE(stats.validation_errors == 0u && stats.validation_warnings == 0u);
    printf("%ux UI readback passed (%u batches, validation %s)\n",
           density, count, stats.validation_enabled ? "on" : "unavailable");
    free(arena);
    su_render_destroy(renderer);
}

int main(void) {
    SuRenderDeviceInfo devices[8];
    uint32_t count = 0u;
    char message[256] = {0};
    if (su_render_enumerate(devices, 8u, &count, message) != SU_OK) {
        printf("SKIP: Vulkan unavailable: %s\n", message);
        return 77;
    }
    for (uint32_t i = 0; i < count && i < 8u; ++i) {
        if (devices[i].meets_baseline != 0u) {
            run_density(1u);
            run_density(2u);
            return 0;
        }
    }
    puts("SKIP: no device meets the Vulkan baseline");
    return 77;
}
