/* sutekh/outdoor.h offscreen: a small beach with a post, an object, a figure and a cliff, checked by colours and positions.
 * Skipped (77) without a device that can run outdoor scenes. */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#include "sutekh/outdoor.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W 320u
#define H 180u
#define POINTS 65u
static int failures;
static uint8_t pixels[W * H * 4u];
static float height[POINTS * POINTS], shore[POINTS * POINTS];
static uint8_t shares[POINTS * POINTS * 4u], shade[POINTS * POINTS * 4u];
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "line %d: %s\n", __LINE__, #c); failures++; } } while (0)

static void flat_texture(SuAssetWriter *w, uint64_t id, uint32_t format, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    uint8_t t[4 * 4 * 4];
    const uint8_t *mips[1] = {t};
    uint32_t i;
    for (i = 0; i < 16u; i++) {
        t[i * 4u] = r;
        t[i * 4u + 1u] = g;
        t[i * 4u + 2u] = b;
        t[i * 4u + 3u] = a;
    }
    CHECK(su_asset_writer_add_texture(w, id, 4, 4, format, 0, 1, mips) == SU_OK);
}

/* A box standing on the ground: half a metre wide, two metres high. */
static void box(SuAssetWriter *w, const char *name, const float *color) {
    static const float n[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    SuAssetVertex v[24];
    uint32_t ix[36];
    SuAssetSubmesh sub;
    SuAssetMaterial m;
    SuAssetModelNode node;
    char id[64];
    uint32_t f, k;
    memset(v, 0, sizeof v);
    for (f = 0; f < 6u; f++) {
        float t[3] = {n[f][1], n[f][2], n[f][0]};
        float b[3] = {n[f][1] * t[2] - n[f][2] * t[1], n[f][2] * t[0] - n[f][0] * t[2], n[f][0] * t[1] - n[f][1] * t[0]};
        for (k = 0; k < 4u; k++) {
            float a = k == 1u || k == 2u ? 1.0f : -1.0f, c = k >= 2u ? 1.0f : -1.0f;
            SuAssetVertex *p = &v[f * 4u + k];
            p->pos[0] = (n[f][0] + t[0] * a + b[0] * c) * 0.25f;
            p->pos[1] = (n[f][1] + t[1] * a + b[1] * c) + 1.0f;
            p->pos[2] = (n[f][2] + t[2] * a + b[2] * c) * 0.25f;
            memcpy(p->normal, n[f], sizeof p->normal);
            memcpy(p->tangent, t, sizeof t);
            p->tangent[3] = 1.0f;
            p->uv0[0] = a;
            p->uv0[1] = c;
        }
        ix[f * 6u] = f * 4u;
        ix[f * 6u + 1u] = f * 4u + 1u;
        ix[f * 6u + 2u] = f * 4u + 2u;
        ix[f * 6u + 3u] = f * 4u;
        ix[f * 6u + 4u] = f * 4u + 2u;
        ix[f * 6u + 5u] = f * 4u + 3u;
    }
    su_asset_material_default(&m);
    memcpy(m.base_color, color, 3u * sizeof(float));
    m.metallic = 0.0f;
    m.roughness = 0.9f;
    snprintf(id, sizeof id, "%s/mat", name);
    CHECK(su_asset_writer_add_material(w, su_asset_id(id), &m) == SU_OK);
    memset(&sub, 0, sizeof sub);
    sub.index_count = 36;
    sub.material = su_asset_id(id);
    snprintf(id, sizeof id, "%s/mesh", name);
    CHECK(su_asset_writer_add_mesh(w, su_asset_id(id), v, 24, ix, 36, &sub, 1) == SU_OK);
    memset(&node, 0, sizeof node);
    node.transform[0] = node.transform[5] = node.transform[10] = node.transform[15] = 1.0f;
    node.lod_mesh[0] = su_asset_id(id);
    node.lod_screen[0] = 1.0f;
    node.lod_count = 1;
    snprintf(id, sizeof id, "%s/model", name);
    CHECK(su_asset_writer_add_model(w, su_asset_id(id), &node, 1) == SU_OK);
}

static const uint8_t *at(uint32_t x, uint32_t y) {
    return &pixels[(y * W + x) * 4u];
}

/* Where the pixels lie whose channel c is clearly the strongest: mean column, and how many. */
static uint32_t blob(uint32_t c, float *column) {
    uint32_t x, y, n = 0;
    double sum = 0.0;
    for (y = 0; y < H; y++) {
        for (x = 0; x < W; x++) {
            const uint8_t *p = at(x, y);
            int o1 = p[(c + 1u) % 3u], o2 = p[(c + 2u) % 3u];
            if ((int)p[c] > 60 && (int)p[c] > o1 * 2 && (int)p[c] > o2 * 2) {
                n++;
                sum += x;
            }
        }
    }
    *column = n > 0u ? (float)(sum / n) : -1.0f;
    return n;
}

static double brightness(uint32_t y0, uint32_t y1) {
    double s = 0.0;
    uint32_t x, y;
    for (y = y0; y < y1; y++) {
        for (x = 0; x < W; x++) s += at(x, y)[0] + at(x, y)[1] + at(x, y)[2];
    }
    return s / (3.0 * W * (y1 - y0));
}

static void shoot(SuRenderer *r, SuRenderFrameDesc *f, uint32_t frames) {
    uint32_t i;
    for (i = 0; i < frames; i++) {
        uint32_t st = su_render_frame_ex(r, f);
        CHECK(st == SU_OK);
        if (st != SU_OK) fprintf(stderr, "%s\n", su_render_last_error(r));
    }
    CHECK(su_render_readback(r, pixels, sizeof pixels) == SU_OK);
}

/* Descriptions that make no sense are refused before anything changes. */
static void refused(SuOutdoor *o, SuOutdoorGround good) {
    SuOutdoorGround g = good;
    g.layer_count = SU_OUTDOOR_LAYERS + 1u;
    CHECK(su_outdoor_ground(o, &g) == SU_E_INVALID_ARGUMENT);
    g.layer_count = 5; /* needs shares1 */
    CHECK(su_outdoor_ground(o, &g) == SU_E_INVALID_ARGUMENT);
    g = good;
    g.slope_layer = g.layer_count;
    CHECK(su_outdoor_ground(o, &g) == SU_E_INVALID_ARGUMENT);
    g = good;
    g.layers[1].size = 0.0f;
    CHECK(su_outdoor_ground(o, &g) == SU_E_INVALID_ARGUMENT);
    g = good;
    g.layers[1].grass = 1.5f;
    CHECK(su_outdoor_ground(o, &g) == SU_E_INVALID_ARGUMENT);
    g = good;
    g.layers[1].flags = 0x80u;
    CHECK(su_outdoor_ground(o, &g) == SU_E_INVALID_ARGUMENT);
    g = good;
    g.water_color[1] = NAN;
    CHECK(su_outdoor_ground(o, &g) == SU_E_INVALID_ARGUMENT);
    g = good;
    g.edge_hills = -1.0f;
    CHECK(su_outdoor_ground(o, &g) == SU_E_INVALID_ARGUMENT);
}

/* What a game chooses for its ground: a cliff of another layer, grass and water in its own colours, land without a sea. */
static void choices(SuRenderer *r, SuOutdoor *o, SuRenderFrameDesc f, SuOutdoorFrame of, SuOutdoorGround g) {
    SuOutdoorStats st;
    float where;
    uint32_t sand, rock;
    f.outdoor_frame = &of;
    CHECK(su_outdoor_place(o, NULL, 0) == SU_OK);
    of.reset = 1;
    of.sun_dir[1] = 0.8f;
    of.object_count = of.figure_count = of.light_count = 0;
    /* towards the cliff at +x, which is sand like everything else until the slopes get a layer */
    f.camera.pos = su_wpos(26.0, 9.0, 0.0);
    f.camera.rot = su_quatf_axis_angle((SuVec3f){0.0f, 1.0f, 0.0f}, -1.5707963f);
    shoot(r, &f, 2);
    sand = blob(1, &where);
    g.slope_layer = 1;
    CHECK(su_outdoor_ground(o, &g) == SU_OK);
    shoot(r, &f, 2);
    rock = blob(1, &where);
    CHECK(sand == 0u && rock > W * 20u);
    /* red grass, only on layers that let it grow */
    f.camera.pos = su_wpos(20.0, 4.2, 0.0);
    of.grass_reach = 25.0f;
    g.grass_color[0] = g.dry_grass_color[0] = 0.5f;
    g.grass_height = 1.2f;
    CHECK(su_outdoor_ground(o, &g) == SU_OK);
    shoot(r, &f, 2);
    CHECK(blob(0, &where) == 0u);
    g.layers[0].grass = 1.0f;
    CHECK(su_outdoor_ground(o, &g) == SU_OK);
    shoot(r, &f, 2);
    CHECK(blob(0, &where) > W * 10u);
    /* red water, from above */
    f.camera.pos = su_wpos(-50.0, 12.0, 0.0);
    f.camera.rot = su_quatf_axis_angle((SuVec3f){1.0f, 0.0f, 0.0f}, -1.4f);
    g.water_color[0] = 0.6f;
    g.water_absorption[0] = g.water_absorption[1] = g.water_absorption[2] = 2.0f;
    CHECK(su_outdoor_ground(o, &g) == SU_OK);
    shoot(r, &f, 2);
    CHECK(at(160, 90)[0] > at(160, 90)[1] && at(160, 90)[0] > at(160, 90)[2]);
    /* no sea: no water, and the land goes on past the region's edge instead of sinking */
    g.shore = NULL;
    g.shade = NULL;
    CHECK(su_outdoor_ground(o, &g) == SU_OK);
    f.camera.pos = su_wpos(60.0, 33.5, -40.0);
    f.camera.rot = (SuQuatf){0.0f, 0.0f, 0.0f, 1.0f};
    of.grass_reach = -1.0f;
    shoot(r, &f, 2);
    CHECK(su_outdoor_stats(o, &st) == SU_OK && st.sea_squares == 0u);
    CHECK(at(160, 100)[0] > at(160, 100)[2]); /* sand to the horizon */
}

static void run(SuRenderer *r, const SuAssetPak *pak, uint32_t flags, const char *picture) {
    SuOutdoorDesc d;
    SuOutdoor *o = NULL;
    SuOutdoorGround g;
    SuOutdoorFrame of;
    SuRenderFrameDesc f;
    SuOutdoorInstance post, thing;
    SuOutdoorFigure man;
    SuOutdoorWeights weights[24];
    SuOutdoorStats st;
    float bones[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    float where, moved, sphere[4];
    void *old;
    SuRender2dLit lit;
    uint32_t n, i;
    char message[256];
    memset(&d, 0, sizeof d);
    d.struct_size = sizeof d;
    d.flags = flags;
    d.max_vertices = 100000;
    d.max_indices = 100000;
    d.max_figure_vertices = 100000;
    d.max_visible = 100000;
    d.sky_size = 256;
    n = su_outdoor_create(r, &d, &o, message);
    if (n == SU_E_UNSUPPORTED_METHOD) {
        printf("skipped: %s\n", message);
        exit(77);
    }
    CHECK(n == SU_OK);
    if (n != SU_OK) {
        fprintf(stderr, "%s\n", message);
        return;
    }
    memset(&f, 0, sizeof f);
    f.struct_size = sizeof f;
    f.camera.pos = su_wpos(8.0, 5.0, 14.0);
    f.camera.rot.w = 1.0f;
    f.camera.fov_y = 1.0f;
    f.camera.near_z = 0.1f;
    f.outdoor = o;
    memset(&of, 0, sizeof of);
    of.struct_size = sizeof of;
    of.reset = 1;
    of.time_s = 10.0;
    of.dt_s = 1.0f / 60.0f;
    of.sun_dir[0] = 0.5f;
    of.sun_dir[1] = 0.8f;
    of.sun_dir[2] = 0.4f;
    of.wave_height = 0.4f;
    of.grass_reach = -1.0f;
    f.outdoor_frame = &of;
    CHECK(su_render_frame_ex(r, &f) == SU_E_INVALID_ARGUMENT); /* no ground yet */
    CHECK(su_outdoor_add_pack(o, pak) == SU_OK);
    memset(&g, 0, sizeof g);
    g.struct_size = sizeof g;
    g.points = POINTS;
    g.spacing = 2.0f;
    g.height = height;
    g.shore = shore;
    g.map_size = POINTS;
    g.shares0 = shares;
    g.shade = shade;
    g.pak = pak;
    g.slope_layer = SU_OUTDOOR_NO_LAYER;
    CHECK(su_outdoor_ground(o, &g) == SU_E_INVALID_ARGUMENT); /* no layers */
    g.layer_count = 2;
    g.layers[0].albedo = 1u;
    g.layers[0].detail = su_asset_id("detail");
    g.layers[0].size = 3.0f;
    g.layers[0].soak = 1.0f;
    g.layers[1] = g.layers[0];
    g.layers[1].albedo = su_asset_id("rock");
    g.layers[1].flags = SU_OUTDOOR_LAYER_ROCK;
    CHECK(su_outdoor_ground(o, &g) == SU_E_INVALID_ARGUMENT); /* a picture that is not there */
    g.layers[0].albedo = su_asset_id("sand");
    refused(o, g);
    CHECK(su_outdoor_ground(o, &g) == SU_OK);
    memset(&post, 0, sizeof post);
    post.rot.w = 1.0f;
    post.pos[0] = 8.0f;
    post.pos[1] = 3.0f;
    post.pos[2] = 4.0f;
    post.scale = 1.0f;
    post.model = su_outdoor_model(o, su_asset_id("red/model"));
    post.tint = 0xFFFFFFFFu;
    CHECK(post.model != SU_OUTDOOR_NO_MODEL && su_outdoor_model(o, 77u) == SU_OUTDOOR_NO_MODEL);
    CHECK(su_outdoor_model_bounds(o, post.model, sphere) == SU_OK && fabsf(sphere[1] - 1.0f) < 0.01f && sphere[3] > 1.0f);
    CHECK(su_outdoor_place(o, &post, 1) == SU_OK);

    /* facing -z: sky above, beach below, the post in the middle */
    shoot(r, &f, 3);
    if (picture != NULL) {
        FILE *out = fopen(picture, "wb");
        if (out != NULL) {
            fprintf(out, "P6\n%u %u\n255\n", W, H);
            for (i = 0; i < W * H; i++) (void)fwrite(pixels + i * 4u, 1, 3, out);
            (void)fclose(out);
        }
    }
    CHECK(brightness(0, 20) > 60.0);
    CHECK(at(160, 5)[2] > at(160, 5)[0]); /* blue sky */
    CHECK(at(300, 160)[0] > at(300, 160)[2]); /* yellow sand */
    n = blob(0, &where);
    CHECK(n > 200u && fabsf(where - 160.0f) < 6.0f);
    CHECK(su_outdoor_stats(o, &st) == SU_OK && st.instances == 1u && st.draws == 1u && st.ground_squares > 0u);

    /* an API 17 description ends before lit_2d; nothing past its end may be read */
    f.struct_size = SU_RENDER_FRAME_DESC_V17_SIZE;
    old = malloc(SU_RENDER_FRAME_DESC_V17_SIZE);
    CHECK(old != NULL);
    if (old != NULL) {
        memcpy(old, &f, SU_RENDER_FRAME_DESC_V17_SIZE);
        shoot(r, old, 3);
        CHECK(blob(0, &where) > 200u && fabsf(where - 160.0f) < 6.0f);
        free(old);
    }
    f.struct_size = sizeof f;
    /* the outdoor scene replaces the sprites, so their lighting is ignored, even one that is not valid */
    memset(&lit, 0, sizeof lit);
    f.lit_2d = &lit;
    shoot(r, &f, 3);
    CHECK(blob(0, &where) > 200u && fabsf(where - 160.0f) < 6.0f);
    f.lit_2d = NULL;

    /* hidden, it is gone */
    post.flags = SU_OUTDOOR_HIDDEN;
    CHECK(su_outdoor_place(o, &post, 1) == SU_OK);
    of.reset = 0;
    shoot(r, &f, 2);
    CHECK(blob(0, &where) == 0u);

    /* a moving object and a figure that its bone carries aside */
    thing = post;
    thing.flags = 0;
    thing.pos[0] = 5.5f;
    thing.model = su_outdoor_model(o, su_asset_id("blue/model"));
    of.objects = &thing;
    of.object_count = 1;
    memset(weights, 0, sizeof weights);
    for (i = 0; i < 24u; i++) weights[i].weight[0] = 255;
    memset(&man, 0, sizeof man);
    man.at = thing;
    man.at.pos[0] = 9.0f;
    man.at.model = post.model;
    of.figures = &man;
    of.figure_count = 1;
    of.bones = bones;
    of.bone_count = 1;
    CHECK(su_render_frame_ex(r, &f) == SU_E_INVALID_ARGUMENT); /* no weights yet */
    CHECK(su_outdoor_model_weights(o, post.model, weights, 5) == SU_E_INVALID_ARGUMENT);
    CHECK(su_outdoor_model_weights(o, post.model, weights, 24) == SU_OK);
    shoot(r, &f, 2);
    CHECK(blob(2, &where) > 200u && where < 150.0f);
    CHECK(blob(0, &where) > 200u && where > 165.0f);
    CHECK(su_outdoor_stats(o, &st) == SU_OK && st.figures == 1u);
    bones[3] = 1.5f;
    shoot(r, &f, 2);
    CHECK(blob(0, &moved) > 200u && moved > where + 15.0f);

    /* the sea: towards -x, and it moves */
    f.camera.pos = su_wpos(-14.0, 4.0, 0.0);
    f.camera.rot = su_quatf_axis_angle((SuVec3f){0.0f, 1.0f, 0.0f}, 1.5707963f);
    of.reset = 1;
    shoot(r, &f, 2);
    CHECK(su_outdoor_stats(o, &st) == SU_OK && st.sea_squares > 0u);
    CHECK(at(160, 130)[2] >= at(160, 130)[0]);
    {
        static uint8_t before[sizeof pixels];
        double change = 0.0, mean = 0.0;
        memcpy(before, pixels, sizeof before);
        of.time_s += 1.0;
        of.reset = 0;
        shoot(r, &f, 1);
        for (i = W * 100u * 4u; i < W * 160u * 4u; i++) change += abs((int)pixels[i] - (int)before[i]);
        CHECK(change / (W * 60.0 * 4.0) > 0.3);
        for (i = 0; i < 4000u; i++) mean += su_outdoor_sea_height(o, (float)(i % 64u) * 7.3f, (float)(i / 64u) * 5.1f, 3.0);
        CHECK(fabs(mean / 4000.0) < 0.05);
        CHECK(fabsf(su_outdoor_sea_height(o, 3.0f, 4.0f, 5.0) - su_outdoor_sea_height(o, 3.0f, 4.0f, 6.0)) > 1e-4f);
    }

    /* night is darker than day, and lamps light it */
    {
        SuOutdoorLight lamp = {{-20.0f, 3.0f, 0.0f}, 12.0f, {40.0f, 20.0f, 6.0f}, 0.0f};
        double dark;
        of.sun_dir[1] = -0.6f;
        of.reset = 1;
        shoot(r, &f, 2);
        dark = brightness(0, H);
        of.lights = &lamp;
        of.light_count = 1;
        of.reset = 0;
        shoot(r, &f, 1);
        CHECK(brightness(120, H) > dark);
    }

    choices(r, o, f, of, g);

    /* frames without the scene are drawn as ever */
    f.outdoor = NULL;
    f.light.no_sky = 1;
    f.light.tonemap = SU_TONEMAP_CLAMP;
    f.light.clear_color[1] = 1.0f;
    shoot(r, &f, 2);
    CHECK(at(100, 100)[0] == 0u && at(100, 100)[1] == 255u && at(100, 100)[2] == 0u);
    if (su_outdoor_stats(o, &st) == SU_OK) {
        printf("%s: prepare %.2f shadow %.2f solid %.2f contact %.2f sea %.2f finish %.2f ms\n", flags != 0u ? "low" : "full",
               st.gpu_prepare_ms, st.gpu_shadow_ms, st.gpu_solid_ms, st.gpu_contact_ms, st.gpu_sea_ms, st.gpu_finish_ms);
    }
    su_outdoor_destroy(o);
}

int main(int argc, char **argv) {
    const float red[3] = {0.8f, 0.02f, 0.02f}, blue[3] = {0.02f, 0.03f, 0.8f};
    SuRenderDesc rd;
    SuRenderer *r = NULL;
    SuRenderStats rs;
    SuAssetWriter *w = NULL;
    SuAssetPak *pak = NULL;
    uint8_t *bytes = NULL;
    size_t len = 0;
    char message[256];
    uint32_t x, z;
    CHECK(su_asset_writer_create(&w) == SU_OK);
    flat_texture(w, su_asset_id("sand"), SU_TEX_RGBA8_SRGB, 200, 170, 110, 128);
    flat_texture(w, su_asset_id("rock"), SU_TEX_RGBA8_SRGB, 20, 200, 30, 128);
    flat_texture(w, su_asset_id("detail"), SU_TEX_RGBA8_UNORM, 128, 128, 230, 255);
    box(w, "red", red);
    box(w, "blue", blue);
    CHECK(su_asset_writer_finish(w, &bytes, &len) == SU_OK);
    su_asset_writer_destroy(w);
    CHECK(su_asset_pak_open(bytes, len, 0, &pak, message) == SU_OK);
    free(bytes);
    for (z = 0; z < POINTS; z++) {
        for (x = 0; x < POINTS; x++) {
            uint32_t i = z * POINTS + x;
            float px = (float)x * 2.0f - 64.0f;
            height[i] = px > 4.0f ? 3.0f : (px + 18.0f) * 0.136f;
            if (height[i] > 3.0f) height[i] = 3.0f;
            if (px > 40.0f) height[i] += px < 58.0f ? (px - 40.0f) * 1.6f : 28.8f; /* a cliff */
            shore[i] = px + 18.0f;
            shares[i * 4u] = 255;
            shade[i * 4u] = 255;
        }
    }
    memset(&rd, 0, sizeof rd);
    rd.struct_size = sizeof rd;
    rd.width = W;
    rd.height = H;
    rd.device_index = -1;
    rd.flags = SU_RENDER_FLAG_VALIDATION;
    if (su_render_create(&rd, &r, message) != SU_OK) {
        printf("skipped: %s\n", message);
        return 77;
    }
    run(r, pak, 0, argc > 1 ? argv[1] : NULL);
    run(r, pak, SU_OUTDOOR_LOW, NULL);
    CHECK(su_render_stats(r, &rs) == SU_OK);
    printf("validation layer %s, errors %u, warnings %u\n", rs.validation_enabled ? "on" : "absent", (unsigned)rs.validation_errors,
           (unsigned)rs.validation_warnings);
    CHECK(getenv("SUTEKH_REQUIRE_VALIDATION") == NULL || rs.validation_enabled != 0u); /* CI: the layer must be on */
    CHECK(rs.validation_errors == 0u && rs.validation_warnings == 0u);
    su_render_destroy(r);
    su_asset_pak_close(pak);
    if (failures != 0) {
        fprintf(stderr, "%d checks failed\n", failures);
        return 1;
    }
    puts("outdoor scene: all checks passed");
    return 0;
}
