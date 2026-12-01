/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sutekh/asset.h"
#include "sutekh/render.h"

#define SIZE 64u
#define TILE_COUNT 10240u

static unsigned checks, failures;
static uint8_t image[SIZE * SIZE * 4u], reference[sizeof image];
static SuRender2dSprite tiles[TILE_COUNT];

#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { \
        failures++; \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
    } \
} while (0)

static const uint8_t *pixel(uint32_t x, uint32_t y) {
    return &image[(y * SIZE + x) * 4u];
}

static int rgb(uint32_t x, uint32_t y, int r, int g, int b) {
    const uint8_t *p = pixel(x, y);
    return abs((int)p[0] - r) <= 2 && abs((int)p[1] - g) <= 2 && abs((int)p[2] - b) <= 2;
}

static SuRenderStats draw(SuRenderer *r, const SuRenderFrameDesc *frame) {
    SuRenderStats stats = {0};
    uint32_t result = su_render_frame_ex(r, frame);
    if (result != SU_OK) fprintf(stderr, "frame status %u: %s\n", (unsigned)result, su_render_last_error(r));
    CHECK(result == SU_OK);
    CHECK(su_render_readback(r, image, sizeof image) == SU_OK);
    CHECK(su_render_stats(r, &stats) == SU_OK);
    return stats;
}

static SuRenderHandle texture(SuRenderer *r, uint32_t width, uint32_t height, const uint8_t *pixels) {
    SuRenderTextureDesc desc = {0};
    SuRenderHandle handle = 0;
    desc.width = width;
    desc.height = height;
    desc.format = SU_TEX_RGBA8_UNORM;
    desc.mip_count = 1;
    desc.mip_data = &pixels;
    desc.flags = SU_RENDER_UPLOAD_COPY;
    CHECK(su_render_texture_create(r, &desc, &handle) == SU_OK);
    return handle;
}

static SuRender2dSprite sprite(SuWorldPos pos) {
    SuRender2dSprite s = {0};
    s.pos = pos;
    s.offset.z = -2.0f;
    s.size[0] = s.size[1] = 2.0f;
    s.uv_rect[2] = s.uv_rect[3] = 1.0f;
    s.tint[0] = s.tint[1] = s.tint[2] = s.tint[3] = 1.0f;
    return s;
}

static void atlas_and_transform(SuRenderer *r, SuRenderFrameDesc *f, SuRenderHandle atlas) {
    SuRender2dSprite s = sprite(f->camera.pos);
    SuRender2dBatch batch = {0};
    SuRenderStats stats;
    f->sprites_2d = &s;
    f->sprite_2d_batches = &batch;
    f->sprite_2d_count = f->sprite_2d_batch_count = 1u;
    batch.sprite_count = 1;
    batch.texture = atlas;
    s.uv_rect[2] = 0.5f;
    stats = draw(r, f);
    CHECK(stats.sprites_2d_drawn == 1u && stats.sprite_2d_draws == 1u);
    CHECK(rgb(24, 24, 255, 0, 0));
    CHECK(rgb(39, 24, 0, 255, 0));
    CHECK(rgb(24, 39, 255, 255, 0));
    CHECK(rgb(39, 39, 0, 255, 255));
    CHECK(rgb(31, 24, 255, 0, 0));

    batch.filter = SU_RENDER_2D_LINEAR;
    (void)draw(r, f);
    CHECK(pixel(31, 24)[0] > 160u && pixel(31, 24)[0] < 230u);
    CHECK(pixel(31, 24)[1] > 160u && pixel(31, 24)[1] < 230u);

    batch.filter = SU_RENDER_2D_NEAREST;
    s.size[1] = 1.0f;
    s.rotation = 1.57079632679f;
    s.flags = SU_RENDER_2D_FLIP_X | SU_RENDER_2D_FLIP_Y;
    s.pos = su_wpos_add(s.pos, (SuVec3f){0.25f, 0.0f, 0.0f});
    s.offset.x = 0.25f;
    (void)draw(r, f);
    CHECK(rgb(27, 40, 0, 0, 0));     /* outside the rotated footprint */
    CHECK(rgb(36, 40, 0, 255, 255)); /* original bottom-right */
    CHECK(rgb(44, 23, 255, 0, 0));   /* original top-left */
    CHECK(rgb(36, 23, 255, 255, 0));
}

static void layers_and_blends(SuRenderer *r, SuRenderFrameDesc *f, SuRenderHandle straight, SuRenderHandle premul) {
    SuRender2dSprite s[3];
    SuRender2dBatch b[2] = {{0}};
    SuRenderStats stats;
    s[0] = s[1] = s[2] = sprite(f->camera.pos);
    s[0].tint[1] = s[0].tint[2] = 0.0f;
    s[1].tint[0] = s[1].tint[2] = 0.0f;
    s[2].tint[0] = s[2].tint[1] = 0.0f;
    s[0].sort_layer = 4;
    s[1].sort_layer = -2;
    s[2].sort_layer = 4;
    f->sprites_2d = s;
    f->sprite_2d_batches = b;
    f->sprite_2d_count = 3;
    f->sprite_2d_batch_count = 2;
    b[0].sprite_count = 1;
    b[1].first_sprite = 1;
    b[1].sprite_count = 2;
    stats = draw(r, f);
    CHECK(stats.sprite_2d_draws == 1u && stats.sprites_2d_drawn == 3u);
    CHECK(rgb(32, 32, 0, 0, 255)); /* blue wins the layer tie by submission order */
    s[2].sort_layer = 3;
    (void)draw(r, f);
    CHECK(rgb(32, 32, 255, 0, 0)); /* first submitted red draws last */

    f->output_alpha = SU_RENDER_OUTPUT_ALPHA_PREMULTIPLIED;
    f->sprite_2d_count = f->sprite_2d_batch_count = 1;
    b[0].texture = straight;
    s[0].tint[3] = 0.5f;
    (void)draw(r, f);
    CHECK(rgb(32, 32, 137, 0, 0)); /* sRGB(0.25) */
    CHECK(abs((int)pixel(32, 32)[3] - 64) <= 1);
    memcpy(reference, image, sizeof image);
    b[0].texture = premul;
    b[0].blend = SU_RENDER_2D_PREMULTIPLIED;
    (void)draw(r, f);
    CHECK(memcmp(reference, image, sizeof image) == 0);
    b[0].texture = straight;
    b[0].blend = SU_RENDER_2D_ADDITIVE;
    (void)draw(r, f);
    CHECK(rgb(32, 32, 137, 0, 0) && pixel(32, 32)[3] == 0u);
    f->output_alpha = SU_RENDER_OUTPUT_ALPHA_OPAQUE;

    /* A later submission cannot be reordered across a different blend or atlas. */
    f->sprite_2d_count = f->sprite_2d_batch_count = 2;
    b[1].sprite_count = 1;
    s[1].sort_layer = s[0].sort_layer + 1;
    stats = draw(r, f);
    CHECK(stats.sprite_2d_draws == 2u && rgb(32, 32, 0, 255, 0));
    s[1].sort_layer = s[0].sort_layer - 1;
    stats = draw(r, f);
    CHECK(stats.sprite_2d_draws == 2u && rgb(32, 32, 137, 255, 0));
    b[0].first_sprite = 1;
    CHECK(su_render_frame_ex(r, f) == SU_E_INVALID_ARGUMENT);
    b[0].first_sprite = 0;
    s[0].uv_rect[0] = -0.1f;
    CHECK(su_render_frame_ex(r, f) == SU_E_INVALID_ARGUMENT);
}

static void bloom_and_instancing(SuRenderer *r, SuRenderFrameDesc *f, SuRenderHandle atlas, uint32_t bloom_supported) {
    SuRender2dBatch batch = {0};
    SuRenderStats stats;
    for (uint32_t i = 0; i < TILE_COUNT; i++) {
        tiles[i] = sprite(f->camera.pos);
        tiles[i].offset.x = ((float)(i % 128u) + 0.5f) / 32.0f - 2.0f;
        tiles[i].offset.y = ((float)(i / 128u) + 0.5f) / 32.0f - 1.25f;
        tiles[i].size[0] = tiles[i].size[1] = 1.0f / 32.0f;
        tiles[i].uv_rect[0] = tiles[i].uv_rect[2] = 0.75f;
    }
    batch.texture = atlas;
    batch.sprite_count = TILE_COUNT;
    f->sprites_2d = tiles;
    f->sprite_2d_batches = &batch;
    f->sprite_2d_count = TILE_COUNT;
    f->sprite_2d_batch_count = 1;
    stats = draw(r, f);
    CHECK(stats.sprites_2d_drawn == TILE_COUNT && stats.sprite_2d_draws == 1u);
    CHECK(rgb(32, 32, 0, 0, 255) && rgb(32, 4, 0, 0, 0));

    f->sprite_2d_count = batch.sprite_count = 1;
    batch.texture = 0;
    tiles[0] = sprite(f->camera.pos);
    tiles[0].size[0] = tiles[0].size[1] = 0.5f;
    tiles[0].tint[0] = 12.0f;
    tiles[0].tint[1] = tiles[0].tint[2] = 0.0f;
    (void)draw(r, f);
    CHECK(rgb(32, 32, 255, 0, 0) && rgb(40, 32, 0, 0, 0));
    f->post.flags = SU_POST_BLOOM;
    f->post.bloom_intensity = 2.0f;
    f->post.bloom_threshold = 1.0f;
    stats = draw(r, f);
    if (bloom_supported != 0u) {
        CHECK(stats.bloom_levels_active > 0u && pixel(40, 32)[0] > 5u);
        tiles[0].tint[0] = 0.5f;
        (void)draw(r, f);
        CHECK(rgb(40, 32, 0, 0, 0)); /* below threshold */
    } else {
        CHECK(stats.bloom_levels_active == 0u && rgb(40, 32, 0, 0, 0));
    }
    memset(&f->post, 0, sizeof f->post);

    /* Releasing the atlas makes its generation stale. */
    CHECK(su_render_release(r, atlas) == SU_OK);
    batch.texture = atlas;
    stats = draw(r, f);
    CHECK(stats.sprites_2d_drawn == 0u && stats.sprite_2d_draws == 0u && stats.dropped == 1u);
}

static void depth_and_compatibility(SuRenderer *r, SuRenderFrameDesc frame) {
    SuRenderInstance box = {0};
    SuHudVertex hud_vertices[6];
    SuHud hud;
    SuRender2dSprite s = sprite(frame.camera.pos);
    SuRender2dBatch batch = {0};
    SuRenderStats baseline, stats;
    frame.sprite_2d_projection = NULL;
    frame.debug_origin = frame.camera.pos;
    box.pos[2] = -2.0f;
    box.scale = 1.0f;
    box.rot[3] = 1.0f;
    box.color[1] = box.color[3] = 1.0f;
    box.mesh = SU_MESH_BOX;
    frame.light.ambient = 1.0f;
    frame.debug_instances = &box;
    frame.debug_instance_count = 1;
    su_hud_begin(&hud, hud_vertices, 6u, SIZE, SIZE);
    su_hud_rect(&hud, 2, 2, 6, 6, UINT32_C(0xffff0000));
    frame.hud = hud_vertices;
    frame.hud_vertex_count = hud.count;
    frame.sprites_2d = NULL;
    frame.sprite_2d_batches = NULL;
    frame.sprite_2d_count = frame.sprite_2d_batch_count = 0;
    baseline = draw(r, &frame);
    CHECK(baseline.instances == 1u && baseline.hud_vertices == 6u);
    CHECK(pixel(32, 32)[1] > 100u && pixel(4, 4)[2] > 200u);
    memcpy(reference, image, sizeof image);

    s.offset.z = -4.0f;
    s.size[0] = s.size[1] = 0.5f;
    s.tint[1] = s.tint[2] = 0.0f;
    frame.sprites_2d = &s;
    frame.sprite_2d_batches = &batch;
    frame.sprite_2d_count = frame.sprite_2d_batch_count = 1;
    batch.sprite_count = 1;
    batch.flags = SU_RENDER_2D_DEPTH_TEST;
    stats = draw(r, &frame);
    CHECK(stats.sprites_2d_drawn == 1u && memcmp(reference, image, sizeof image) == 0);
    batch.flags = 0;
    (void)draw(r, &frame);
    CHECK(rgb(32, 32, 255, 0, 0));
    batch.flags = SU_RENDER_2D_DEPTH_TEST;
    s.offset.z = -1.0f;
    (void)draw(r, &frame);
    CHECK(rgb(32, 32, 255, 0, 0));

    frame.sprite_2d_count = frame.sprite_2d_batch_count = 0;
    stats = draw(r, &frame);
    CHECK(stats.sprite_2d_draws == 0u && stats.sprites_2d_drawn == 0u && stats.draws == baseline.draws);
    CHECK(memcmp(reference, image, sizeof image) == 0);
}

int main(void) {
    static const uint8_t atlas_pixels[] = {
        255, 0, 0, 255,      0, 255, 0, 255,   0, 0, 255, 255,  0, 0, 255, 255,
        255, 255, 0, 255,    0, 255, 255, 255, 0, 0, 255, 255,  0, 0, 255, 255
    };
    static const uint8_t straight_pixels[] = {255, 255, 255, 128};
    static const uint8_t premul_pixels[] = {128, 128, 128, 128};
    SuMat4f ortho = su_mat4f_ortho_rz(-2, 2, -2, 2, 0.1f, 10.0f);
    SuRenderDesc d = {0};
    SuRenderFrameDesc f = {0};
    SuRenderDeviceInfo info;
    SuRenderStats stats;
    SuRenderHandle atlas, straight, premul;
    SuRenderer *r = NULL;
    uint32_t status;
    char msg[256];

    d.struct_size = sizeof d;
    d.width = d.height = SIZE;
    d.device_index = -1;
    d.flags = SU_RENDER_FLAG_VALIDATION;
    status = su_render_create(&d, &r, msg);
    if (status != SU_OK) {
        fprintf(stderr, "renderer status %u: %s\n", (unsigned)status, msg);
        return status == SU_E_UNSUPPORTED_METHOD ? 77 : 1;
    }
    CHECK(su_render_device(r, &info) == SU_OK);
    printf("Rendering sprites on %s, bloom %u\n", info.name, (unsigned)info.bloom);
    f.struct_size = sizeof f;
    f.camera.pos = su_wpos(1000000.0, -1000000.0, 500000.0);
    f.camera.rot.w = 1.0f;
    f.camera.fov_y = 1.0f;
    f.camera.near_z = 0.1f;
    f.light.no_sky = 1;
    f.light.tonemap = SU_TONEMAP_CLAMP;

    depth_and_compatibility(r, f);
    f.sprite_2d_projection = &ortho;
    atlas = texture(r, 4, 2, atlas_pixels);
    straight = texture(r, 1, 1, straight_pixels);
    premul = texture(r, 1, 1, premul_pixels);
    atlas_and_transform(r, &f, atlas);
    layers_and_blends(r, &f, straight, premul);
    bloom_and_instancing(r, &f, atlas, info.bloom);
    CHECK(su_render_release(r, straight) == SU_OK);
    CHECK(su_render_release(r, premul) == SU_OK);
    CHECK(su_render_stats(r, &stats) == SU_OK);
    CHECK(getenv("SUTEKH_REQUIRE_VALIDATION") == NULL || stats.validation_enabled != 0u);
    CHECK(stats.validation_errors == 0u && stats.validation_warnings == 0u);
    printf("Validation %s, %u errors, %u warnings\n", stats.validation_enabled ? "on" : "unavailable",
           (unsigned)stats.validation_errors, (unsigned)stats.validation_warnings);
    su_render_destroy(r);
    printf("%u checks, %u failures\n", checks, failures);
    return failures != 0u;
}
