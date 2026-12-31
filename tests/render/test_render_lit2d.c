/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
/* The lit 2D pipeline (SuRenderFrameDesc.lit_2d): lamps, cones, sun, glow and their shadows, unlit sprites, every
 * ground and weather, refused input, and that frames without it are unchanged. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sutekh/asset.h"
#include "sutekh/render.h"

#define SIZE 128u
#define VIEW 16.0f /* tiles across; tile (0, 0) is the centre of the image */

static unsigned checks, failures;
static uint8_t image[SIZE * SIZE * 4u], before[sizeof image], plain[sizeof image];

#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { \
        failures++; \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
    } \
} while (0)

typedef struct Scene {
    SuRenderFrameDesc frame;
    SuRender2dLit lit;
    SuRender2dSprite sprites[4];
    SuRender2dBatch batches[2];        /* surfaces, then glow */
    SuLit2dLight light;
    uint32_t cells[32 * 32];
} Scene;

/* Red + green + blue at a tile position, averaged over the four pixels that meet there. */
static int at(float x, float y) {
    uint32_t px = (uint32_t)((x / VIEW + 0.5f) * (float)SIZE), py = (uint32_t)((y / VIEW + 0.5f) * (float)SIZE);
    int sum = 0;
    for (uint32_t i = 0; i < 4u; i++) {
        const uint8_t *p = &image[((py - (i >> 1)) * SIZE + px - (i & 1u)) * 4u];
        sum += p[0] + p[1] + p[2];
    }
    return sum / 4;
}

static int brightest(void) {
    int best = 0;
    for (size_t i = 0; i < sizeof image; i++) {
        if (i % 4u != 3u && image[i] > best) best = image[i];
    }
    return best;
}

static void draw(SuRenderer *r, const Scene *s) {
    uint32_t result = SU_OK;
    for (int i = 0; i < 2 && result == SU_OK; i++) result = su_render_frame_ex(r, &s->frame); /* bounces use the last frame */
    if (result != SU_OK) fprintf(stderr, "frame status %u: %s\n", (unsigned)result, su_render_last_error(r));
    CHECK(result == SU_OK);
    CHECK(su_render_readback(r, image, sizeof image) == SU_OK);
}

static SuRenderHandle pixel_texture(SuRenderer *r, uint8_t red, uint8_t green, uint8_t blue, uint8_t alpha) {
    const uint8_t texel[4] = {red, green, blue, alpha};
    const uint8_t *mips = texel;
    SuRenderTextureDesc desc = {0};
    SuRenderHandle handle = 0;
    desc.width = desc.height = 1;
    desc.format = SU_TEX_RGBA8_UNORM;
    desc.mip_count = 1;
    desc.mip_data = &mips;
    desc.flags = SU_RENDER_UPLOAD_COPY;
    CHECK(su_render_texture_create(r, &desc, &handle) == SU_OK);
    return handle;
}

static SuRender2dSprite sprite(float x, float y, float w, float h, uint32_t flags, float grey) {
    SuRender2dSprite s = {0};
    s.offset.x = x;
    s.offset.y = -y;                   /* sprites are y-up */
    s.size[0] = w;
    s.size[1] = h;
    s.uv_rect[2] = s.uv_rect[3] = 1.0f;
    s.tint[0] = s.tint[1] = s.tint[2] = grey;
    s.tint[3] = 1.0f;
    s.flags = flags;
    return s;
}

/* A dark room: a grey floor on no ground, no light, a neutral grade. */
static void dark_room(Scene *s, const SuRenderHandle atlas[3], const SuMat4f *projection) {
    memset(s, 0, sizeof *s);
    s->frame.struct_size = sizeof s->frame;
    s->frame.camera.rot.w = 1.0f;
    s->frame.camera.fov_y = 1.0f;
    s->frame.camera.near_z = 0.1f;
    s->frame.light.no_sky = 1;
    s->frame.light.tonemap = SU_TONEMAP_CLAMP;
    s->frame.sprites_2d = s->sprites;
    s->frame.sprite_2d_batches = s->batches;
    s->frame.sprite_2d_projection = projection;
    s->frame.sprite_2d_count = s->frame.sprite_2d_batch_count = 1;
    s->frame.lit_2d = &s->lit;
    s->sprites[0] = sprite(0, 0, 40, 40, SU_RENDER_2D_MATERIAL(SU_LIT2D_MAT_GROUND), 0.5f);
    s->batches[0].sprite_count = 1;
    s->batches[1].blend = SU_RENDER_2D_ADDITIVE;
    s->lit.albedo = atlas[0];
    s->lit.emissive = atlas[1];
    s->lit.normal = atlas[2];
    s->lit.view_min[0] = s->lit.view_min[1] = -0.5f * VIEW;
    s->lit.view_size[0] = s->lit.view_size[1] = VIEW;
    s->lit.margin = 4.0f;
    s->lit.look.sun_dir[2] = 1.0f;
    s->lit.look.lift[3] = 1.0f;
    for (uint32_t i = 0; i < 4u; i++) s->lit.look.gamma[i] = 1.0f;
    for (uint32_t i = 0; i < 3u; i++) s->lit.look.gain[i] = 1.0f;
    s->light.height = 0.6f;
    s->light.radius = 7.0f;
    s->light.color[0] = s->light.color[1] = s->light.color[2] = 3.0f;
    s->light.cos_outer = s->light.cos_inner = -1.0f;
    s->lit.lights = &s->light;
}

/* A wall two tiles tall, two tiles right of the centre. */
static void add_wall(Scene *s) {
    s->sprites[1] = sprite(2, 0, 0.5f, 4, SU_RENDER_2D_MATERIAL(SU_LIT2D_MAT_METAL) | SU_RENDER_2D_RELIEF(64), 0.5f);
    s->batches[0].sprite_count = 2;
    s->frame.sprite_2d_count = 2;
}

static void lamps(SuRenderer *r, const SuRenderHandle atlas[3], const SuMat4f *projection) {
    Scene s;
    dark_room(&s, atlas, projection);
    draw(r, &s);
    CHECK(brightest() <= 1);

    s.lit.light_count = 1;
    draw(r, &s);
    CHECK(at(1, 0) > at(4, 0) && at(4, 0) > 30);
    CHECK(at(7.5f, 0) <= 6);           /* past the radius */
    CHECK(abs(at(4, 0) - at(-4, 0)) <= 12 && abs(at(0, 4) - at(0, -4)) <= 12);

    add_wall(&s);
    draw(r, &s);
    CHECK(at(-4, 0) > 30 && at(4, 0) * 4 < at(-4, 0));
    CHECK(at(0, -4) > 30);             /* the wall is not in the way */

    s.batches[0].sprite_count = s.frame.sprite_2d_count = 1;
    s.light.dir[1] = 1.0f;             /* a cone pointing down the screen */
    s.light.cos_outer = 0.7f;
    s.light.cos_inner = 0.8f;
    draw(r, &s);
    CHECK(at(0, 4) > 30 && at(0, -4) <= 3 && at(4, 0) <= 3 && at(-4, 0) <= 3);
}

static void sun(SuRenderer *r, const SuRenderHandle atlas[3], const SuMat4f *projection) {
    Scene s;
    dark_room(&s, atlas, projection);
    add_wall(&s);
    s.lit.look.sun_dir[0] = -0.8f;     /* from the left */
    s.lit.look.sun_dir[2] = 0.6f;
    s.lit.look.sun_color[0] = s.lit.look.sun_color[1] = s.lit.look.sun_color[2] = 1.0f;
    draw(r, &s);
    CHECK(at(0, 0) > 100 && at(3, 0) * 4 < at(0, 0));
    CHECK(abs(at(3, 6) - at(0, 0)) <= 12); /* below the wall's end */
}

static void glow(SuRenderer *r, const SuRenderHandle atlas[3], const SuMat4f *projection) {
    Scene s;
    dark_room(&s, atlas, projection);
    add_wall(&s);
    s.sprites[2] = sprite(0, 0, 1, 1, 0, 8.0f);
    s.batches[1].first_sprite = 2;
    s.batches[1].sprite_count = 1;
    s.frame.sprite_2d_count = 3;
    s.frame.sprite_2d_batch_count = 2;
    draw(r, &s);
    CHECK(at(0, 0) > 600 && at(-1.5f, 0) <= 3); /* without gain it lights nothing */
    s.lit.look.gi[0] = 1.0f;
    draw(r, &s);
    CHECK(at(-1.5f, 0) > at(-4, 0) && at(-4, 0) > 6);
    CHECK(at(4, 0) * 2 < at(-4, 0));   /* the wall's shadow */
}

static void unlit(SuRenderer *r, const SuRenderHandle atlas[3], const SuMat4f *projection) {
    Scene s;
    dark_room(&s, atlas, projection);
    s.sprites[1] = sprite(-3, 0, 2, 2, SU_RENDER_2D_UNLIT, 1.0f);
    s.sprites[1].sort_layer = 1;
    s.batches[0].sprite_count = s.frame.sprite_2d_count = 2;
    draw(r, &s);
    CHECK(at(-3, 0) > 750 && at(3, 0) <= 3);
}

static void grounds_and_weather(SuRenderer *r, const SuRenderHandle atlas[3], const SuMat4f *projection) {
    Scene s;
    static uint8_t clear[sizeof image];
    dark_room(&s, atlas, projection);
    s.sprites[0] = sprite(0, 0, 1, 1, 0, 0.5f);
    s.lit.look.ambient[0] = s.lit.look.ambient[1] = s.lit.look.ambient[2] = 1.0f;
    s.lit.look.style[2] = 1.0f;
    s.lit.look.time[0] = 1.0f;
    s.lit.cells = s.cells;
    s.lit.cell_x = s.lit.cell_y = -16;
    s.lit.cell_w = s.lit.cell_h = 32;
    for (uint32_t i = 0; i < 32u * 32u; i++) {
        s.cells[i] = SU_LIT2D_CELL(i % 32u > 20u, i % 32u > 20u ? 3 : 0, i % 32u < 11u ? 8 : 0, i / 32u > 20u ? 2 : 0, 0, i % 7u == 0u ? 3 : 0);
    }
    for (int style = SU_LIT2D_GROUND_SCAR; style <= SU_LIT2D_GROUND_EDEN; style++) {
        s.lit.look.style[0] = (float)style;
        memcpy(before, image, sizeof image);
        draw(r, &s);
        CHECK(brightest() > 20 && memcmp(before, image, sizeof image) != 0);
    }
    s.lit.look.style[0] = (float)SU_LIT2D_GROUND_SCAR;
    s.lit.look.sun_color[0] = s.lit.look.sun_color[1] = s.lit.look.sun_color[2] = 1.0f; /* dust only shows in light */
    draw(r, &s);
    draw(r, &s);                       /* settled: with the same input, only the weather can change it */
    memcpy(clear, image, sizeof image);
    draw(r, &s);
    CHECK(memcmp(clear, image, sizeof image) == 0);
    for (int kind = SU_LIT2D_WEATHER_SNOW; kind <= SU_LIT2D_WEATHER_DUST; kind++) {
        s.lit.look.weather[0] = (float)kind;
        s.lit.look.weather[1] = 1.0f;
        draw(r, &s);
        CHECK(memcmp(clear, image, sizeof image) != 0);
    }
}

static void refused(SuRenderer *r, const SuRenderHandle atlas[3], const SuMat4f *projection) {
    Scene good, s;
    dark_room(&good, atlas, projection);
    good.lit.light_count = 1;
#define REFUSE(change) do { \
        s = good; \
        s.frame.sprites_2d = s.sprites; \
        s.frame.sprite_2d_batches = s.batches; \
        s.frame.lit_2d = &s.lit; \
        s.lit.lights = &s.light; \
        change; \
        CHECK(su_render_frame_ex(r, &s.frame) == SU_E_INVALID_ARGUMENT); \
    } while (0)
    REFUSE(s.lit.view_min[0] = NAN);
    REFUSE(s.lit.view_min[1] = 1.0e30f);
    REFUSE(s.lit.view_size[0] = 0.0f);
    REFUSE(s.lit.view_size[1] = 1.0e9f);
    REFUSE(s.lit.margin = 33.0f);
    REFUSE(s.lit.look.fog[3] = INFINITY);
    REFUSE(s.lit.look.style[0] = (float)(SU_LIT2D_GROUND_EDEN + 1)); /* also without a map */
    REFUSE(s.lit.look.style[0] = -1.0f);
    REFUSE(s.lit.light_count = SU_LIT2D_MAX_LIGHTS + 1u);
    REFUSE(s.lit.lights = NULL);
    REFUSE(s.light.radius = 0.0f);
    REFUSE(s.light.color[1] = NAN);
    REFUSE(s.lit.cell_w = 4);
    REFUSE((s.lit.cell_w = s.lit.cell_h = 4));
    REFUSE((s.lit.cells = s.cells, s.lit.cell_w = s.lit.cell_h = 257));
    REFUSE(s.frame.sprite_2d_count = s.frame.sprite_2d_batch_count = 0);
    REFUSE(s.sprites[0].flags = 8u);
#undef REFUSE
}

/* The plain sprite path before and after lit frames, and callers of API 17 and earlier, which do not know lit_2d. */
static void plain_frames(SuRenderer *r, const SuRenderHandle atlas[3], const SuMat4f *projection, int first) {
    Scene s;
    dark_room(&s, atlas, projection);
    s.batches[0].texture = atlas[0];
    s.sprites[0] = sprite(0, 0, 1, 1, 0, 0.5f);
    s.sprites[0].offset.z = -2.0f;
    s.frame.lit_2d = NULL;
    draw(r, &s);
    if (first) memcpy(plain, image, sizeof image);
    CHECK(brightest() > 100 && memcmp(plain, image, sizeof image) == 0);
    s.frame.lit_2d = &s.lit;
    s.frame.struct_size = SU_RENDER_FRAME_DESC_V17_SIZE;
    draw(r, &s);
    CHECK(memcmp(plain, image, sizeof image) == 0);
    s.frame.struct_size = SU_RENDER_FRAME_DESC_V16_SIZE;
    draw(r, &s);
    CHECK(memcmp(plain, image, sizeof image) == 0);
    s.sprites[0].flags = SU_RENDER_2D_UNLIT; /* a lit-only flag */
    CHECK(su_render_frame_ex(r, &s.frame) == SU_E_INVALID_ARGUMENT);
}

int main(void) {
    const SuMat4f ortho = su_mat4f_ortho_rz(-2, 2, -2, 2, 0.1f, 10.0f);
    SuRenderDesc d = {0};
    SuRenderDeviceInfo info;
    SuRenderStats stats, start;
    SuRenderHandle atlas[3];
    SuRenderer *r = NULL;
    Scene s;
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
    atlas[0] = pixel_texture(r, 255, 255, 255, 255);
    atlas[1] = pixel_texture(r, 255, 255, 255, 255);
    atlas[2] = pixel_texture(r, 128, 128, 255, 0); /* flat, full relief, matt */
    plain_frames(r, atlas, &ortho, 1);
    CHECK(su_render_stats(r, &start) == SU_OK);
    if (!su_render_lit2d_supported(r)) {
        dark_room(&s, atlas, &ortho);
        CHECK(su_render_frame_ex(r, &s.frame) == SU_E_UNSUPPORTED_METHOD);
        printf("%s cannot run the lit 2D pipeline\n", info.name);
        su_render_destroy(r);
        return failures != 0u ? 1 : 77;
    }
    printf("Lit 2D on %s\n", info.name);
    lamps(r, atlas, &ortho);
    sun(r, atlas, &ortho);
    glow(r, atlas, &ortho);
    unlit(r, atlas, &ortho);
    grounds_and_weather(r, atlas, &ortho);
    refused(r, atlas, &ortho);
    plain_frames(r, atlas, &ortho, 0);

    dark_room(&s, atlas, &ortho);      /* a released atlas drops the frame's sprites */
    CHECK(su_render_release(r, atlas[2]) == SU_OK);
    CHECK(su_render_frame_ex(r, &s.frame) == SU_OK);
    CHECK(su_render_stats(r, &stats) == SU_OK && stats.dropped == 1u && stats.sprites_2d_drawn == 0u);
    CHECK(getenv("SUTEKH_REQUIRE_VALIDATION") == NULL || stats.validation_enabled != 0u);
    CHECK(stats.validation_errors == 0u && stats.validation_warnings == start.validation_warnings); /* none of its own */
    printf("Validation %s, %u errors, %u warnings (%u before lit frames)\n", stats.validation_enabled ? "on" : "unavailable",
           (unsigned)stats.validation_errors, (unsigned)stats.validation_warnings, (unsigned)start.validation_warnings);
    su_render_destroy(r);
    printf("%u checks, %u failures\n", checks, failures);
    return failures != 0u;
}
