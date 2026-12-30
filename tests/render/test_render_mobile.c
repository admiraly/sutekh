/* What phones need of the renderer (sutekh/render.h, API 19), pixel-checked offscreen:
 *   - an output stored turned by 90, 180 and 270 degrees shows the same picture, scissored HUD batches included;
 *   - a render scale below 1 changes only the scene: the HUD keeps every pixel, the scene stays close to the full-size
 *     one, and returning to 1 gives the first image back;
 *   - the tile pass gives the same picture as the full pass (sky, lit and shadowed meshes, blending against depth,
 *     particles, haze, bloom, HUD), and refuses or skips what it does not draw;
 *   - on Windows, a real window surface is released and attached again, to the same window and to a new one.
 * Exit 77 without a usable Vulkan device. */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#if defined(_WIN32) && !defined(_CRT_SECURE_NO_WARNINGS)
#define _CRT_SECURE_NO_WARNINGS
#endif
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sutekh/asset.h"
#include "render/su_render_vk_int.h" /* test seam: su_rvk_test_turns */

#define W 200u
#define H 120u

static long g_checks = 0;
static long g_fail = 0;

#define CHECK(cond)                                                                  \
    do {                                                                             \
        g_checks++;                                                                  \
        if (!(cond)) {                                                               \
            g_fail++;                                                                \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                            \
    } while (0)

static uint8_t g_full[W * H * 4u];
static uint8_t g_img[W * H * 4u];
static uint8_t g_tmp[W * H * 4u];

static SuVec3f v3(float x, float y, float z) {
    SuVec3f v;
    v.x = x;
    v.y = y;
    v.z = z;
    return v;
}

typedef struct Scene {
    SuRenderFrameDesc f;
    SuRenderInstance inst[3];
    SuRenderObject obj[2];
    SuFxVertex fx[12];
    SuFxBatch batch[2];
    SuFxVertex glow[64];
    SuHazeVolume haze;
    SuHudVertex hud_v[4096];
    SuHud hud;
    SuHudBatch hud_b[3];
    SuRenderHandle model, tex;
} Scene;

static void quad(SuAssetVertex *v, uint32_t *idx, float half) {
    static const float xy[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    static const uint32_t order[6] = {0, 1, 2, 0, 2, 3};
    int i;
    memset(v, 0, 4u * sizeof *v);
    for (i = 0; i < 4; i++) {
        v[i].pos[0] = xy[i][0] * half;
        v[i].pos[1] = xy[i][1] * half;
        v[i].normal[2] = 1.0f;
        v[i].tangent[0] = v[i].tangent[3] = 1.0f;
        v[i].uv0[0] = (xy[i][0] + 1.0f) * 0.5f;
        v[i].uv0[1] = (1.0f - xy[i][1]) * 0.5f;
    }
    memcpy(idx, order, sizeof order);
}

static void make_resources(SuRenderer *r, Scene *s) {
    SuAssetVertex v[4];
    uint32_t idx[6];
    uint8_t texels[16 * 16 * 4];
    const uint8_t *mips[1];
    SuAssetSubmesh sm;
    SuRenderMeshDesc md;
    SuRenderMaterialDesc mat;
    SuRenderModelNode mn;
    SuRenderTextureDesc td;
    SuRenderHandle material = 0;
    SuRenderHandle mesh = 0;
    uint32_t i;
    for (i = 0; i < 256u; i++) {
        float x = ((float)(i % 16u) + 0.5f) / 8.0f - 1.0f;
        float y = ((float)(i / 16u) + 0.5f) / 8.0f - 1.0f;
        float a = fmaxf(0.0f, 1.0f - sqrtf(x * x + y * y));
        texels[i * 4u] = texels[i * 4u + 1u] = texels[i * 4u + 2u] = texels[i * 4u + 3u] = (uint8_t)(a * 255.0f + 0.5f);
    }
    mips[0] = texels;
    memset(&td, 0, sizeof td);
    td.width = td.height = 16;
    td.format = SU_TEX_RGBA8_UNORM;
    td.mip_count = 1;
    td.mip_data = mips;
    td.flags = SU_RENDER_UPLOAD_COPY;
    CHECK(su_render_texture_create(r, &td, &s->tex) == SU_OK);
    memset(&mat, 0, sizeof mat);
    su_asset_material_default(&mat.factors);
    mat.factors.base_color[0] = 0.7f;
    mat.factors.base_color[1] = 0.5f;
    mat.factors.base_color[2] = 0.3f;
    mat.factors.base_color[3] = 1.0f;
    mat.factors.roughness = 0.7f;
    mat.factors.metallic = 0.0f;
    CHECK(su_render_material_create(r, &mat, &material) == SU_OK);
    quad(v, idx, 3.0f);
    memset(&sm, 0, sizeof sm);
    sm.index_count = 6;
    sm.radius = 4.3f;
    memset(&md, 0, sizeof md);
    md.vertices = v;
    md.vertex_count = 4;
    md.indices = idx;
    md.index_count = 6;
    md.submeshes = &sm;
    md.submesh_count = 1;
    md.materials = &material;
    md.radius = 4.3f;
    md.flags = SU_RENDER_UPLOAD_COPY;
    CHECK(su_render_mesh_create(r, &md, &mesh) == SU_OK);
    memset(&mn, 0, sizeof mn);
    mn.transform[0] = mn.transform[5] = mn.transform[10] = mn.transform[15] = 1.0f;
    mn.lod_mesh[0] = mesh;
    mn.lod_screen[0] = 1.0f;
    mn.lod_count = 1;
    CHECK(su_render_model_create(r, &mn, 1, &s->model) == SU_OK);
}

/* A wall with a floating translucent card and three debug shapes before it, a soft textured quad through the wall, an
 * additive glow, haze, and a HUD of a full-size batch and two scissored ones. */
static void make_scene(Scene *s, int bloom) {
    static const float white[4] = {3.0f, 2.0f, 1.0f, 1.0f};
    SuRenderFrameDesc *f = &s->f;
    SuFxBuffer b;
    uint32_t i;
    memset(f, 0, sizeof *f);
    f->struct_size = sizeof *f;
    f->camera.rot.w = 1.0f;
    f->camera.fov_y = 1.0f;
    f->camera.near_z = 0.05f;
    f->light.sun_dir = v3(-0.4f, -0.5f, -0.77f);
    f->light.up = v3(0, 1, 0);
    f->light.sun_intensity = 2.0f;
    f->light.sun_color = v3(1.0f, 0.95f, 0.85f);
    f->light.sky_zenith = v3(0.1f, 0.2f, 0.5f);
    f->light.sky_horizon = v3(0.5f, 0.5f, 0.6f);
    f->light.sky_nadir = v3(0.1f, 0.1f, 0.1f);
    f->light.ambient = 0.4f;
    f->light.exposure = 1.0f;
    f->shadow.flags = SU_SHADOW_ON;
    f->shadow.size = 512;
    f->shadow.distance = 20.0f;
    memset(s->obj, 0, sizeof s->obj);
    for (i = 0; i < 2u; i++) {
        s->obj[i].rot.w = 1.0f;
        s->obj[i].scale = i == 0u ? 1.0f : 0.25f;
        s->obj[i].tint[0] = s->obj[i].tint[1] = s->obj[i].tint[2] = 1.0f;
        s->obj[i].tint[3] = i == 0u ? 1.0f : 0.5f;
        s->obj[i].emissive = 1.0f;
        s->obj[i].model = s->model;
        s->obj[i].pos = i == 0u ? su_wpos(0.5, -1.0, -8.0) : su_wpos(-1.2, 0.6, -4.0);
    }
    f->objects = s->obj;
    f->object_count = 2;
    memset(s->inst, 0, sizeof s->inst);
    for (i = 0; i < 3u; i++) {
        s->inst[i].pos[0] = -2.0f + 2.0f * (float)i;
        s->inst[i].pos[1] = -0.8f + 0.5f * (float)i;
        s->inst[i].pos[2] = -6.0f;
        s->inst[i].scale = 0.5f;
        s->inst[i].rot[3] = 1.0f;
        s->inst[i].color[i] = 0.8f;
        s->inst[i].color[3] = 1.0f;
        s->inst[i].mesh = i;
    }
    f->debug_instances = s->inst;
    f->debug_instance_count = 3;
    /* the soft quad cuts the wall's depth: x from -1 to 3, z from -7 to -9 */
    {
        static const float c[4][5] = {{-1, -2, -7, 0, 1}, {3, -2, -9, 1, 1}, {3, 2, -9, 1, 0}, {-1, 2, -7, 0, 0}};
        static const int order[6] = {0, 1, 2, 0, 2, 3};
        for (i = 0; i < 12u; i++) {
            const float *p = c[order[i % 6u]];
            SuFxVertex *v = &s->fx[i];
            v->pos[0] = p[0] - (i < 6u ? 0.0f : 2.0f);
            v->pos[1] = p[1];
            v->pos[2] = p[2] + (i < 6u ? 0.0f : 2.0f);
            v->uv[0] = p[3];
            v->uv[1] = p[4];
            v->color[0] = i < 6u ? 0.2f : 0.6f;
            v->color[1] = 0.5f;
            v->color[2] = i < 6u ? 0.9f : 0.1f;
            v->color[3] = 0.8f;
        }
    }
    memset(s->batch, 0, sizeof s->batch);
    for (i = 0; i < 2u; i++) {
        s->batch[i].texture = s->tex;
        s->batch[i].blend = i == 0u ? SU_FX_BLEND_PREMUL : SU_FX_BLEND_ADD;
        s->batch[i].first_vertex = i * 6u;
        s->batch[i].vertex_count = 6;
        s->batch[i].soft_distance = 0.5f;
    }
    f->fx_tex = s->fx;
    f->fx_tex_vertex_count = 12;
    f->fx_batches = s->batch;
    f->fx_batch_count = 2;
    memset(&b, 0, sizeof b);
    b.v = s->glow;
    b.cap = 64;
    su_fx_billboard(&b, v3(1.5f, 1.2f, -5.0f), 0.4f, 0.0f, white, su_mat4f_identity());
    f->fx = s->glow;
    f->fx_vertex_count = b.count;
    memset(&s->haze, 0, sizeof s->haze);
    s->haze.pos = su_wpos(-1.5, -0.5, -7.0);
    s->haze.transform = su_mat4f_identity();
    s->haze.transform.m[0] = s->haze.transform.m[5] = s->haze.transform.m[10] = 1.5f;
    s->haze.color[0] = 0.2f;
    s->haze.color[1] = 0.3f;
    s->haze.color[2] = 0.35f;
    s->haze.density = 0.4f;
    s->haze.blend = SU_HAZE_OVER;
    f->haze = &s->haze;
    f->haze_count = 1;
    if (bloom) {
        f->post.flags = SU_POST_BLOOM;
        f->post.bloom_threshold = 0.8f;
        f->post.bloom_intensity = 0.6f;
    }
    su_hud_begin(&s->hud, s->hud_v, 4096, W, H);
    su_hud_rect(&s->hud, 3.0f, 5.0f, 40.0f, 9.0f, 0xff2040e0u);
    (void)su_hud_text(&s->hud, 6.0f, 6.0f, 1.0f, 0xffffffffu, "HP 120");
    s->hud_b[0] = su_hud_batch(0, 0, &s->hud);
    i = s->hud.count;
    su_hud_rect(&s->hud, 0.0f, 0.0f, (float)W, (float)H, 0xff30c050u);
    s->hud_b[1] = su_hud_batch(0, i, &s->hud);
    s->hud_b[1].flags = SU_HUD_BATCH_SCISSOR;
    s->hud_b[1].scissor_x = 150;
    s->hud_b[1].scissor_y = 90;
    s->hud_b[1].scissor_w = 100; /* past the right edge */
    s->hud_b[1].scissor_h = 13;
    s->hud_b[2] = s->hud_b[1];
    s->hud_b[2].scissor_x = -4;
    s->hud_b[2].scissor_y = 110;
    s->hud_b[2].scissor_w = 11;
    s->hud_b[2].scissor_h = 5;
    f->hud = s->hud_v;
    f->hud_vertex_count = s->hud.count;
    f->hud_batches = s->hud_b;
    f->hud_batch_count = 3;
}

static int in_hud(uint32_t x, uint32_t y) {
    return (x >= 3u && x < 43u && y >= 5u && y < 14u) || (x >= 150u && y >= 90u && y < 103u) || (x < 7u && y >= 110u && y < 115u);
}

static int draw(SuRenderer *r, const Scene *s, uint8_t *out) {
    int k;
    for (k = 0; k < 3; k++) {
        if (su_render_frame_ex(r, &s->f) != SU_OK) {
            fprintf(stderr, "frame: %s\n", su_render_last_error(r));
            CHECK(!"su_render_frame_ex");
            return 0;
        }
    }
    CHECK(su_render_readback(r, out, (size_t)W * H * 4u) == SU_OK);
    return 1;
}

typedef struct Diff {
    int max;
    double mean;
    int hud_max;
} Diff;

static Diff compare(const uint8_t *a, const uint8_t *b) {
    Diff d = {0, 0.0, 0};
    uint32_t x, y, c;
    for (y = 0; y < H; y++) {
        for (x = 0; x < W; x++) {
            for (c = 0; c < 3u; c++) {
                int e = abs((int)a[(y * W + x) * 4u + c] - (int)b[(y * W + x) * 4u + c]);
                if (in_hud(x, y)) {
                    d.hud_max = e > d.hud_max ? e : d.hud_max;
                } else {
                    d.max = e > d.max ? e : d.max;
                    d.mean += e;
                }
            }
        }
    }
    d.mean /= (double)W * H * 3.0;
    return d;
}

/* The stored image back to the picture: 1 turn clockwise puts picture (x, y) at (H - 1 - y, x) of an H-wide image. */
static void upright(const uint8_t *in, uint32_t turns, uint8_t *out) {
    uint32_t x, y;
    for (y = 0; y < H; y++) {
        for (x = 0; x < W; x++) {
            uint32_t sx = turns == 1u ? H - 1u - y : turns == 2u ? W - 1u - x : turns == 3u ? y : x;
            uint32_t sy = turns == 1u ? x : turns == 2u ? H - 1u - y : turns == 3u ? W - 1u - x : y;
            memcpy(out + ((size_t)y * W + x) * 4u, in + ((size_t)sy * ((turns & 1u) != 0u ? H : W) + sx) * 4u, 4u);
        }
    }
}

static SuRenderer *create(uint32_t flags, int32_t device) {
    SuRenderDesc d;
    SuRenderer *r = NULL;
    char msg[256];
    memset(&d, 0, sizeof d);
    d.struct_size = sizeof d;
    d.flags = SU_RENDER_FLAG_VALIDATION | flags;
    d.width = W;
    d.height = H;
    d.device_index = device;
    if (su_render_create(&d, &r, msg) != SU_OK) {
        printf("no renderer: %s\n", msg);
        return NULL;
    }
    return r;
}

static void finish(SuRenderer *r, const char *what) {
    SuRenderStats st;
    CHECK(su_render_stats(r, &st) == SU_OK);
    CHECK(getenv("SUTEKH_REQUIRE_VALIDATION") == NULL || st.validation_enabled != 0u);
    CHECK(st.validation_errors == 0u && st.validation_warnings == 0u);
    printf("%s: validation %u, errors %u, warnings %u\n", what, st.validation_enabled, st.validation_errors,
           st.validation_warnings);
    su_render_destroy(r);
}

static void test_turns(SuRenderer *r, Scene *s, int bloom) {
    uint32_t t;
    make_scene(s, bloom);
    if (!draw(r, s, g_full)) {
        return;
    }
    for (t = 1; t < 4u; t++) {
        SuRenderStats st;
        Diff d;
        su_rvk_test_turns(r, t);
        if (!draw(r, s, g_tmp)) {
            return;
        }
        upright(g_tmp, t, g_img);
        d = compare(g_full, g_img);
        CHECK(su_render_stats(r, &st) == SU_OK && st.output_turns == t && st.width == W && st.height == H);
        CHECK(d.max <= 1 && d.hud_max == 0);
        printf("turned %u, bloom %d: scene max %d mean %.4f, HUD max %d\n", (unsigned)t * 90u, bloom, d.max, d.mean, d.hud_max);
    }
    su_rvk_test_turns(r, 0);
    CHECK(draw(r, s, g_img) && memcmp(g_img, g_full, sizeof g_full) == 0);
}

static void test_scale(SuRenderer *r, Scene *s, int bloom) {
    static const float scales[3] = {0.75f, 0.5f, 0.25f};
    SuRenderStats st;
    int i;
    make_scene(s, bloom);
    if (!draw(r, s, g_full)) {
        return;
    }
    CHECK(su_render_stats(r, &st) == SU_OK && st.scene_width == W && st.scene_height == H && st.scene_bytes_per_pixel == 36u);
    for (i = 0; i < 3; i++) {
        Diff d;
        CHECK(su_render_set_scale(r, scales[i]) == SU_OK);
        if (!draw(r, s, g_img)) {
            return;
        }
        d = compare(g_full, g_img);
        CHECK(su_render_stats(r, &st) == SU_OK && st.scene_width == (uint32_t)(W * scales[i] + 0.5f) &&
              st.scene_height == (uint32_t)(H * scales[i] + 0.5f) && st.width == W && st.height == H);
        CHECK(d.hud_max == 0);
        CHECK(d.max > 8 && d.mean < (bloom ? 6.0 : 4.5)); /* edges soften, the picture stays */
        printf("scale %.2f, bloom %d: scene max %d mean %.3f, HUD max %d\n", (double)scales[i], bloom, d.max, d.mean, d.hud_max);
    }
    CHECK(su_render_set_scale(r, 0.2f) == SU_E_INVALID_ARGUMENT && su_render_set_scale(r, 1.1f) == SU_E_INVALID_ARGUMENT &&
          su_render_set_scale(r, NAN) == SU_E_INVALID_ARGUMENT && su_render_set_scale(NULL, 1.0f) == SU_E_INVALID_ARGUMENT);
    CHECK(su_render_set_scale(r, 1.0f) == SU_OK);
    CHECK(draw(r, s, g_img) && memcmp(g_img, g_full, sizeof g_full) == 0);
}

static void test_tile(SuRenderer *full, Scene *fs, SuRenderer *tile, Scene *ts, int bloom) {
    SuRenderStats st;
    Diff d;
    make_scene(fs, bloom);
    make_scene(ts, bloom);
    if (!draw(full, fs, g_full) || !draw(tile, ts, g_img)) {
        return;
    }
    d = compare(g_full, g_img);
    CHECK(su_render_stats(tile, &st) == SU_OK && (st.scene_bytes_per_pixel == 4u || st.scene_bytes_per_pixel == 8u));
    CHECK(d.max <= 6 && d.mean < 0.8 && d.hud_max == 0);
    printf("tile pass, bloom %d: %u bytes per pixel, scene max %d mean %.3f, HUD max %d\n", bloom, st.scene_bytes_per_pixel,
           d.max, d.mean, d.hud_max);
    CHECK(st.haze_volumes_drawn == 1u && st.fx_batches_drawn == 2u && st.fx_batches_skipped == 0u);
    /* what it leaves out is counted, not drawn wrongly */
    ts->batch[1].distortion.mode = SU_DISTORT_RING;
    ts->batch[1].distortion.strength = 0.02f;
    CHECK(su_render_frame_ex(tile, &ts->f) == SU_OK && su_render_stats(tile, &st) == SU_OK);
    CHECK(st.fx_batches_drawn == 1u && st.fx_batches_skipped == 1u && st.distortion_draws == 0u);
    ts->f.output_alpha = SU_RENDER_OUTPUT_ALPHA_PREMULTIPLIED;
    CHECK(su_render_frame_ex(tile, &ts->f) == SU_E_INVALID_ARGUMENT);
    ts->f.output_alpha = SU_RENDER_OUTPUT_ALPHA_OPAQUE;
}

#if defined(_WIN32)
static HWND make_window(int w, int h) {
    WNDCLASSW wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"sutekh_test_render_mobile";
    (void)RegisterClassW(&wc);
    return CreateWindowExW(0, wc.lpszClassName, L"test_render_mobile", WS_POPUP, 0, 0, w, h, NULL, NULL, wc.hInstance, NULL);
}

static void window_desc(SuRenderDesc *d, HWND w) {
    memset(d, 0, sizeof *d);
    d->struct_size = sizeof *d;
    d->flags = SU_RENDER_FLAG_VALIDATION | SU_RENDER_FLAG_TILE_PASS;
    d->hwnd = w;
    d->width = W;
    d->height = H;
    d->device_index = -1;
}

static void test_surface(void) {
    HWND a = make_window(320, 200);
    HWND b = make_window(260, 300);
    SuRenderDesc d;
    SuRenderer *r = NULL;
    SuRenderStats st;
    Scene *s = calloc(1, sizeof *s);
    char msg[256];
    int round;
    if (a == NULL || b == NULL || s == NULL) {
        printf("surface: no window on this session, skipped\n");
        free(s);
        return;
    }
    window_desc(&d, a);
    if (su_render_create(&d, &r, msg) != SU_OK) {
        printf("surface: skipped, %s\n", msg);
        free(s);
        return;
    }
    make_resources(r, s);
    make_scene(s, 1);
    CHECK(su_render_frame_ex(r, &s->f) == SU_OK && su_render_frame_ex(r, &s->f) == SU_OK);
    CHECK(su_render_surface_attach(r, &d) == SU_E_INVALID_ARGUMENT); /* one is attached */
    for (round = 0; round < 3; round++) {
        HWND w = round == 0 ? a : b;
        CHECK(su_render_surface_release(r) == SU_OK && su_render_surface_release(r) == SU_OK);
        CHECK(su_render_frame_ex(r, &s->f) == SU_E_RESOURCE_LIMIT);
        su_render_resize(r, 500, 400);
        CHECK(su_render_frame_ex(r, &s->f) == SU_E_RESOURCE_LIMIT);
        if (round == 1) {
            (void)DestroyWindow(a); /* the old window goes away while nothing is attached */
        }
        CHECK(su_render_surface_attach(r, NULL) == SU_E_INVALID_ARGUMENT);
        window_desc(&d, NULL);
        CHECK(su_render_surface_attach(r, &d) == SU_E_INVALID_ARGUMENT); /* no window in it */
        window_desc(&d, w);
        CHECK(su_render_surface_attach(r, &d) == SU_OK);
        CHECK(su_render_frame_ex(r, &s->f) == SU_OK && su_render_frame_ex(r, &s->f) == SU_OK &&
              su_render_frame_ex(r, &s->f) == SU_OK);
        CHECK(su_render_stats(r, &st) == SU_OK && st.width == (round == 0 ? 320u : 260u) && st.height == (round == 0 ? 200u : 300u));
        CHECK(st.nodes_drawn > 0u); /* the meshes survived */
    }
    CHECK(su_render_surface_release(r) == SU_OK);
    finish(r, "window surface released and attached 3 times");
    (void)DestroyWindow(b);
    free(s);
}
#endif

int main(void) {
    SuRenderer *full = create(0, -1);
    SuRenderer *tile;
    Scene *fs = calloc(1, sizeof *fs);
    Scene *ts = calloc(1, sizeof *ts);
    SuRenderDeviceInfo info;
    int bloom;
    if (full == NULL || fs == NULL || ts == NULL) {
        return 77;
    }
    tile = create(SU_RENDER_FLAG_TILE_PASS, -1);
    CHECK(tile != NULL);
    if (tile == NULL) {
        return 1;
    }
    CHECK(su_render_device(full, &info) == SU_OK);
    printf("device: %s\n", info.name);
    make_resources(full, fs);
    make_resources(tile, ts);
    CHECK(su_render_surface_release(full) == SU_E_UNSUPPORTED_METHOD && su_render_surface_release(NULL) == SU_E_INVALID_ARGUMENT);
    for (bloom = 0; bloom < 2; bloom++) {
        test_turns(full, fs, bloom);
        test_scale(full, fs, bloom);
        test_tile(full, fs, tile, ts, bloom);
    }
    /* all three together, as on a phone */
    make_scene(ts, 1);
    CHECK(su_render_set_scale(tile, 0.5f) == SU_OK);
    su_rvk_test_turns(tile, 3);
    if (draw(tile, ts, g_tmp)) {
        Diff d;
        upright(g_tmp, 3, g_img);
        make_scene(fs, 1);
        CHECK(draw(full, fs, g_full));
        d = compare(g_full, g_img);
        CHECK(d.hud_max == 0 && d.mean < 6.0);
        printf("tile pass, scale 0.5, turned 270: scene mean %.3f, HUD max %d\n", d.mean, d.hud_max);
    }
    finish(full, "full pass");
    finish(tile, "tile pass");
#if defined(_WIN32)
    test_surface();
#endif
    free(fs);
    free(ts);
    printf("render_mobile: %ld checks, %ld failures\n", g_checks, g_fail);
    return g_fail != 0;
}
