/* Standalone image cook, pack validation and optional Vulkan readback. */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sutekh/asset.h"
#ifdef SU_TEST_IMAGE_RENDER
#include "sutekh/render.h"
#endif

/* Synthetic solid-color fixtures generated with Pillow. */
static const uint8_t png[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d,
    0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x04,
    0x08, 0x06, 0x00, 0x00, 0x00, 0xa9, 0xf1, 0x9e, 0x7e, 0x00, 0x00, 0x00,
    0x15, 0x49, 0x44, 0x41, 0x54, 0x78, 0xda, 0x63, 0x6c, 0x70, 0x50, 0xf8,
    0xcf, 0x80, 0x04, 0x98, 0x18, 0xd0, 0x00, 0x61, 0x01, 0x00, 0x7b, 0x34,
    0x01, 0xe7, 0xe3, 0x87, 0xb4, 0x9b, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45,
    0x4e, 0x44, 0xae, 0x42, 0x60, 0x82,
};
static const uint8_t png_alpha[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d,
    0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x04,
    0x08, 0x06, 0x00, 0x00, 0x00, 0xa9, 0xf1, 0x9e, 0x7e, 0x00, 0x00, 0x00,
    0x15, 0x49, 0x44, 0x41, 0x54, 0x78, 0xda, 0x63, 0x6c, 0x70, 0x50, 0x68,
    0x60, 0x40, 0x02, 0x4c, 0x0c, 0x68, 0x80, 0xb0, 0x00, 0x00, 0x5b, 0x74,
    0x01, 0x68, 0x59, 0x38, 0xd3, 0x10, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45,
    0x4e, 0x44, 0xae, 0x42, 0x60, 0x82,
};
static const uint8_t jpeg[] = {
    0xff, 0xd8, 0xff, 0xe0, 0x00, 0x10, 0x4a, 0x46, 0x49, 0x46, 0x00, 0x01,
    0x01, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00, 0xff, 0xdb, 0x00, 0x43,
    0x00, 0x08, 0x06, 0x06, 0x07, 0x06, 0x05, 0x08, 0x07, 0x07, 0x07, 0x09,
    0x09, 0x08, 0x0a, 0x0c, 0x14, 0x0d, 0x0c, 0x0b, 0x0b, 0x0c, 0x19, 0x12,
    0x13, 0x0f, 0x14, 0x1d, 0x1a, 0x1f, 0x1e, 0x1d, 0x1a, 0x1c, 0x1c, 0x20,
    0x24, 0x2e, 0x27, 0x20, 0x22, 0x2c, 0x23, 0x1c, 0x1c, 0x28, 0x37, 0x29,
    0x2c, 0x30, 0x31, 0x34, 0x34, 0x34, 0x1f, 0x27, 0x39, 0x3d, 0x38, 0x32,
    0x3c, 0x2e, 0x33, 0x34, 0x32, 0xff, 0xc0, 0x00, 0x0b, 0x08, 0x00, 0x04,
    0x00, 0x04, 0x01, 0x01, 0x11, 0x00, 0xff, 0xc4, 0x00, 0x14, 0x00, 0x01,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x07, 0xff, 0xc4, 0x00, 0x14, 0x10, 0x01, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0xff, 0xda, 0x00, 0x08, 0x01, 0x01, 0x00, 0x00, 0x3f, 0x00,
    0x3f, 0x7f, 0xff, 0xd9,
};
static const uint8_t png_large[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d,
    0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x40, 0x01, 0x00, 0x00, 0x00, 0x01,
    0x08, 0x00, 0x00, 0x00, 0x00, 0xec, 0x36, 0x82, 0xba, 0x00, 0x00, 0x00,
    0x29, 0x49, 0x44, 0x41, 0x54, 0x78, 0xda, 0xed, 0xc1, 0x31, 0x01, 0x00,
    0x00, 0x0c, 0x02, 0xa0, 0xd9, 0x6c, 0xfd, 0x53, 0x19, 0xc3, 0x07, 0xc8,
    0x1f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x30, 0x57, 0x81, 0x34, 0x00, 0x42, 0x73, 0xcd,
    0x75, 0x36, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42,
    0x60, 0x82,
};

static unsigned checks;
static unsigned failures;

#define CHECK(expr) do {                                                     \
    checks++;                                                                \
    if (!(expr)) {                                                           \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr);              \
        failures++;                                                          \
    }                                                                        \
} while (0)

static int write_file(const char *path, const void *bytes, size_t len) {
    FILE *f = fopen(path, "wb");
    int wrote;
    if (f == NULL) {
        return 0;
    }
    wrote = fwrite(bytes, 1u, len, f) == len;
    return fclose(f) == 0 && wrote;
}

static SuAssetPak *cook(const char *path, const char *pack_path, uint32_t format, uint32_t flags,
                        uint32_t expected_format, uint32_t expected_mips) {
    SuAssetCookOptions opt = {0};
    SuAssetTextureView view;
    SuAssetPak *pack = NULL;
    uint8_t *bytes = NULL;
    size_t len = 0;
    char message[256] = {0};
    const uint64_t id = su_asset_id("test/image");

    opt.struct_size = sizeof opt;
    opt.flags = flags;
    if (su_asset_cook_image(path, id, format, &opt, &bytes, &len, message) != SU_OK) {
        fprintf(stderr, "%s\n", message);
        CHECK(0);
    } else if (!write_file(pack_path, bytes, len) || su_asset_pak_open_file(pack_path, &pack, message) != SU_OK) {
        fprintf(stderr, "Could not write or open %s: %s\n", pack_path, message);
        CHECK(0);
    } else {
        CHECK(su_asset_pak_entry_count(pack) == 1u);
        if (su_asset_pak_texture(pack, id, &view) == SU_OK) {
            CHECK(view.header->width == 4u && view.header->height == 4u);
            CHECK(view.header->format == expected_format && view.header->mip_count == expected_mips);
            CHECK(view.mip_size[expected_mips - 1u] ==
                  su_asset_texture_level_size(expected_format, expected_mips == 1u ? 4u : 1u,
                                              expected_mips == 1u ? 4u : 1u));
            if (expected_format == SU_TEX_RGBA8_SRGB) {
                CHECK(view.mip_data[0][0] == 128u && view.mip_data[0][1] == 64u && view.mip_data[0][2] == 32u);
            } else if (expected_format == SU_TEX_RGBA8_UNORM) {
                CHECK(view.mip_data[0][0] == 64u && view.mip_data[0][3] == 255u);
            }
        } else {
            CHECK(0);
        }
    }
    free(bytes);
    return pack;
}

static void refusal(const char *path, uint32_t max_size, uint32_t expected) {
    SuAssetCookOptions opt = {0};
    uint8_t sentinel = 0u;
    uint8_t *bytes = &sentinel;
    size_t len = 7u;
    char message[256] = {0};
    opt.struct_size = sizeof opt;
    opt.max_texture_size = max_size;
    CHECK(su_asset_cook_image(path, 1u, SU_TEX_RGBA8_UNORM, &opt, &bytes, &len, message) == expected);
    CHECK(bytes == NULL && len == 0u && message[0] != '\0');
}

#ifdef SU_TEST_IMAGE_RENDER
#define WIDTH 64u
#define HEIGHT 64u

static void draw(SuRenderer *renderer, const SuAssetPak *pack, int red, int green, int blue) {
    SuRenderPak uploaded = {0};
    SuRenderFrameDesc frame = {0};
    SuFxVertex vertices[6];
    SuFxBuffer buf = {0};
    SuFxBatch batch;
    const float white[4] = {1, 1, 1, 1};
    uint8_t rgba[WIDTH * HEIGHT * 4u];
    const size_t center = ((HEIGHT / 2u) * WIDTH + WIDTH / 2u) * 4u;
    int i;
    CHECK(su_render_upload_pak(renderer, pack, 1u, &uploaded) == SU_E_INVALID_ARGUMENT);
    if (su_render_upload_pak(renderer, pack, 0u, &uploaded) != SU_OK) {
        fprintf(stderr, "upload: %s\n", su_render_last_error(renderer));
        CHECK(0);
        return;
    }
    CHECK(uploaded.model == 0u && uploaded.textures == 1u);
    buf.v = vertices;
    buf.cap = 6u;
    su_fx_sprite(&buf, (SuVec3f){0, 0, -3}, 1.0f, 1.0f, 0, white, NULL, su_mat4f_identity());
    batch = su_fx_batch(su_render_pak_handle(&uploaded, su_asset_id("test/image")), SU_FX_BLEND_ADD,
                        SU_FX_WRAP_CLAMP, SU_FX_WRAP_CLAMP, 0, &buf);
    CHECK(batch.texture != 0u);
    frame.struct_size = sizeof frame;
    frame.camera.rot.w = 1.0f;
    frame.camera.fov_y = 1.0f;
    frame.camera.near_z = 0.1f;
    frame.light.tonemap = SU_TONEMAP_CLAMP;
    frame.light.no_sky = 1u;
    frame.light.exposure = 1.0f;
    frame.light.clear_color[3] = 1.0f;
    for (i = 0; i < 8 && su_render_pak_state(renderer, &uploaded) == SU_RENDER_STATE_PENDING; i++) {
        CHECK(su_render_frame_ex(renderer, &frame) == SU_OK);
    }
    CHECK(su_render_pak_state(renderer, &uploaded) == SU_RENDER_STATE_READY);
    frame.fx_tex = vertices;
    frame.fx_tex_vertex_count = buf.count;
    frame.fx_batches = &batch;
    frame.fx_batch_count = 1u;
    if (su_render_frame_ex(renderer, &frame) == SU_OK && su_render_readback(renderer, rgba, sizeof rgba) == SU_OK) {
        CHECK(abs((int)rgba[center] - red) <= 2);
        CHECK(abs((int)rgba[center + 1u] - green) <= 2);
        CHECK(abs((int)rgba[center + 2u] - blue) <= 2);
        CHECK(rgba[0] == 0 && rgba[1] == 0 && rgba[2] == 0);
    } else {
        fprintf(stderr, "readback: %s\n", su_render_last_error(renderer));
        CHECK(0);
    }
    su_render_pak_release(renderer, &uploaded);
}

static int offscreen(const SuAssetPak *png_pack, const SuAssetPak *jpeg_pack, const SuAssetPak *astc_pack) {
    SuRenderDeviceInfo devices[8];
    SuRenderDesc desc = {0};
    SuRenderer *renderer = NULL;
    uint32_t count = 0u, i;
    char message[256] = {0};
    int usable = 0;
    if (su_render_enumerate(devices, 8u, &count, message) == SU_OK) {
        for (i = 0u; i < count && i < 8u; i++) {
            usable |= devices[i].meets_baseline != 0u;
        }
    }
    if (!usable) {
        printf("SKIP: no usable Vulkan device: %s\n", message);
        return 77;
    }
    desc.struct_size = sizeof desc;
    desc.width = WIDTH;
    desc.height = HEIGHT;
    desc.device_index = -1;
    if (su_render_create(&desc, &renderer, message) != SU_OK) {
        fprintf(stderr, "create: %s\n", message);
        CHECK(0);
        return 1;
    }
    draw(renderer, png_pack, 128, 64, 32);
    draw(renderer, jpeg_pack, 137, 137, 137); /* linear 64/255 encoded to sRGB by the output */
    CHECK(su_render_device(renderer, &devices[0]) == SU_OK);
    printf("ASTC: %s\n", devices[0].astc_textures ? "sampled by the device" : "unpacked on the CPU for this device");
    draw(renderer, astc_pack, 128, 64, 32); /* the same picture either way */
    su_render_destroy(renderer);
    return 0;
}
#endif

int main(int argc, char **argv) {
    SuAssetPak *png_pack, *jpeg_pack, *bc_pack, *astc_pack;
    int code = 0;
    (void)argv;
    CHECK(write_file("solid.png", png, sizeof png));
    CHECK(write_file("alpha.png", png_alpha, sizeof png_alpha));
    CHECK(write_file("solid.jpg", jpeg, sizeof jpeg));
    CHECK(write_file("large.png", png_large, sizeof png_large));
    CHECK(write_file("corrupt.png", png, sizeof png - 25u));

    png_pack = cook("solid.png", "png.supak", SU_TEX_RGBA8_SRGB, 0u, SU_TEX_RGBA8_SRGB, 3u);
    jpeg_pack = cook("solid.jpg", "jpeg.supak", SU_TEX_RGBA8_UNORM, SU_ASSET_COOK_NO_MIPS, SU_TEX_RGBA8_UNORM, 1u);
    bc_pack = cook("solid.jpg", "bc.supak", SU_TEX_RGBA8_SRGB, SU_ASSET_COOK_BC, SU_TEX_BC1_SRGB, 3u);
    su_asset_pak_close(bc_pack);
    bc_pack = cook("alpha.png", "bc.supak", SU_TEX_RGBA8_UNORM, SU_ASSET_COOK_BC, SU_TEX_BC3_UNORM, 3u);
    su_asset_pak_close(bc_pack);
    bc_pack = cook("alpha.png", "bc.supak", SU_TEX_RGBA8_SRGB,
                   SU_ASSET_COOK_BC | SU_ASSET_COOK_NO_MIPS, SU_TEX_BC3_SRGB, 1u);
    su_asset_pak_close(bc_pack);
    astc_pack = cook("alpha.png", "astc.supak", SU_TEX_RGBA8_UNORM, SU_ASSET_COOK_ASTC, SU_TEX_ASTC_6X6_UNORM, 3u);
    su_asset_pak_close(astc_pack);
    astc_pack = cook("solid.jpg", "astc.supak", SU_TEX_RGBA8_SRGB, SU_ASSET_COOK_ASTC_4X4, SU_TEX_ASTC_4X4_SRGB, 3u);
    su_asset_pak_close(astc_pack);
    astc_pack = cook("solid.png", "astc.supak", SU_TEX_RGBA8_SRGB, SU_ASSET_COOK_ASTC, SU_TEX_ASTC_6X6_SRGB, 3u);
    {
        SuAssetCookOptions both = {0};
        uint8_t *bytes = NULL;
        size_t len = 0;
        char message[256];
        both.struct_size = sizeof both;
        both.flags = SU_ASSET_COOK_BC | SU_ASSET_COOK_ASTC; /* one kind of blocks at a time */
        CHECK(su_asset_cook_image("solid.png", 1u, SU_TEX_RGBA8_SRGB, &both, &bytes, &len, message) == SU_E_INVALID_ARGUMENT);
    }
    refusal("corrupt.png", 0u, SU_E_PARSE);
    refusal("large.png", 20000u, SU_E_RESOURCE_LIMIT);
    refusal("solid.png", 3u, SU_E_RESOURCE_LIMIT);
    refusal("missing.png", 0u, SU_E_IO);
#ifdef SU_TEST_IMAGE_RENDER
    if (argc > 1 && failures == 0u) {
        code = offscreen(png_pack, jpeg_pack, astc_pack);
    }
#else
    (void)argc;
#endif
    su_asset_pak_close(png_pack);
    su_asset_pak_close(jpeg_pack);
    su_asset_pak_close(astc_pack);
    printf("test_asset_image: %u checks, %u failures\n", checks, failures);
    return failures == 0u ? code : 1;
}
