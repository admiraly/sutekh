/* glTF importer and cook step (su_asset_cook_gltf) on files this test writes itself: .gltf with external .bin and
 * PNG, .glb with an embedded buffer and a PNG in a buffer view, data-URI buffers, KTX2 (RGBA8, BC1 with mips, and a
 * supercompressed one that must be refused), node hierarchies, LOD-suffixed names, a mirrored node, flat-normal
 * generation, strips and fans, tangent generation, sRGB-correct mips, stable ids, determinism, malformed inputs, and
 * the background loader with the importer installed. No downloaded or third-party model is used.
 *
 * Usage: test_asset_gltf WORKDIR   (created if missing; files are written there) */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#if defined(_WIN32) && !defined(_CRT_SECURE_NO_WARNINGS)
#define _CRT_SECURE_NO_WARNINGS
#endif
#include <float.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if defined(_WIN32)
#include <direct.h>
#define MKDIR(p) _mkdir(p)
#else
#include <sys/stat.h>
#define MKDIR(p) mkdir(p, 0755)
#endif

#include "sutekh/anim.h"
#include "sutekh/asset.h"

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

static char g_dir[512];

static const char *path_of(const char *name) {
    static char buf[4][1024];
    static int k = 0;
    k = (k + 1) & 3;
    snprintf(buf[k], sizeof buf[k], "%s/%s", g_dir, name);
    return buf[k];
}

static void write_file(const char *name, const void *b, size_t n) {
    FILE *f = fopen(path_of(name), "wb");
    CHECK(f != NULL);
    if (f != NULL) {
        CHECK(fwrite(b, 1, n, f) == n);
        fclose(f);
    }
}

/* ---------- PNG (stored deflate) ---------- */

static uint32_t crc_table[256];

static void crc_init(void) {
    uint32_t n;
    for (n = 0; n < 256u; n++) {
        uint32_t c = n;
        int k;
        for (k = 0; k < 8; k++) {
            c = (c & 1u) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        }
        crc_table[n] = c;
    }
}

static uint32_t crc32_of(const uint8_t *b, size_t n) {
    uint32_t c = 0xFFFFFFFFu;
    size_t i;
    for (i = 0; i < n; i++) {
        c = crc_table[(c ^ b[i]) & 0xFFu] ^ (c >> 8);
    }
    return c ^ 0xFFFFFFFFu;
}

static void be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static size_t png_chunk(uint8_t *out, const char *type, const uint8_t *data, uint32_t len) {
    be32(out, len);
    memcpy(out + 4, type, 4);
    if (len > 0u) {
        memcpy(out + 8, data, len);
    }
    be32(out + 8 + len, crc32_of(out + 4, len + 4u));
    return 12u + len;
}

/* RGBA8 image -> PNG bytes (malloc'd). */
static uint8_t *make_png(const uint8_t *rgba, uint32_t w, uint32_t h, size_t *len) {
    size_t raw_len = (size_t)h * (1u + w * 4u);
    size_t z_len = 2u + 5u * (raw_len / 65535u + 1u) + raw_len + 4u;
    uint8_t *raw = malloc(raw_len);
    uint8_t *z = malloc(z_len);
    uint8_t *out = malloc(z_len + 128u);
    uint8_t ihdr[13];
    size_t o = 0;
    size_t zo = 0;
    size_t i;
    uint32_t a = 1;
    uint32_t b = 0;
    uint32_t y;
    static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    for (y = 0; y < h; y++) {
        raw[(size_t)y * (1u + w * 4u)] = 0;
        memcpy(raw + (size_t)y * (1u + w * 4u) + 1u, rgba + (size_t)y * w * 4u, (size_t)w * 4u);
    }
    z[zo++] = 0x78;
    z[zo++] = 0x01;
    for (i = 0; i < raw_len || i == 0u; i += 65535u) {
        size_t n = raw_len - i < 65535u ? raw_len - i : 65535u;
        z[zo++] = (uint8_t)(i + n >= raw_len ? 1u : 0u);
        z[zo++] = (uint8_t)n;
        z[zo++] = (uint8_t)(n >> 8);
        z[zo++] = (uint8_t)~n;
        z[zo++] = (uint8_t)(~n >> 8);
        memcpy(z + zo, raw + i, n);
        zo += n;
        if (raw_len == 0u) {
            break;
        }
    }
    for (i = 0; i < raw_len; i++) {
        a = (a + raw[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    be32(z + zo, (b << 16) | a);
    zo += 4u;
    memcpy(out, sig, 8);
    o = 8;
    be32(ihdr, w);
    be32(ihdr + 4, h);
    ihdr[8] = 8;
    ihdr[9] = 6;
    ihdr[10] = ihdr[11] = ihdr[12] = 0;
    o += png_chunk(out + o, "IHDR", ihdr, 13);
    o += png_chunk(out + o, "IDAT", z, (uint32_t)zo);
    o += png_chunk(out + o, "IEND", NULL, 0);
    free(raw);
    free(z);
    *len = o;
    return out;
}

/* ---------- KTX2 ---------- */

static void le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void le64(uint8_t *p, uint64_t v) {
    le32(p, (uint32_t)v);
    le32(p + 4, (uint32_t)(v >> 32));
}

/* A minimal KTX2: header, level index, then the levels (smallest last); no DFD/KVD (offsets 0). */
static uint8_t *make_ktx2(uint32_t vkformat, uint32_t w, uint32_t h, uint32_t levels, const uint8_t *const *data,
                          const size_t *sizes, uint32_t scheme, size_t *len) {
    static const uint8_t id[12] = {0xAB, 'K', 'T', 'X', ' ', '2', '0', 0xBB, '\r', '\n', 0x1A, '\n'};
    size_t total = 80u + 24u * levels;
    size_t at;
    uint32_t i;
    uint8_t *b;
    for (i = 0; i < levels; i++) {
        total += sizes[i] + 8u;
    }
    b = calloc(1, total);
    memcpy(b, id, 12);
    le32(b + 12, vkformat);
    le32(b + 16, 1);
    le32(b + 20, w);
    le32(b + 24, h);
    le32(b + 28, 0);
    le32(b + 32, 0);
    le32(b + 36, 1);
    le32(b + 40, levels);
    le32(b + 44, scheme);
    at = 80u + 24u * levels;
    for (i = 0; i < levels; i++) {
        at = (at + 7u) & ~(size_t)7u;
        le64(b + 80 + 24 * i, at);
        le64(b + 80 + 24 * i + 8, sizes[i]);
        le64(b + 80 + 24 * i + 16, sizes[i]);
        memcpy(b + at, data[i], sizes[i]);
        at += sizes[i];
    }
    *len = at;
    return b;
}

/* ---------- glTF builder ---------- */

typedef struct G {
    uint8_t bin[1 << 16];
    size_t n;
    char views[16384];
    int nviews;
    char accs[16384];
    int naccs;
} G;

static void appendf(char *dst, size_t cap, const char *fmt, ...) {
    size_t l = strlen(dst);
    va_list ap;
    va_start(ap, fmt);
    (void)vsnprintf(dst + l, cap - l, fmt, ap);
    va_end(ap);
}

static int add_view(G *g, const void *data, size_t len) {
    g->n = (g->n + 3u) & ~(size_t)3u;
    memcpy(g->bin + g->n, data, len);
    appendf(g->views, sizeof g->views, "%s{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":%u}", g->nviews ? "," : "",
            (unsigned)g->n, (unsigned)len);
    g->n += len;
    return g->nviews++;
}

/* comp: 5126 float, 5123 u16, 5125 u32. */
static int add_acc(G *g, const void *data, size_t len, int comp, int count, const char *type, const char *extra) {
    int v = add_view(g, data, len);
    appendf(g->accs, sizeof g->accs, "%s{\"bufferView\":%d,\"componentType\":%d,\"count\":%d,\"type\":\"%s\"%s}",
            g->naccs ? "," : "", v, comp, count, type, extra != NULL ? extra : "");
    return g->naccs++;
}

static int pos_acc(G *g, const float *p, int count) {
    float lo[3] = {1e30f, 1e30f, 1e30f};
    float hi[3] = {-1e30f, -1e30f, -1e30f};
    char mm[256];
    int i;
    int k;
    for (i = 0; i < count; i++) {
        for (k = 0; k < 3; k++) {
            lo[k] = p[i * 3 + k] < lo[k] ? p[i * 3 + k] : lo[k];
            hi[k] = p[i * 3 + k] > hi[k] ? p[i * 3 + k] : hi[k];
        }
    }
    snprintf(mm, sizeof mm, ",\"min\":[%g,%g,%g],\"max\":[%g,%g,%g]", lo[0], lo[1], lo[2], hi[0], hi[1], hi[2]);
    return add_acc(g, p, (size_t)count * 12u, 5126, count, "VEC3", mm);
}

static char *gltf_json(const G *g, const char *buffer_uri, const char *rest) {
    char *j = malloc(1 << 16);
    j[0] = '\0';
    appendf(j, 1 << 16, "{\"asset\":{\"version\":\"2.0\",\"generator\":\"sutekh test\"},\"buffers\":[{\"byteLength\":%u%s%s%s}],"
                        "\"bufferViews\":[%s],\"accessors\":[%s],%s}",
            (unsigned)g->n, buffer_uri ? ",\"uri\":\"" : "", buffer_uri ? buffer_uri : "", buffer_uri ? "\"" : "",
            g->views, g->accs, rest);
    return j;
}

static uint8_t *make_glb(const char *json, const uint8_t *bin, size_t bin_len, size_t *len) {
    size_t jl = strlen(json);
    size_t jp = (jl + 3u) & ~(size_t)3u;
    size_t bp = (bin_len + 3u) & ~(size_t)3u;
    size_t total = 12u + 8u + jp + 8u + bp;
    uint8_t *b = calloc(1, total);
    le32(b, 0x46546C67u);
    le32(b + 4, 2);
    le32(b + 8, (uint32_t)total);
    le32(b + 12, (uint32_t)jp);
    le32(b + 16, 0x4E4F534Au);
    memcpy(b + 20, json, jl);
    memset(b + 20 + jl, ' ', jp - jl);
    le32(b + 20 + jp, (uint32_t)bp);
    le32(b + 24 + jp, 0x004E4942u);
    memcpy(b + 28 + jp, bin, bin_len);
    *len = total;
    return b;
}

static char *base64(const uint8_t *b, size_t n) {
    static const char t[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    char *o = malloc(n / 3u * 4u + 8u);
    size_t i;
    size_t k = 0;
    for (i = 0; i + 2u < n; i += 3u) {
        uint32_t v = ((uint32_t)b[i] << 16) | ((uint32_t)b[i + 1] << 8) | b[i + 2];
        o[k++] = t[v >> 18];
        o[k++] = t[(v >> 12) & 63u];
        o[k++] = t[(v >> 6) & 63u];
        o[k++] = t[v & 63u];
    }
    if (n - i == 1u) {
        uint32_t v = (uint32_t)b[i] << 16;
        o[k++] = t[v >> 18];
        o[k++] = t[(v >> 12) & 63u];
        o[k++] = '=';
        o[k++] = '=';
    } else if (n - i == 2u) {
        uint32_t v = ((uint32_t)b[i] << 16) | ((uint32_t)b[i + 1] << 8);
        o[k++] = t[v >> 18];
        o[k++] = t[(v >> 12) & 63u];
        o[k++] = t[(v >> 6) & 63u];
        o[k++] = '=';
    }
    o[k] = '\0';
    return o;
}

/* ---------- helpers on the cooked pack ---------- */

static SuAssetPak *cook(const char *file, const char *name, SuAssetCookReport *rep, uint32_t *status, char *msg) {
    SuAssetCookOptions o;
    uint8_t *b = NULL;
    size_t len = 0;
    SuAssetPak *p = NULL;
    memset(&o, 0, sizeof o);
    o.struct_size = sizeof o;
    o.name = name;
    *status = su_asset_cook_gltf(path_of(file), &o, &b, &len, rep, msg);
    if (*status == SU_OK) {
        uint32_t st = su_asset_pak_open(b, len, 0, &p, msg);
        CHECK(st == SU_OK);
        if (st != SU_OK) {
            fprintf(stderr, "cooked pack does not open: %s\n", msg);
        }
    }
    free(b);
    return p;
}

static uint64_t idf(const char *fmt, const char *a) {
    char buf[512];
    snprintf(buf, sizeof buf, fmt, a);
    return su_asset_id(buf);
}

static float srgb_to_linear(float s) {
    return s <= 0.04045f ? s / 12.92f : powf((s + 0.055f) / 1.055f, 2.4f);
}

/* ---------- scene A: .gltf + .bin + PNG, hierarchy, materials, generated tangents, mips ---------- */

static const float QUAD_POS[12] = {-1, -1, 0, 1, -1, 0, 1, 1, 0, -1, 1, 0};
static const float QUAD_NRM[12] = {0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1};
static const float QUAD_UV[8] = {0, 1, 1, 1, 1, 0, 0, 0};
static const uint16_t QUAD_IDX[6] = {0, 1, 2, 0, 2, 3};

static void write_scene_a(float x0) {
    G *g = calloc(1, sizeof *g);
    uint8_t px[4 * 4 * 4];
    size_t png_len = 0;
    uint8_t *png;
    char rest[4096];
    char *json;
    float pos[12];
    int ap;
    int an;
    int au;
    int ai;
    int i;
    memcpy(pos, QUAD_POS, sizeof pos);
    pos[0] = x0;
    for (i = 0; i < 16; i++) {
        int checker = ((i % 4) + (i / 4)) & 1;
        px[i * 4] = checker ? 0 : 255;
        px[i * 4 + 1] = checker ? 255 : 0;
        px[i * 4 + 2] = 0;
        px[i * 4 + 3] = 255;
    }
    png = make_png(px, 4, 4, &png_len);
    write_file("checker.png", png, png_len);
    free(png);
    ap = pos_acc(g, pos, 4);
    an = add_acc(g, QUAD_NRM, sizeof QUAD_NRM, 5126, 4, "VEC3", NULL);
    au = add_acc(g, QUAD_UV, sizeof QUAD_UV, 5126, 4, "VEC2", NULL);
    ai = add_acc(g, QUAD_IDX, sizeof QUAD_IDX, 5123, 6, "SCALAR", NULL);
    snprintf(rest, sizeof rest,
             "\"extensionsUsed\":[\"KHR_materials_emissive_strength\"],"
             "\"meshes\":[{\"name\":\"panel\",\"primitives\":[{\"attributes\":{\"POSITION\":%d,\"NORMAL\":%d,\"TEXCOORD_0\":%d},"
             "\"indices\":%d,\"material\":0}]}],"
             "\"materials\":[{\"name\":\"hull\",\"pbrMetallicRoughness\":{\"baseColorFactor\":[1,0.5,0.25,1],"
             "\"baseColorTexture\":{\"index\":0},\"metallicFactor\":0.75,\"roughnessFactor\":0.375},"
             "\"emissiveFactor\":[1,0.5,0],\"extensions\":{\"KHR_materials_emissive_strength\":{\"emissiveStrength\":4}},"
             "\"alphaMode\":\"MASK\",\"alphaCutoff\":0.25,\"doubleSided\":true}],"
             "\"samplers\":[{\"wrapS\":33071,\"wrapT\":33648}],"
             "\"textures\":[{\"source\":0,\"sampler\":0}],"
             "\"images\":[{\"uri\":\"checker.png\"}],"
             "\"nodes\":[{\"name\":\"root\",\"translation\":[5,0,0],\"scale\":[2,2,2],\"children\":[1],\"mesh\":0},"
             "{\"name\":\"child\",\"translation\":[0,1,0],\"mesh\":0}],"
             "\"scenes\":[{\"nodes\":[0]}],\"scene\":0",
             ap, an, au, ai);
    json = gltf_json(g, "scene_a.bin", rest);
    write_file("scene_a.bin", g->bin, g->n);
    write_file("scene_a.gltf", json, strlen(json));
    free(json);
    free(g);
}

/* ---------- scene P: SUTEKH_materials_layered_paint ---------- */

static void test_scene_paint(void) {
    G *g = calloc(1, sizeof *g);
    uint8_t px[4 * 4 * 4];
    size_t png_len = 0;
    uint8_t *png;
    char rest[6144];
    char *json;
    int ap;
    int an;
    int au;
    int ai;
    int i;
    SuAssetCookReport rep;
    uint32_t st;
    char msg[256];
    SuAssetPak *p;
    SuAssetMaterial m;
    SuAssetPaint pt;
    uint64_t mid = su_asset_id("p/mat/craft");
    for (i = 0; i < 16; i++) {
        px[i * 4] = (uint8_t)(i * 16);
        px[i * 4 + 1] = 128;
        px[i * 4 + 2] = 64;
        px[i * 4 + 3] = 255;
    }
    png = make_png(px, 4, 4, &png_len);
    write_file("paint_a.png", png, png_len);
    write_file("paint_n.png", png, png_len);
    write_file("paint_m.png", png, png_len);
    free(png);
    ap = pos_acc(g, QUAD_POS, 4);
    an = add_acc(g, QUAD_NRM, sizeof QUAD_NRM, 5126, 4, "VEC3", NULL);
    au = add_acc(g, QUAD_UV, sizeof QUAD_UV, 5126, 4, "VEC2", NULL);
    ai = add_acc(g, QUAD_IDX, sizeof QUAD_IDX, 5123, 6, "SCALAR", NULL);
    snprintf(rest, sizeof rest,
             "\"extensionsUsed\":[\"SUTEKH_materials_layered_paint\",\"KHR_materials_emissive_strength\"],"
             "\"meshes\":[{\"name\":\"hull\",\"primitives\":[{\"attributes\":{\"POSITION\":%d,\"NORMAL\":%d,\"TEXCOORD_0\":%d},"
             "\"indices\":%d,\"material\":0}]}],"
             "\"materials\":[{\"name\":\"craft\",\"pbrMetallicRoughness\":{\"baseColorFactor\":[0.5,0.5,0.5,1],"
             "\"baseColorTexture\":{\"index\":0},\"metallicFactor\":0.9,\"roughnessFactor\":0.7},"
             "\"normalTexture\":{\"index\":1,\"scale\":0.5},\"emissiveFactor\":[1,0.5,0.25],"
             "\"extensions\":{\"KHR_materials_emissive_strength\":{\"emissiveStrength\":3},"
             "\"SUTEKH_materials_layered_paint\":{\"maskTexture\":{\"index\":2},\"roughnessTexture\":{\"index\":2,\"texCoord\":1},"
             "\"channels\":{\"roughness\":1,\"metal\":2,\"specular\":3,\"dirt\":0,\"ao\":-1,\"glow\":3},\"glowMaskTexture\":{\"index\":2},\"specular\":0.25,"
             "\"dirt\":{\"amount\":0.4,\"darken\":0.7,\"roughen\":0.2},"
             "\"layers\":[{\"color\":[1,0,0],\"roughness\":0.3,\"metallic\":1,\"opacity\":0.8,\"blend\":\"tint\"},"
             "{\"color\":[0.5,0.5,1],\"blend\":\"multiply\",\"glowColor\":[0,1,0],\"glowStrength\":4,\"metallic\":0.5,\"roughness\":0.9}],"
             "\"order\":[1,0]}}}],"
             "\"textures\":[{\"source\":0},{\"source\":1},{\"source\":2}],"
             "\"images\":[{\"uri\":\"paint_a.png\"},{\"uri\":\"paint_n.png\"},{\"uri\":\"paint_m.png\"}],"
             "\"nodes\":[{\"name\":\"root\",\"mesh\":0}],\"scenes\":[{\"nodes\":[0]}],\"scene\":0",
             ap, an, au, ai);
    json = gltf_json(g, "scene_p.bin", rest);
    write_file("scene_p.bin", g->bin, g->n);
    write_file("scene_p.gltf", json, strlen(json));
    free(json);
    free(g);
    p = cook("scene_p.gltf", "p", &rep, &st, msg);
    CHECK(st == SU_OK && p != NULL);
    if (p == NULL) {
        fprintf(stderr, "scene paint: %s\n", msg);
        return;
    }
    CHECK(rep.materials == 1u && rep.warnings == 0u);
    CHECK(su_asset_pak_material(p, mid, &m) == SU_OK && su_asset_pak_paint(p, mid, &pt) == SU_OK);
    CHECK(m.base_color[0] == 0.5f && m.metallic == 0.9f && m.roughness == 0.7f && m.normal_scale == 0.5f &&
          m.emissive[1] == 0.5f && m.emissive_strength == 3.0f);
    CHECK(m.texture[0] == 0u && m.texture[SU_ASSET_SLOT_NORMAL] == 0u); /* the paint slots hold the textures */
    CHECK(pt.texture[SU_PAINT_SLOT_ALBEDO] == su_asset_id("p/tex/paint_a.png.srgb"));
    CHECK(pt.texture[SU_PAINT_SLOT_NORMAL] == su_asset_id("p/tex/paint_n.png.normal"));
    CHECK(pt.texture[SU_PAINT_SLOT_MASK] == su_asset_id("p/tex/paint_m.png.linear"));
    CHECK(pt.texture[SU_PAINT_SLOT_ROUGHNESS] == su_asset_id("p/tex/paint_m.png.linear"));
    CHECK((pt.tex_info[SU_PAINT_SLOT_ROUGHNESS] & 0xFFu) == 1u && (pt.tex_info[SU_PAINT_SLOT_MASK] & 0xFFu) == 0u);
    CHECK(pt.texture[SU_PAINT_SLOT_GLOW] == su_asset_id("p/tex/paint_m.png.linear") && pt.channel[SU_PAINT_CH_GLOW] == 3);
    CHECK(pt.texture[SU_PAINT_SLOT_AO] == 0u && pt.texture[SU_PAINT_SLOT_DIRT] == 0u);
    CHECK(pt.channel[SU_PAINT_CH_ROUGHNESS] == 1 && pt.channel[SU_PAINT_CH_METAL] == 2 &&
          pt.channel[SU_PAINT_CH_SPECULAR] == 3 && pt.channel[SU_PAINT_CH_DIRT] == 0 &&
          pt.channel[SU_PAINT_CH_AO] == SU_PAINT_CH_NONE);
    CHECK(pt.specular == 0.25f && pt.dirt_amount == 0.4f && pt.dirt_darken == 0.7f && pt.dirt_roughen == 0.2f);
    CHECK(pt.layer_count == 2u && pt.layer_order[0] == 1 && pt.layer_order[1] == 0);
    CHECK(pt.layer[0].color[0] == 1.0f && pt.layer[0].roughness == 0.3f && pt.layer[0].metallic == 1.0f &&
          pt.layer[0].opacity == 0.8f && pt.layer[0].flags == SU_PAINT_LAYER_TINT);
    CHECK(pt.layer[1].flags == (SU_PAINT_LAYER_MULTIPLY | SU_PAINT_LAYER_GLOW_TINT) && pt.layer[1].glow_color[1] == 1.0f &&
          pt.layer[1].glow_strength == 4.0f && pt.layer[1].opacity == 1.0f);
    {
        SuAssetTextureView tv;
        CHECK(su_asset_pak_texture(p, pt.texture[SU_PAINT_SLOT_NORMAL], &tv) == SU_OK && (tv.header->format == SU_TEX_BC5_UNORM || tv.header->format == SU_TEX_RGBA8_UNORM)); /* linear, 2-channel capable */
        CHECK(su_asset_pak_texture(p, pt.texture[SU_PAINT_SLOT_ALBEDO], &tv) == SU_OK && tv.header->format != SU_TEX_RGBA8_UNORM);
    }
    su_asset_pak_close(p);
}
static void test_scene_a(void) {
    SuAssetCookReport rep;
    uint32_t st;
    char msg[256];
    SuAssetPak *p;
    SuAssetMeshView mv;
    SuAssetMaterial m;
    SuAssetTextureView tv;
    SuAssetModelView model;
    uint8_t *b1 = NULL;
    uint8_t *b2 = NULL;
    size_t l1 = 0;
    size_t l2 = 0;
    uint32_t i;
    write_scene_a(-1.0f);
    p = cook("scene_a.gltf", "a", &rep, &st, msg);
    CHECK(st == SU_OK && p != NULL);
    if (p == NULL) {
        fprintf(stderr, "scene a: %s\n", msg);
        return;
    }
    CHECK(rep.meshes == 1u && rep.materials == 1u && rep.textures == 1u && rep.model_nodes == 2u && rep.warnings == 0u);
    CHECK(su_asset_pak_mesh(p, su_asset_id("a/mesh/panel"), &mv) == SU_OK);
    CHECK(mv.header->vertex_count == 4u && mv.header->index_count == 6u && mv.header->submesh_count == 1u);
    CHECK(mv.submeshes[0].material == su_asset_id("a/mat/hull"));
    /* generated tangents: u grows along +x, v grows along -y (glTF UV origin top-left): tangent +x, sign +1 */
    for (i = 0; i < 4u; i++) {
        const SuAssetVertex *v = &mv.vertices[i];
        CHECK(fabsf(v->tangent[0] - 1.0f) < 1e-5f && fabsf(v->tangent[1]) < 1e-5f && fabsf(v->tangent[2]) < 1e-5f);
        CHECK(v->tangent[3] == 1.0f || v->tangent[3] == -1.0f);
    }
    /* bitangent = cross(n, t) * w = (0,1,0) * w must point along dP/dv = -y -> w = -1 */
    CHECK(mv.vertices[0].tangent[3] == -1.0f);
    CHECK(su_asset_pak_material(p, su_asset_id("a/mat/hull"), &m) == SU_OK);
    CHECK(m.base_color[1] == 0.5f && m.metallic == 0.75f && m.roughness == 0.375f && m.emissive[1] == 0.5f &&
          m.emissive_strength == 4.0f && m.alpha_mode == SU_ASSET_ALPHA_MASK && m.alpha_cutoff == 0.25f &&
          m.double_sided == 1u);
    CHECK(m.texture[SU_ASSET_SLOT_BASE_COLOR] == su_asset_id("a/tex/checker.png.srgb"));
    CHECK(m.tex_info[SU_ASSET_SLOT_BASE_COLOR] == SU_ASSET_TEX_INFO(0, SU_ASSET_WRAP_CLAMP, SU_ASSET_WRAP_MIRROR));
    CHECK(su_asset_pak_texture(p, m.texture[0], &tv) == SU_OK);
    CHECK(tv.header->width == 4u && tv.header->height == 4u && tv.header->mip_count == 3u &&
          tv.header->format == SU_TEX_RGBA8_SRGB);
    CHECK(tv.mip_data[0][0] == 255u && tv.mip_data[0][1] == 0u && tv.mip_data[0][5] == 255u);
    {
        /* 2x2 average of red and green in linear light is (0.5, 0.5, 0): sRGB 188 each, not 128 */
        const uint8_t *q = tv.mip_data[1];
        CHECK(q[0] == 188u && q[1] == 188u && q[2] == 0u && q[3] == 255u);
        CHECK(fabsf(srgb_to_linear((float)q[0] / 255.0f) - 0.5f) < 0.01f);
        CHECK(tv.mip_data[2][0] == 188u);
    }
    CHECK(su_asset_pak_model(p, su_asset_id("a/model"), &model) == SU_OK);
    CHECK(model.header->node_count == 2u);
    if (model.header->node_count == 2u) {
        /* root: translation 5, scale 2; child: translation (0,1,0) inside the root -> world (5,2,0), scale 2 */
        CHECK(model.nodes[0].transform[0] == 2.0f && model.nodes[0].transform[12] == 5.0f);
        CHECK(model.nodes[1].transform[12] == 5.0f && model.nodes[1].transform[13] == 2.0f &&
              model.nodes[1].transform[5] == 2.0f);
        CHECK(model.nodes[0].lod_count == 1u && model.nodes[0].lod_mesh[0] == mv.id);
        CHECK(model.nodes[1].name_hash == (uint32_t)su_asset_id("child"));
    }
    su_asset_pak_close(p);

    /* determinism and stable ids */
    {
        SuAssetCookOptions o;
        memset(&o, 0, sizeof o);
        o.struct_size = sizeof o;
        o.name = "a";
        CHECK(su_asset_cook_gltf(path_of("scene_a.gltf"), &o, &b1, &l1, NULL, msg) == SU_OK);
        CHECK(su_asset_cook_gltf(path_of("scene_a.gltf"), &o, &b2, &l2, NULL, msg) == SU_OK);
        CHECK(l1 == l2 && b1 != NULL && b2 != NULL && memcmp(b1, b2, l1) == 0);
        free(b2);
        b2 = NULL;
        write_scene_a(-1.5f); /* move one vertex: same ids, different mesh hash */
        CHECK(su_asset_cook_gltf(path_of("scene_a.gltf"), &o, &b2, &l2, NULL, msg) == SU_OK);
        if (b1 != NULL && b2 != NULL) {
            SuAssetPak *p1 = NULL;
            SuAssetPak *p2 = NULL;
            uint32_t k1 = 0;
            uint32_t k2 = 0;
            SuAssetEntry e1;
            SuAssetEntry e2;
            CHECK(su_asset_pak_open(b1, l1, 0, &p1, msg) == SU_OK && su_asset_pak_open(b2, l2, 0, &p2, msg) == SU_OK);
            CHECK(su_asset_pak_find(p1, su_asset_id("a/mesh/panel"), SU_ASSET_MESH, &k1) == SU_OK &&
                  su_asset_pak_find(p2, su_asset_id("a/mesh/panel"), SU_ASSET_MESH, &k2) == SU_OK);
            (void)su_asset_pak_entry(p1, k1, &e1);
            (void)su_asset_pak_entry(p2, k2, &e2);
            CHECK(memcmp(e1.sha256, e2.sha256, 32) != 0);
            CHECK(su_asset_pak_find(p2, su_asset_id("a/mat/hull"), SU_ASSET_MATERIAL, &k2) == SU_OK);
            su_asset_pak_close(p1);
            su_asset_pak_close(p2);
        }
        free(b1);
        free(b2);
    }
}

/* ---------- scene B: GLB, embedded PNG normal map, no normals (flat), strip, fan ---------- */

static void test_scene_b(void) {
    G *g = calloc(1, sizeof *g);
    static const float tri[9] = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    static const float strip[12] = {0, 0, 0, 1, 0, 0, 0, 1, 0, 1, 1, 0};
    static const float fan[15] = {0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, -1, 1, 0};
    uint8_t px[2 * 2 * 4];
    size_t png_len = 0;
    uint8_t *png;
    int img_view;
    char rest[4096];
    char *json;
    uint8_t *glb;
    size_t glb_len = 0;
    SuAssetCookReport rep;
    uint32_t st;
    char msg[256];
    SuAssetPak *p;
    SuAssetMeshView mv;
    SuAssetMaterial m;
    SuAssetTextureView tv;
    int a0;
    int a1;
    int a2;
    uint32_t i;
    /* a normal map: tilted normals that average to +z */
    px[0] = 200; px[1] = 128; px[2] = 200; px[3] = 255;
    px[4] = 56; px[5] = 128; px[6] = 200; px[7] = 255;
    px[8] = 128; px[9] = 200; px[10] = 200; px[11] = 255;
    px[12] = 128; px[13] = 56; px[14] = 200; px[15] = 255;
    png = make_png(px, 2, 2, &png_len);
    a0 = pos_acc(g, tri, 3);
    a1 = pos_acc(g, strip, 4);
    a2 = pos_acc(g, fan, 5);
    img_view = add_view(g, png, png_len);
    free(png);
    snprintf(rest, sizeof rest,
             "\"meshes\":[{\"name\":\"bits\",\"primitives\":[{\"attributes\":{\"POSITION\":%d},\"material\":0},"
             "{\"attributes\":{\"POSITION\":%d},\"mode\":5},{\"attributes\":{\"POSITION\":%d},\"mode\":6},"
             "{\"attributes\":{\"POSITION\":%d},\"mode\":1}]}],"
             "\"materials\":[{\"normalTexture\":{\"index\":0,\"scale\":0.5}}],"
             "\"textures\":[{\"source\":0}],\"images\":[{\"bufferView\":%d,\"mimeType\":\"image/png\"}],"
             "\"nodes\":[{\"mesh\":0}],\"scenes\":[{\"nodes\":[0]}]",
             a0, a1, a2, a0, img_view);
    json = gltf_json(g, NULL, rest);
    glb = make_glb(json, g->bin, g->n, &glb_len);
    write_file("scene_b.glb", glb, glb_len);
    p = cook("scene_b.glb", "b", &rep, &st, msg);
    CHECK(st == SU_OK && p != NULL);
    if (p != NULL) {
        CHECK(rep.warnings == 1u && strstr(rep.first_warning, "lines") != NULL); /* the mode 1 primitive */
        CHECK(su_asset_pak_mesh(p, su_asset_id("b/mesh/bits"), &mv) == SU_OK);
        /* flat normals: 1 + 2 + 3 triangles, each unwelded into 3 vertices, all facing +z (counter-clockwise) */
        CHECK(mv.header->submesh_count == 3u && mv.header->index_count == 18u && mv.header->vertex_count == 18u);
        for (i = 0; i < mv.header->vertex_count; i++) {
            CHECK(fabsf(mv.vertices[i].normal[2] - 1.0f) < 1e-6f);
        }
        CHECK(mv.submeshes[1].material == 0u && mv.submeshes[0].material == su_asset_id("b/mat/#0"));
        CHECK(su_asset_pak_material(p, mv.submeshes[0].material, &m) == SU_OK);
        CHECK(m.normal_scale == 0.5f && m.texture[SU_ASSET_SLOT_NORMAL] == su_asset_id("b/tex/#0.normal"));
        CHECK(su_asset_pak_texture(p, m.texture[SU_ASSET_SLOT_NORMAL], &tv) == SU_OK);
        CHECK(tv.header->format == SU_TEX_RGBA8_UNORM && (tv.header->flags & SU_ASSET_TEX_FLAG_NORMAL_MAP) != 0u &&
              tv.header->mip_count == 2u);
        /* the 1x1 mip of four opposing tilts averages to (128, 128, 200), which is renormalized to +z (128, 128, 255) */
        CHECK(tv.mip_data[1][0] == 128u && tv.mip_data[1][1] == 128u && tv.mip_data[1][2] == 255u);
        su_asset_pak_close(p);
    }
    /* the same file cooked with SU_ASSET_COOK_BC: the normal map becomes BC5 (2 x 2 -> one block per level) */
    {
        SuAssetCookOptions o;
        uint8_t *b = NULL;
        size_t bl = 0;
        SuAssetPak *bp = NULL;
        memset(&o, 0, sizeof o);
        o.struct_size = sizeof o;
        o.name = "b";
        o.flags = SU_ASSET_COOK_BC;
        CHECK(su_asset_cook_gltf(path_of("scene_b.glb"), &o, &b, &bl, &rep, msg) == SU_OK);
        CHECK(b != NULL && su_asset_pak_open(b, bl, 0, &bp, msg) == SU_OK);
        if (bp != NULL) {
            CHECK(su_asset_pak_texture(bp, su_asset_id("b/tex/#0.normal"), &tv) == SU_OK);
            CHECK(tv.header->format == SU_TEX_BC5_UNORM && tv.header->mip_count == 2u && tv.mip_size[0] == 16u &&
                  (tv.header->flags & SU_ASSET_TEX_FLAG_NORMAL_MAP) != 0u);
            CHECK(rep.texture_bytes == 32u);
            su_asset_pak_close(bp);
        }
        free(b);
        /* and for phones: the same sizes, x and y in luminance and alpha */
        b = NULL;
        bp = NULL;
        o.flags = SU_ASSET_COOK_ASTC;
        CHECK(su_asset_cook_gltf(path_of("scene_b.glb"), &o, &b, &bl, &rep, msg) == SU_OK);
        CHECK(b != NULL && su_asset_pak_open(b, bl, 0, &bp, msg) == SU_OK);
        if (bp != NULL) {
            uint8_t flat[4] = {0};
            CHECK(su_asset_pak_texture(bp, su_asset_id("b/tex/#0.normal"), &tv) == SU_OK);
            CHECK(tv.header->format == SU_TEX_ASTC_4X4_NORMAL && tv.header->mip_count == 2u && rep.texture_bytes == 32u);
            CHECK(su_asset_texture_decode(tv.header->format, tv.mip_data[1], 1, 1, flat) == SU_OK);
            CHECK(flat[0] == 128u && flat[1] == 128u && flat[2] == 0u && flat[3] == 255u);
            su_asset_pak_close(bp);
        }
        free(b);
        o.flags = SU_ASSET_COOK_ASTC | SU_ASSET_COOK_ASTC_4X4;
        CHECK(su_asset_cook_gltf(path_of("scene_b.glb"), &o, &b, &bl, &rep, msg) == SU_E_INVALID_ARGUMENT);
    }
    /* truncated GLB */
    write_file("scene_b_cut.glb", glb, glb_len - 40u);
    p = cook("scene_b_cut.glb", "b", &rep, &st, msg);
    CHECK(st == SU_E_PARSE && p == NULL);
    free(glb);
    free(json);
    free(g);
}

/* ---------- scene C: LOD names, mirrored node, data-URI buffer ---------- */

static void test_scene_c(void) {
    G *g = calloc(1, sizeof *g);
    char *rest = malloc(1 << 15);
    char *json;
    char *uri;
    char *b64;
    int ap;
    int an;
    int ai;
    SuAssetCookReport rep;
    uint32_t st;
    char msg[256];
    SuAssetPak *p;
    SuAssetModelView model;
    SuAssetMeshView mv;
    SuAssetMeshView mm = {0};
    uint32_t i;
    ap = pos_acc(g, QUAD_POS, 4);
    an = add_acc(g, QUAD_NRM, sizeof QUAD_NRM, 5126, 4, "VEC3", NULL);
    ai = add_acc(g, QUAD_IDX, sizeof QUAD_IDX, 5123, 6, "SCALAR", NULL);
    snprintf(rest, 1 << 15,
             "\"meshes\":[{\"name\":\"hi\",\"primitives\":[{\"attributes\":{\"POSITION\":%d,\"NORMAL\":%d},\"indices\":%d}]},"
             "{\"name\":\"mid\",\"primitives\":[{\"attributes\":{\"POSITION\":%d,\"NORMAL\":%d},\"indices\":%d}]},"
             "{\"name\":\"lo\",\"primitives\":[{\"attributes\":{\"POSITION\":%d,\"NORMAL\":%d},\"indices\":%d}]}],"
             "\"nodes\":[{\"name\":\"Rock_LOD2\",\"mesh\":2},{\"name\":\"Rock_LOD0\",\"mesh\":0,\"translation\":[0,0,-50]},"
             "{\"name\":\"Rock_LOD1\",\"mesh\":1},{\"name\":\"Mirror\",\"mesh\":0,\"scale\":[-1,1,1]},"
             "{\"name\":\"Plain\",\"mesh\":1},{\"name\":\"Rock_LOD0\",\"mesh\":0,\"translation\":[9,0,0]}],"
             "\"scenes\":[{\"nodes\":[0,1,2,3,4,5]}]",
             ap, an, ai, ap, an, ai, ap, an, ai);
    b64 = base64(g->bin, g->n);
    uri = malloc(strlen(b64) + 64u);
    sprintf(uri, "data:application/octet-stream;base64,%s", b64);
    json = gltf_json(g, uri, rest);
    write_file("scene_c.gltf", json, strlen(json));
    p = cook("scene_c.gltf", "c", &rep, &st, msg);
    CHECK(st == SU_OK && p != NULL);
    if (p != NULL) {
        CHECK(su_asset_pak_model(p, su_asset_id("c/model"), &model) == SU_OK);
        /* Rock group (LOD 0, 1, 2), Mirror, Plain, the second Rock_LOD0 placement */
        CHECK(model.header->node_count == 4u && rep.lod_groups == 1u);
        if (model.header->node_count == 4u) {
            const SuAssetModelNode *rock = &model.nodes[0];
            CHECK(rock->lod_count == 3u && rock->lod_mesh[0] == su_asset_id("c/mesh/hi") &&
                  rock->lod_mesh[1] == su_asset_id("c/mesh/mid") && rock->lod_mesh[2] == su_asset_id("c/mesh/lo"));
            CHECK(rock->transform[14] == -50.0f); /* the group takes LOD 0's placement */
            CHECK(rock->lod_screen[0] == 1.0f && rock->lod_screen[1] == 0.25f && rock->lod_screen[2] == 0.08f);
            CHECK(rock->name_hash == (uint32_t)su_asset_id("Rock"));
            CHECK(model.nodes[1].lod_mesh[0] == su_asset_id("c/mesh/hi#mirrored") && model.nodes[1].transform[0] == -1.0f);
            CHECK(model.nodes[2].lod_count == 1u && model.nodes[2].lod_mesh[0] == su_asset_id("c/mesh/mid"));
            CHECK(model.nodes[3].lod_count == 1u && model.nodes[3].transform[12] == 9.0f);
        }
        CHECK(su_asset_pak_mesh(p, su_asset_id("c/mesh/hi"), &mv) == SU_OK &&
              su_asset_pak_mesh(p, su_asset_id("c/mesh/hi#mirrored"), &mm) == SU_OK);
        for (i = 0; i < 6u; i += 3u) {
            CHECK(mm.indices[i] == mv.indices[i] && mm.indices[i + 1u] == mv.indices[i + 2u] &&
                  mm.indices[i + 2u] == mv.indices[i + 1u]);
        }
        CHECK(mm.vertices[0].tangent[3] == -mv.vertices[0].tangent[3]);
        su_asset_pak_close(p);
    }
    free(json);
    free(uri);
    free(b64);
    free(rest);
    free(g);
}

/* ---------- scene D: KTX2 textures ---------- */

static void test_scene_d(void) {
    G *g = calloc(1, sizeof *g);
    uint8_t rgba[4 * 2 * 4];
    uint8_t bc0[2 * 1 * 8];
    uint8_t bc1[8];
    const uint8_t *lv[2];
    size_t sz[2];
    size_t len = 0;
    uint8_t *k;
    char rest[4096];
    char *json;
    int ap;
    int au;
    int ai;
    SuAssetCookReport rep;
    uint32_t st;
    char msg[256];
    SuAssetPak *p;
    SuAssetMaterial m;
    SuAssetTextureView tv;
    int i;
    for (i = 0; i < (int)sizeof rgba; i++) {
        rgba[i] = (uint8_t)(i * 9);
    }
    for (i = 0; i < (int)sizeof bc0; i++) {
        bc0[i] = (uint8_t)(0xA0 + i);
    }
    memset(bc1, 0x5C, sizeof bc1);
    lv[0] = rgba;
    sz[0] = sizeof rgba;
    k = make_ktx2(43, 4, 2, 1, lv, sz, 0, &len); /* R8G8B8A8_SRGB, one level: mips generated */
    write_file("base.ktx2", k, len);
    free(k);
    lv[0] = bc0;
    lv[1] = bc1;
    sz[0] = sizeof bc0;
    sz[1] = sizeof bc1;
    k = make_ktx2(134, 8, 4, 2, lv, sz, 0, &len); /* BC1_RGBA_SRGB 8x4 with 2 levels, kept as stored */
    write_file("glow.ktx2", k, len);
    free(k);
    k = make_ktx2(134, 8, 4, 2, lv, sz, 1, &len); /* Basis-supercompressed: refused */
    write_file("basis.ktx2", k, len);
    free(k);
    ap = pos_acc(g, QUAD_POS, 4);
    au = add_acc(g, QUAD_UV, sizeof QUAD_UV, 5126, 4, "VEC2", NULL);
    ai = add_acc(g, QUAD_IDX, sizeof QUAD_IDX, 5123, 6, "SCALAR", NULL);
    snprintf(rest, sizeof rest,
             "\"extensionsUsed\":[\"KHR_texture_basisu\"],"
             "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":%d,\"TEXCOORD_0\":%d},\"indices\":%d,\"material\":0}]}],"
             "\"materials\":[{\"pbrMetallicRoughness\":{\"baseColorTexture\":{\"index\":0},"
             "\"metallicRoughnessTexture\":{\"index\":2}},\"emissiveTexture\":{\"index\":1},\"emissiveFactor\":[1,1,1]}],"
             "\"textures\":[{\"source\":0},{\"extensions\":{\"KHR_texture_basisu\":{\"source\":1}}},{\"source\":2}],"
             "\"images\":[{\"uri\":\"base.ktx2\",\"mimeType\":\"image/ktx2\"},{\"uri\":\"glow.ktx2\",\"mimeType\":\"image/ktx2\"},"
             "{\"uri\":\"basis.ktx2\",\"mimeType\":\"image/ktx2\"}],"
             "\"nodes\":[{\"mesh\":0}],\"scenes\":[{\"nodes\":[0]}]",
             ap, au, ai);
    json = gltf_json(g, "scene_d.bin", rest);
    write_file("scene_d.bin", g->bin, g->n);
    write_file("scene_d.gltf", json, strlen(json));
    p = cook("scene_d.gltf", "d", &rep, &st, msg);
    CHECK(st == SU_OK && p != NULL);
    if (p != NULL) {
        CHECK(su_asset_pak_material(p, su_asset_id("d/mat/#0"), &m) == SU_OK);
        CHECK(su_asset_pak_texture(p, m.texture[SU_ASSET_SLOT_BASE_COLOR], &tv) == SU_OK);
        CHECK(tv.header->format == SU_TEX_RGBA8_SRGB && tv.header->width == 4u && tv.header->mip_count == 3u);
        CHECK(memcmp(tv.mip_data[0], rgba, sizeof rgba) == 0);
        CHECK(su_asset_pak_texture(p, m.texture[SU_ASSET_SLOT_EMISSIVE], &tv) == SU_OK);
        CHECK(tv.header->format == SU_TEX_BC1_SRGB && tv.header->mip_count == 2u && tv.mip_size[0] == 16u &&
              memcmp(tv.mip_data[1], bc1, 8) == 0);
        /* the supercompressed file: a warning, and the slot stays empty */
        CHECK(m.texture[SU_ASSET_SLOT_METAL_ROUGH] == 0u);
        CHECK(rep.warnings >= 1u && strstr(rep.first_warning, "supercompressed") != NULL);
        su_asset_pak_close(p);
    }
    free(json);
    free(g);
}

/* ---------- malformed inputs ---------- */

static void test_errors(void) {
    G *g = calloc(1, sizeof *g);
    static const uint16_t bad_idx[3] = {0, 1, 9};
    char rest[2048];
    char *json;
    SuAssetCookReport rep;
    uint32_t st;
    char msg[256];
    SuAssetPak *p;
    int ap;
    int ai;
    ap = pos_acc(g, QUAD_POS, 4);
    ai = add_acc(g, bad_idx, sizeof bad_idx, 5123, 3, "SCALAR", NULL);
    snprintf(rest, sizeof rest,
             "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":%d},\"indices\":%d,\"material\":0}]}],"
             "\"materials\":[{\"pbrMetallicRoughness\":{\"baseColorTexture\":{\"index\":0}}}],"
             "\"textures\":[{\"source\":0}],\"images\":[{\"uri\":\"../outside.png\"}],"
             "\"nodes\":[{\"mesh\":0}],\"scenes\":[{\"nodes\":[0]}]",
             ap, ai);
    json = gltf_json(g, "err.bin", rest);
    write_file("err.bin", g->bin, g->n);
    write_file("err_index.gltf", json, strlen(json));
    free(json);
    p = cook("err_index.gltf", "e", &rep, &st, msg);
    CHECK(st == SU_E_PARSE && p == NULL && strstr(msg, "out of range") != NULL); /* cgltf_validate bounds indices */
    /* an accessor past the end of its buffer view */
    write_file("err_short.bin", g->bin, 8);
    {
        char *j2 = gltf_json(g, "err_short.bin", rest);
        char *at = strstr(j2, "\"byteLength\":");
        if (at != NULL) {
            memcpy(at, "\"byteLength\":8 ", 15); /* buffer claims 8 bytes; views reach further */
            {
                char *q = at + 15;
                while (*q >= '0' && *q <= '9') {
                    *q++ = ' ';
                }
            }
        }
        write_file("err_short.gltf", j2, strlen(j2));
        free(j2);
    }
    p = cook("err_short.gltf", "e", &rep, &st, msg);
    CHECK(st != SU_OK && p == NULL);
    p = cook("does_not_exist.gltf", "e", &rep, &st, msg);
    CHECK(st == SU_E_IO && p == NULL);
    write_file("garbage.gltf", "{\"asset\":", 9);
    p = cook("garbage.gltf", "e", &rep, &st, msg);
    CHECK(st == SU_E_PARSE && p == NULL);
    /* a path escaping the source directory is not read: the cook succeeds with a warning and an empty slot */
    {
        G *g2 = calloc(1, sizeof *g2);
        char *j;
        int a2 = pos_acc(g2, QUAD_POS, 4);
        int i2 = add_acc(g2, QUAD_IDX, sizeof QUAD_IDX, 5123, 6, "SCALAR", NULL);
        snprintf(rest, sizeof rest,
                 "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":%d},\"indices\":%d,\"material\":0}]}],"
                 "\"materials\":[{\"pbrMetallicRoughness\":{\"baseColorTexture\":{\"index\":0}}}],"
                 "\"textures\":[{\"source\":0}],\"images\":[{\"uri\":\"../outside.png\"}],"
                 "\"nodes\":[{\"mesh\":0}],\"scenes\":[{\"nodes\":[0]}]",
                 a2, i2);
        j = gltf_json(g2, "esc.bin", rest);
        write_file("esc.bin", g2->bin, g2->n);
        write_file("esc.gltf", j, strlen(j));
        free(j);
        free(g2);
        p = cook("esc.gltf", "e", &rep, &st, msg);
        CHECK(st == SU_OK && p != NULL && rep.warnings == 1u && rep.textures == 0u);
        if (p != NULL) {
            SuAssetMaterial m;
            CHECK(su_asset_pak_material(p, su_asset_id("e/mat/#0"), &m) == SU_OK && m.texture[0] == 0u);
            su_asset_pak_close(p);
        }
    }
    free(g);
}

static double wall_s(void) {
    struct timespec ts;
    (void)timespec_get(&ts, TIME_UTC);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void test_loader(void) {
    SuAssetLoader *l = NULL;
    int got = 0;
    double t0 = wall_s();
    CHECK(su_asset_loader_create(su_asset_cook_gltf, &l) == SU_OK);
    CHECK(su_asset_loader_request(l, path_of("scene_b.glb"), 7) == SU_OK);
    while (!got && wall_s() - t0 < 20.0) {
        SuAssetLoadResult r;
        if (su_asset_loader_poll(l, &r)) {
            got = 1;
            CHECK(r.user == 7u && r.status == SU_OK && r.pak != NULL);
            if (r.pak != NULL) {
                SuAssetMeshView mv;
                /* default name: the file name without its extension */
                CHECK(su_asset_pak_mesh(r.pak, idf("%s/mesh/bits", "scene_b"), &mv) == SU_OK);
                su_asset_pak_close(r.pak);
            }
        }
    }
    CHECK(got);
    su_asset_loader_destroy(l);
}

static void test_scene_color(void) {
    static const float col3[12] = {1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.5f, 0.5f, 0.0f};
    static const uint8_t col4_u8[16] = {255, 0, 0, 128, 0, 255, 0, 255, 0, 0, 255, 64, 255, 255, 0, 255};
    static const float col4_f[16] = {0.2f, 0.4f, 0.6f, 0.8f, 0.1f, 0.2f, 0.3f, 0.4f,
                                     0.9f, 0.8f, 0.7f, 0.6f, 0.5f, 0.5f, 0.5f, 1.0f};
    G *g = calloc(1, sizeof *g);
    char rest[4096];
    char *json;
    int ap, an, ai, ac3, ac4u, ac4f;
    SuAssetCookReport rep;
    uint32_t st;
    char msg[256];
    SuAssetPak *p;
    SuAssetMeshView mv;
    const SuAssetVertexColor *vc = NULL;
    uint32_t i;

    ap = pos_acc(g, QUAD_POS, 4);
    an = add_acc(g, QUAD_NRM, sizeof QUAD_NRM, 5126, 4, "VEC3", NULL);
    ai = add_acc(g, QUAD_IDX, sizeof QUAD_IDX, 5123, 6, "SCALAR", NULL);
    ac3 = add_acc(g, col3, sizeof col3, 5126, 4, "VEC3", NULL);
    ac4u = add_acc(g, col4_u8, sizeof col4_u8, 5121, 4, "VEC4", ",\"normalized\":true");
    ac4f = add_acc(g, col4_f, sizeof col4_f, 5126, 4, "VEC4", NULL);

    snprintf(rest, sizeof rest,
             "\"meshes\":["
             "{\"name\":\"vec3\",\"primitives\":[{\"attributes\":{\"POSITION\":%d,\"NORMAL\":%d,\"COLOR_0\":%d},\"indices\":%d}]},"
             "{\"name\":\"flat\",\"primitives\":[{\"attributes\":{\"POSITION\":%d,\"COLOR_0\":%d},\"indices\":%d}]},"
             "{\"name\":\"mixed\",\"primitives\":["
             "{\"attributes\":{\"POSITION\":%d,\"NORMAL\":%d},\"indices\":%d},"
             "{\"attributes\":{\"POSITION\":%d,\"NORMAL\":%d,\"COLOR_0\":%d},\"indices\":%d},"
             "{\"attributes\":{\"POSITION\":%d,\"NORMAL\":%d},\"indices\":%d}]},"
             "{\"name\":\"plain\",\"primitives\":[{\"attributes\":{\"POSITION\":%d,\"NORMAL\":%d},\"indices\":%d}]}"
             "],"
             "\"nodes\":[{\"mesh\":0},{\"mesh\":1},{\"mesh\":2},{\"mesh\":3},{\"mesh\":0,\"scale\":[-1,1,1]}],"
             "\"scenes\":[{\"nodes\":[0,1,2,3,4]}]",
             ap, an, ac3, ai, ap, ac4u, ai, ap, an, ai, ap, an, ac4f, ai, ap, an, ai, ap, an, ai);
    json = gltf_json(g, "scene_col.bin", rest);
    write_file("scene_col.bin", g->bin, g->n);
    write_file("scene_col.gltf", json, strlen(json));
    p = cook("scene_col.gltf", "col", &rep, &st, msg);
    CHECK(st == SU_OK && p != NULL);
    if (p != NULL) {
        /* 1. VEC3 COLOR_0: alpha backfilled to 1.0 */
        CHECK(su_asset_pak_mesh(p, su_asset_id("col/mesh/vec3"), &mv) == SU_OK);
        CHECK((mv.header->flags & SU_ASSET_MESH_FLAG_COLOR) != 0u);
        CHECK(su_asset_pak_mesh_colors(p, su_asset_id("col/mesh/vec3"), &vc) == SU_OK && vc != NULL);
        if (vc != NULL) {
            for (i = 0; i < 4u; i++) {
                CHECK(fabsf(vc[i].rgba[0] - col3[i * 3u + 0u]) < 1e-6f);
                CHECK(fabsf(vc[i].rgba[1] - col3[i * 3u + 1u]) < 1e-6f);
                CHECK(fabsf(vc[i].rgba[2] - col3[i * 3u + 2u]) < 1e-6f);
                CHECK(vc[i].rgba[3] == 1.0f);
            }
        }

        CHECK(su_asset_pak_mesh(p, su_asset_id("col/mesh/vec3#mirrored"), &mv) == SU_OK);
        CHECK(su_asset_pak_mesh_colors(p, su_asset_id("col/mesh/vec3#mirrored"), &vc) == SU_OK && vc != NULL);
        if (vc != NULL) {
            for (i = 0; i < 4u; i++) {
                CHECK(vc[i].rgba[0] == col3[i * 3u] && vc[i].rgba[3] == 1.0f);
            }
        }
        CHECK(mv.indices[1] == QUAD_IDX[2] && mv.indices[2] == QUAD_IDX[1]);

        /* 2. Flat normals (no NORMAL): unwelded 6 vertices preserve per-corner normalized VEC4 colors */
        CHECK(su_asset_pak_mesh(p, su_asset_id("col/mesh/flat"), &mv) == SU_OK);
        CHECK(mv.header->vertex_count == 6u && (mv.header->flags & SU_ASSET_MESH_FLAG_COLOR) != 0u);
        CHECK(su_asset_pak_mesh_colors(p, su_asset_id("col/mesh/flat"), &vc) == SU_OK && vc != NULL);
        if (vc != NULL) {
            for (i = 0; i < 6u; i++) {
                uint16_t src = QUAD_IDX[i];
                CHECK(fabsf(vc[i].rgba[0] - (float)col4_u8[src * 4u + 0u] / 255.0f) < 1e-3f);
                CHECK(fabsf(vc[i].rgba[1] - (float)col4_u8[src * 4u + 1u] / 255.0f) < 1e-3f);
                CHECK(fabsf(vc[i].rgba[2] - (float)col4_u8[src * 4u + 2u] / 255.0f) < 1e-3f);
                CHECK(fabsf(vc[i].rgba[3] - (float)col4_u8[src * 4u + 3u] / 255.0f) < 1e-3f);
            }
        }

        /* 3. Uncolored/colored/uncolored primitives backfill both sides with white. */
        CHECK(su_asset_pak_mesh(p, su_asset_id("col/mesh/mixed"), &mv) == SU_OK);
        CHECK(mv.header->vertex_count == 12u && (mv.header->flags & SU_ASSET_MESH_FLAG_COLOR) != 0u);
        CHECK(su_asset_pak_mesh_colors(p, su_asset_id("col/mesh/mixed"), &vc) == SU_OK && vc != NULL);
        if (vc != NULL) {
            for (i = 0; i < 4u; i++) {
                CHECK(fabsf(vc[4u + i].rgba[0] - col4_f[i * 4u + 0u]) < 1e-6f);
                CHECK(fabsf(vc[4u + i].rgba[3] - col4_f[i * 4u + 3u]) < 1e-6f);
            }
            for (i = 0u; i < 12u; i++) {
                if (i >= 4u && i < 8u) {
                    continue;
                }
                CHECK(vc[i].rgba[0] == 1.0f && vc[i].rgba[1] == 1.0f && vc[i].rgba[2] == 1.0f && vc[i].rgba[3] == 1.0f);
            }
        }

        /* 4. Mesh without COLOR_0 keeps version 1 / flags 0 */
        CHECK(su_asset_pak_mesh(p, su_asset_id("col/mesh/plain"), &mv) == SU_OK);
        CHECK(mv.header->flags == 0u);
        CHECK(su_asset_pak_mesh_colors(p, su_asset_id("col/mesh/plain"), &vc) == SU_E_INVALID_ARGUMENT);
        su_asset_pak_close(p);
    }
    free(json);
    free(g);
}

static void test_scene_skin(void) {
    G *g = calloc(1, sizeof *g);
    static const float tri_pos[9] = {-1, 0, 0, 1, 0, 0, 0, 1, 0};
    static const uint8_t u8_joints[16] = {
        0, 0, 0, 0,
        1, 0, 0, 0,
        0, 1, 0, 0,
        0, 0, 0, 0
    };
    static const uint16_t u16_joints[16] = {
        0, 1, 0, 0,
        1, 0, 0, 0,
        0, 1, 0, 0,
        1, 0, 0, 0
    };
    static const float weights[16] = {
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 0.0f, /* zero sum -> fallback joint 0 weight 1 */
        FLT_MAX, FLT_MAX, 0.0f, 0.0f, /* unnormalized -> 0.5, 0.5 */
        0.25f, 0.75f, 0.0f, 0.0f
    };
    char rest[8192];
    char *json;
    int ap;
    int an;
    int ai;
    int aj8;
    int aj16;
    int aw;
    int ap2;
    SuAssetCookReport rep;
    uint32_t st;
    char msg[256];
    SuAssetPak *p;
    SuAssetSkinMeshView smv;
    SuAssetMeshView mv;
    ap = pos_acc(g, QUAD_POS, 4);
    an = add_acc(g, QUAD_NRM, sizeof QUAD_NRM, 5126, 4, "VEC3", NULL);
    ai = add_acc(g, QUAD_IDX, sizeof QUAD_IDX, 5123, 6, "SCALAR", NULL);
    aj8 = add_acc(g, u8_joints, sizeof u8_joints, 5121, 4, "VEC4", NULL);
    aj16 = add_acc(g, u16_joints, sizeof u16_joints, 5123, 4, "VEC4", NULL);
    aw = add_acc(g, weights, sizeof weights, 5126, 4, "VEC4", NULL);
    ap2 = pos_acc(g, tri_pos, 3);
    snprintf(rest, sizeof rest,
             "\"meshes\":[{\"name\":\"rigged\",\"primitives\":[{\"attributes\":{\"POSITION\":%d,\"NORMAL\":%d,\"JOINTS_0\":%d,\"WEIGHTS_0\":%d},\"indices\":%d},"
             "{\"attributes\":{\"POSITION\":%d}}]},"
             "{\"name\":\"rig16\",\"primitives\":[{\"attributes\":{\"POSITION\":%d,\"NORMAL\":%d,\"JOINTS_0\":%d,\"WEIGHTS_0\":%d},\"indices\":%d}]}],"
             "\"skins\":[{\"joints\":[0,1]}],"
             "\"nodes\":[{\"name\":\"j0\"},{\"name\":\"j1\"},{\"name\":\"body\",\"mesh\":0,\"skin\":0},{\"name\":\"alt\",\"mesh\":1,\"skin\":0}],"
             "\"scenes\":[{\"nodes\":[0,1,2,3]}]",
             ap, an, aj8, aw, ai, ap2, ap, an, aj16, aw, ai);
    json = gltf_json(g, "scene_skin.bin", rest);
    write_file("scene_skin.bin", g->bin, g->n);
    write_file("scene_skin.gltf", json, strlen(json));
    free(json);
    free(g);
    p = cook("scene_skin.gltf", "sk", &rep, &st, msg);
    CHECK(st == SU_OK && p != NULL);
    if (p == NULL) {
        fprintf(stderr, "scene skin: %s\n", msg);
        return;
    }
    CHECK(rep.warnings == 0u);
    CHECK(su_asset_pak_mesh_skin(p, su_asset_id("sk/mesh/rigged"), &smv) == SU_OK);
    CHECK(smv.header->flags == SU_ASSET_MESH_FLAG_SKINNED && smv.header->joint_count == 2u);
    CHECK(smv.header->vertex_count == 7u && smv.header->index_count == 9u && smv.header->submesh_count == 2u);
    /* Vertex 0: j=0, w=1 */
    CHECK(smv.skin[0].joints[0] == 0u && fabsf(smv.skin[0].weights[0] - 1.0f) < 1e-6f);
    /* Vertex 1: zero-weight fallback -> {0,0,0,0}, {1,0,0,0} */
    CHECK(smv.skin[1].joints[0] == 0u && fabsf(smv.skin[1].weights[0] - 1.0f) < 1e-6f &&
          fabsf(smv.skin[1].weights[1]) < 1e-6f);
    /* Vertex 2: normalized from [2,2,0,0] -> [0.5,0.5,0,0] */
    CHECK(smv.skin[2].joints[0] == 0u && smv.skin[2].joints[1] == 1u &&
          fabsf(smv.skin[2].weights[0] - 0.5f) < 1e-6f && fabsf(smv.skin[2].weights[1] - 0.5f) < 1e-6f);
    /* Primitive 1 (flat-normal unwelded unskinned submesh inside skinned mesh): backfilled {0}, {1,0,0,0} */
    CHECK(smv.skin[4].joints[0] == 0u && fabsf(smv.skin[4].weights[0] - 1.0f) < 1e-6f &&
          smv.skin[6].joints[0] == 0u && fabsf(smv.skin[6].weights[0] - 1.0f) < 1e-6f);
    /* Second mesh with u16 JOINTS_0 */
    CHECK(su_asset_pak_mesh_skin(p, su_asset_id("sk/mesh/rig16"), &smv) == SU_OK);
    CHECK(smv.skin[0].joints[1] == 0u && fabsf(smv.skin[0].weights[0] - 1.0f) < 1e-6f);
    CHECK(smv.skin[2].joints[1] == 1u && fabsf(smv.skin[2].weights[1] - 0.5f) < 1e-6f);
    CHECK(smv.skin[3].joints[0] == 1u && fabsf(smv.skin[3].weights[0] - 0.25f) < 1e-6f &&
          fabsf(smv.skin[3].weights[1] - 0.75f) < 1e-6f);
    CHECK(su_asset_pak_mesh(p, su_asset_id("sk/mesh/rigged"), &mv) == SU_OK);
    su_asset_pak_close(p);
}

/* COLOR_0 on a skinned mesh: the skin wins, with a warning, and the pack still holds a plain skinned mesh. */
static void test_skin_with_color(void) {
    G *g = calloc(1, sizeof *g);
    static const uint8_t joints[16] = {0};
    static const float weights[16] = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
    static const float colors[16] = {1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1};
    char rest[4096];
    char *json;
    int ap;
    int ai;
    int aj;
    int aw;
    int ac;
    SuAssetCookReport rep;
    uint32_t st;
    char msg[256];
    SuAssetPak *p;
    SuAssetSkinMeshView view;
    const SuAssetVertexColor *col = NULL;
    ap = pos_acc(g, QUAD_POS, 4);
    ai = add_acc(g, QUAD_IDX, sizeof QUAD_IDX, 5123, 6, "SCALAR", NULL);
    aj = add_acc(g, joints, sizeof joints, 5121, 4, "VEC4", NULL);
    aw = add_acc(g, weights, sizeof weights, 5126, 4, "VEC4", NULL);
    ac = add_acc(g, colors, sizeof colors, 5126, 4, "VEC4", NULL);
    snprintf(rest, sizeof rest,
             "\"meshes\":[{\"name\":\"both\",\"primitives\":[{\"attributes\":{\"POSITION\":%d,\"JOINTS_0\":%d,"
             "\"WEIGHTS_0\":%d,\"COLOR_0\":%d},\"indices\":%d}]}],\"skins\":[{\"joints\":[0]}],"
             "\"nodes\":[{\"name\":\"j0\"},{\"name\":\"body\",\"mesh\":0,\"skin\":0}],\"scenes\":[{\"nodes\":[0,1]}]",
             ap, aj, aw, ac, ai);
    json = gltf_json(g, "skin_color.bin", rest);
    write_file("skin_color.bin", g->bin, g->n);
    write_file("skin_color.gltf", json, strlen(json));
    free(json);
    free(g);
    p = cook("skin_color.gltf", "sc", &rep, &st, msg);
    CHECK(st == SU_OK && p != NULL);
    if (p == NULL) {
        fprintf(stderr, "skin with color: %s\n", msg);
        return;
    }
    CHECK(rep.warnings == 1u);
    CHECK(su_asset_pak_mesh_skin(p, su_asset_id("sc/mesh/both"), &view) == SU_OK);
    CHECK(view.header->flags == SU_ASSET_MESH_FLAG_SKINNED && view.skin[3].weights[0] == 1.0f);
    CHECK(su_asset_pak_mesh_colors(p, su_asset_id("sc/mesh/both"), &col) == SU_E_INVALID_ARGUMENT && col == NULL);
    su_asset_pak_close(p);
}

/* ---------- skeletons and clips ---------- */

/* A vertex as a viewer following the glTF rules would place it: skin matrices, or the node's own transform. */
static SuVec3f skinned(const SuAssetSkinMeshView *m, uint32_t v, const SuMat4f *palette) {
    const SuVec3f p = {m->vertices[v].pos[0], m->vertices[v].pos[1], m->vertices[v].pos[2]};
    SuVec3f sum = {0, 0, 0};
    int k;
    for (k = 0; k < 4; k++) {
        const float w = m->skin[v].weights[k];
        const SuVec3f q = su_mat4f_transform_point(palette[m->skin[v].joints[k]], p, NULL);
        sum.x += w * q.x;
        sum.y += w * q.y;
        sum.z += w * q.z;
    }
    return sum;
}

#define NEAR3(p, a, b, c)                                                                                          \
    do {                                                                                                           \
        const SuVec3f got_ = (p);                                                                                  \
        CHECK(fabsf(got_.x - (float)(a)) < 2e-3f && fabsf(got_.y - (float)(b)) < 2e-3f && fabsf(got_.z - (float)(c)) < 2e-3f); \
        if (fabsf(got_.x - (float)(a)) >= 2e-3f || fabsf(got_.y - (float)(b)) >= 2e-3f ||                         \
            fabsf(got_.z - (float)(c)) >= 2e-3f) {                                                                 \
            fprintf(stderr, "  got %g %g %g\n", (double)got_.x, (double)got_.y, (double)got_.z);                   \
        }                                                                                                          \
    } while (0)

/* A figure as exporters write one: an armature node that turns z-up centimetres into y-up metres, two joints with
 * inverse bind matrices, a skinned mesh, a sword (no skin) under the hand, a door turned by its own animation, a wheel that
 * is mirrored and animated, and a rock that keeps still. Every curve kind, integer and float rotations, an animation that
 * starts late, and events. */
static void test_scene_animated(void) {
    G *g = calloc(1, sizeof *g);
    const float h = sqrtf(0.5f);
    /* the skinned mesh, in the armature's centimetres: a strip from the hip (z = 100) to the hand (z = 200) */
    static const float body[12] = {-10, 0, 100, 10, 0, 100, 10, 0, 200, -10, 0, 200};
    static const float body_nrm[12] = {0, -1, 0, 0, -1, 0, 0, -1, 0, 0, -1, 0};
    static const uint8_t joints[16] = {1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}; /* skin joint 0 is the hand */
    static const float weights[16] = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
    static const float ibm[32] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, -150, 1,   /* hand: rests at z = 150 */
                                  1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, -100, 1};  /* hip: at z = 100 */
    /* walk, from 0.5 s to 1.5 s: the hip goes 200 cm along -y; the hand turns by 90 degrees about x (int16 keys) */
    static const float t2[2] = {0.5f, 1.5f};
    static const float hip_t[6] = {0, 0, 100, 0, -200, 100};
    static const float half_t[3] = {0.5f, 1.0f, 1.5f};
    static const float hand_s[9] = {1, 1, 1, 2, 2, 2, 1, 1, 1};
    int16_t hand_r[8] = {0, 0, 0, 32767, 0, 0, 0, 0};
    /* door: 0 to 90 degrees about y; the wheel jumps (STEP) and then glides (CUBICSPLINE) */
    float door_r[8] = {0, 0, 0, 1, 0, 0, 0, 0};
    static const float wheel_t[6] = {5, 0, 0, 5, 1, 0};
    static const float cubic[18] = {0, 0, 0, 5, 0, 0, 0, 3, 0, /* leaves at 3 m/s */ 0, 0, 0, 5, 1, 0, 0, 0, 0};
    char *rest = calloc(1, 16384);
    char *json;
    SuAssetCookReport rep;
    SuAssetPak *p;
    SuAssetSkeletonView sk;
    SuAssetClipView walk, open, cube;
    SuAssetSkinMeshView body_v, sword, door, wheel;
    SuAssetMeshView rock;
    SuAssetModelView model;
    SuAnimRig rig;
    SuAssetJointPose pose[16];
    SuMat4f joint[16], palette[16];
    SuVec3f d;
    uint32_t st, hip, hand;
    char msg[256];
    int ap, an, ai, aj, aw, ab, tri, at2, at3, a_ht, a_hr, a_hs, a_dr, a_wt, a_wc;
    hand_r[4] = (int16_t)lrintf(h * 32767.0f);
    hand_r[7] = (int16_t)lrintf(h * 32767.0f);
    door_r[5] = h;
    door_r[7] = h;
    ap = pos_acc(g, body, 4);
    an = add_acc(g, body_nrm, sizeof body_nrm, 5126, 4, "VEC3", NULL);
    ai = add_acc(g, QUAD_IDX, sizeof QUAD_IDX, 5123, 6, "SCALAR", NULL);
    aj = add_acc(g, joints, sizeof joints, 5121, 4, "VEC4", NULL);
    aw = add_acc(g, weights, sizeof weights, 5126, 4, "VEC4", NULL);
    ab = add_acc(g, ibm, sizeof ibm, 5126, 2, "MAT4", NULL);
    tri = pos_acc(g, QUAD_POS, 4);
    at2 = add_acc(g, t2, sizeof t2, 5126, 2, "SCALAR", ",\"min\":[0.5],\"max\":[1.5]");
    at3 = add_acc(g, half_t, sizeof half_t, 5126, 3, "SCALAR", ",\"min\":[0.5],\"max\":[1.5]");
    a_ht = add_acc(g, hip_t, sizeof hip_t, 5126, 2, "VEC3", NULL);
    a_hr = add_acc(g, hand_r, sizeof hand_r, 5122, 2, "VEC4", ",\"normalized\":true");
    a_hs = add_acc(g, hand_s, sizeof hand_s, 5126, 3, "VEC3", NULL);
    a_dr = add_acc(g, door_r, sizeof door_r, 5126, 2, "VEC4", NULL);
    a_wt = add_acc(g, wheel_t, sizeof wheel_t, 5126, 2, "VEC3", NULL);
    a_wc = add_acc(g, cubic, sizeof cubic, 5126, 6, "VEC3", NULL);
    snprintf(rest, 16384,
             "\"meshes\":[{\"name\":\"body\",\"primitives\":[{\"attributes\":{\"POSITION\":%d,\"NORMAL\":%d,\"JOINTS_0\":%d,"
             "\"WEIGHTS_0\":%d},\"indices\":%d}]},{\"name\":\"quad\",\"primitives\":[{\"attributes\":{\"POSITION\":%d},\"indices\":%d}]}],"
             "\"skins\":[{\"joints\":[2,1],\"inverseBindMatrices\":%d}],"
             /* the skinned node's own transform must not count */
             "\"nodes\":[{\"name\":\"Armature\",\"rotation\":[%.9g,0,0,%.9g],\"scale\":[0.01,0.01,0.01],\"children\":[1,3]},"
             "{\"name\":\"Hip\",\"translation\":[0,0,100],\"children\":[2]},"
             "{\"name\":\"Hand\",\"translation\":[0,0,50],\"children\":[4]},"
             "{\"name\":\"Body\",\"mesh\":0,\"skin\":0,\"translation\":[7,7,7]},"
             "{\"name\":\"Sword\",\"mesh\":1,\"translation\":[0,-20,0],\"scale\":[5,5,5]},"
             "{\"name\":\"Door\",\"mesh\":1,\"translation\":[3,0,0]},"
             "{\"name\":\"Wheel\",\"mesh\":1,\"translation\":[5,0,0],\"scale\":[-1,1,1]},"
             "{\"name\":\"Rock\",\"mesh\":1,\"translation\":[9,0,0]},"
             "{\"name\":\"Lamp\"}],"
             "\"animations\":["
             "{\"name\":\"walk\",\"extras\":{\"other\":[1],\"events\":\"step 0.5, big  hit 0.25; step 1 , nothing, late 4\"},"
             "\"samplers\":[{\"input\":%d,\"output\":%d},{\"input\":%d,\"output\":%d,\"interpolation\":\"LINEAR\"},{\"input\":%d,\"output\":%d}],"
             "\"channels\":[{\"sampler\":0,\"target\":{\"node\":1,\"path\":\"translation\"}},"
             "{\"sampler\":1,\"target\":{\"node\":2,\"path\":\"rotation\"}},{\"sampler\":2,\"target\":{\"node\":2,\"path\":\"scale\"}}]},"
             "{\"name\":\"open\",\"samplers\":[{\"input\":%d,\"output\":%d},{\"input\":%d,\"output\":%d,\"interpolation\":\"STEP\"}],"
             "\"channels\":[{\"sampler\":0,\"target\":{\"node\":5,\"path\":\"rotation\"}},{\"sampler\":1,\"target\":{\"node\":6,\"path\":\"translation\"}}]},"
             "{\"samplers\":[{\"input\":%d,\"output\":%d,\"interpolation\":\"CUBICSPLINE\"}],"
             "\"channels\":[{\"sampler\":0,\"target\":{\"node\":6,\"path\":\"translation\"}}]},"
             "{\"name\":\"lamp\",\"samplers\":[{\"input\":%d,\"output\":%d}],"
             "\"channels\":[{\"sampler\":0,\"target\":{\"node\":8,\"path\":\"translation\"}}]}],"
             "\"scenes\":[{\"nodes\":[0,5,6,7,8]}]",
             ap, an, aj, aw, ai, tri, ai, ab, (double)-h, (double)h, at2, a_ht, at2, a_hr, at3, a_hs, at2, a_dr, at2, a_wt, at2, a_wc,
             at2, a_ht);
    json = gltf_json(g, "animated.bin", rest);
    write_file("animated.bin", g->bin, g->n);
    write_file("animated.gltf", json, strlen(json));
    free(json);
    free(rest);
    free(g);
    p = cook("animated.gltf", "an", &rep, &st, msg);
    CHECK(st == SU_OK && p != NULL);
    if (p == NULL) {
        fprintf(stderr, "scene animated: %s\n", msg);
        return;
    }
    CHECK(rep.joints == 6u && rep.clips == 3u && rep.meshes == 5u && rep.model_nodes == 5u);
    CHECK(rep.warnings == 3u); /* "nothing", "late 4", and the lamp that no mesh hangs from */
    CHECK(strstr(rep.first_warning, "nothing") != NULL);
    CHECK(su_asset_pak_skeleton(p, su_asset_id("an/skeleton"), &sk) == SU_OK && su_anim_rig_init(&rig, &sk) == SU_OK);
    CHECK(su_asset_pak_clip(p, su_asset_id("an/anim/walk"), &walk) == SU_OK);
    CHECK(su_asset_pak_clip(p, su_asset_id("an/anim/open"), &open) == SU_OK);
    CHECK(su_asset_pak_clip(p, su_asset_id("an/anim/#2"), &cube) == SU_OK);
    CHECK(su_asset_pak_mesh_skin(p, su_asset_id("an/mesh/body"), &body_v) == SU_OK);
    CHECK(su_asset_pak_mesh_skin(p, su_asset_id("an/mesh/quad"), &sword) == SU_OK); /* the first to be placed */
    CHECK(su_asset_pak_mesh_skin(p, su_asset_id("an/mesh/quad#5"), &door) == SU_OK);
    CHECK(su_asset_pak_mesh_skin(p, su_asset_id("an/mesh/quad#6"), &wheel) == SU_OK);
    CHECK(su_asset_pak_mesh(p, su_asset_id("an/mesh/quad#still"), &rock) == SU_OK && rock.header->flags == 0u);
    CHECK(su_asset_pak_model(p, su_asset_id("an/model"), &model) == SU_OK);
    if (g_fail > 0) {
        su_asset_pak_close(p);
        return;
    }
    hip = su_anim_joint(&rig, "Hip");
    hand = su_anim_joint(&rig, "Hand");
    CHECK(hip == 1u && hand == 2u && sk.joints[hand].parent == hip && sk.joints[hip].parent == 0u);
    CHECK(su_anim_joint(&rig, "Rock") == SU_ASSET_NO_JOINT && su_anim_joint(&rig, "Lamp") == SU_ASSET_NO_JOINT);
    CHECK(sk.header->root == hip); /* it carries the figure; the sliding wheel is not part of one */
    CHECK(sk.header->bind_count == 5u);
    /* stored where they rest: metres, y up */
    NEAR3(((SuVec3f){body_v.vertices[0].pos[0], body_v.vertices[0].pos[1], body_v.vertices[0].pos[2]}), -0.1, 1.0, 0.0);
    NEAR3(((SuVec3f){body_v.vertices[2].pos[0], body_v.vertices[2].pos[1], body_v.vertices[2].pos[2]}), 0.1, 2.0, 0.0);
    NEAR3(((SuVec3f){body_v.vertices[0].normal[0], body_v.vertices[0].normal[1], body_v.vertices[0].normal[2]}), 0, 0, 1);
    NEAR3(((SuVec3f){door.vertices[2].pos[0], door.vertices[2].pos[1], door.vertices[2].pos[2]}), 4, 1, 0);
    /* mirrored: x runs the other way, the front stays in front */
    NEAR3(((SuVec3f){wheel.vertices[2].pos[0], wheel.vertices[2].pos[1], wheel.vertices[2].pos[2]}), 4, 1, 0);
    NEAR3(((SuVec3f){wheel.vertices[2].normal[0], wheel.vertices[2].normal[1], wheel.vertices[2].normal[2]}), 0, 0, 1);
    {
        const SuAssetVertex *a = &wheel.vertices[wheel.indices[0]], *b = &wheel.vertices[wheel.indices[1]],
                            *c = &wheel.vertices[wheel.indices[2]];
        CHECK((b->pos[0] - a->pos[0]) * (c->pos[1] - a->pos[1]) - (b->pos[1] - a->pos[1]) * (c->pos[0] - a->pos[0]) > 0.0f);
    }
    {
        uint32_t i, still = 0;
        for (i = 0; i < model.header->node_count; i++) {
            const float *m = model.nodes[i].transform;
            CHECK(m[0] == 1.0f && m[5] == 1.0f && m[10] == 1.0f);
            still += m[12] == 9.0f;
            CHECK(m[12] == 9.0f || m[12] == 0.0f); /* only the rock has a place of its own */
        }
        CHECK(still == 1u);
    }
    /* at rest */
    su_anim_rest(&rig, pose);
    su_anim_model(&rig, pose, joint);
    CHECK(su_anim_palette(&rig, joint, palette) == 5u);
    NEAR3(skinned(&body_v, 2, palette), 0.1, 2.0, 0.0);
    NEAR3(skinned(&sword, 2, palette), 0.05, 1.5, 0.15); /* its corner at (1, 1), 5 cm large, 20 cm before the hand */
    /* walk: 1 s, from the first key on. Half way: the hip 1 m further, the hand turned by 45 degrees and twice as large */
    CHECK(fabsf(walk.header->duration - 1.0f) < 1e-6f && walk.header->frame_count == 31u);
    CHECK(walk.header->event_count == 3u && walk.events[0].name_hash == (uint32_t)su_asset_id("big  hit") &&
          fabsf(walk.events[0].seconds - 0.25f) < 1e-6f && walk.events[2].seconds == 1.0f &&
          walk.events[1].name_hash == (uint32_t)su_asset_id("step"));
    su_anim_sample(&rig, &walk, 0.5f, 0, pose);
    su_anim_model(&rig, pose, joint);
    (void)su_anim_palette(&rig, joint, palette);
    NEAR3(skinned(&body_v, 0, palette), -0.1, 1.0, 1.0);
    /* the body's top is 0.5 m above the hand: twice as far, leaning by 45 degrees towards the armature's -y (+z) */
    NEAR3(skinned(&body_v, 3, palette), -0.2, 1.5 + h, 1.0 + h);
    d = su_anim_travel(&rig, &walk, 0.0f, 1.0f, 0);
    CHECK(fabsf(d.z - 2.0f) < 1e-3f && fabsf(d.x) < 1e-4f);
    /* the end of the turn: a quarter; what was before the hand is now under it */
    su_anim_sample(&rig, &walk, 1.0f, 0, pose);
    su_anim_model(&rig, pose, joint);
    (void)su_anim_palette(&rig, joint, palette);
    NEAR3(skinned(&sword, 2, palette), 0.05, 1.5 - 0.15, 2.0);
    /* open: the door turns about its own place, the wheel jumps at the end and not before */
    su_anim_sample(&rig, &open, 1.0f, 0, pose);
    su_anim_model(&rig, pose, joint);
    (void)su_anim_palette(&rig, joint, palette);
    NEAR3(skinned(&door, 2, palette), 3, 1, -1);
    NEAR3(skinned(&wheel, 2, palette), 4, 2, 0);
    su_anim_sample(&rig, &open, 0.95f, 0, pose);
    su_anim_model(&rig, pose, joint);
    (void)su_anim_palette(&rig, joint, palette);
    NEAR3(skinned(&wheel, 2, palette), 4, 1, 0);
    /* the spline: p(u) = 3 (u^3 - 2u^2 + u) + 3u^2 - 2u^3 */
    su_anim_sample(&rig, &cube, 0.5f, 0, pose);
    su_anim_model(&rig, pose, joint);
    (void)su_anim_palette(&rig, joint, palette);
    NEAR3(skinned(&wheel, 0, palette), 6, -1 + 0.875, 0);
    su_asset_pak_close(p);
}

/* What cannot be animated is refused or reported, never cooked into something else. */
static void test_animation_limits(void) {
    static const float t_bad[2] = {1.0f, 1.0f}, t_ok[2] = {0.0f, 1.0f};
    static const float move[6] = {0, 0, 0, 1, 0, 0};
    int variant;
    for (variant = 0; variant < 5; variant++) {
        G *g = calloc(1, sizeof *g);
        char *rest = calloc(1, 65536);
        char *json;
        SuAssetCookReport rep;
        SuAssetPak *p;
        SuAssetMeshView mv;
        uint32_t st;
        char msg[256];
        int i;
        const int ap = pos_acc(g, QUAD_POS, 4), ai = add_acc(g, QUAD_IDX, sizeof QUAD_IDX, 5123, 6, "SCALAR", NULL);
        const int at = variant == 0 ? add_acc(g, t_bad, sizeof t_bad, 5126, 2, "SCALAR", NULL)
                                    : add_acc(g, t_ok, sizeof t_ok, 5126, 2, "SCALAR", NULL);
        const int am = variant == 1 ? add_acc(g, move, sizeof(float) * 4u, 5126, 2, "VEC2", NULL)
                                    : add_acc(g, move, sizeof move, 5126, 2, "VEC3", NULL);
        appendf(rest, 65536,
                "\"meshes\":[{\"name\":\"q\",\"primitives\":[{\"attributes\":{\"POSITION\":%d},\"indices\":%d}]}],"
                "\"animations\":[{\"name\":\"a\",\"samplers\":[{\"input\":%d,\"output\":%d}],"
                "\"channels\":[{\"sampler\":0,\"target\":{\"node\":0,\"path\":\"translation\"}}]}],", ap, ai, at, am);
        if (variant == 2) { /* a chain of 300 joints */
            appendf(rest, 65536, "\"nodes\":[");
            for (i = 0; i < 299; i++) {
                appendf(rest, 65536, "{\"children\":[%d]%s},", i + 1, i % 2 == 0 ? "" : ",\"translation\":[0,0.01,0]");
            }
            appendf(rest, 65536, "{\"mesh\":0}],\"scenes\":[{\"nodes\":[0]}]");
        } else if (variant == 3) { /* LODs of a moving object: the second level moves with it, wherever its node is */
            appendf(rest, 65536, "\"nodes\":[{\"name\":\"box_LOD0\",\"mesh\":0},{\"name\":\"box_LOD1\",\"mesh\":0,\"translation\":[0,2,0]}],"
                                 "\"scenes\":[{\"nodes\":[0,1]}]");
        } else if (variant == 4) { /* flattened at rest: nothing to undo, so it is stored as it is */
            appendf(rest, 65536, "\"nodes\":[{\"mesh\":0,\"scale\":[0,0,0]}],\"scenes\":[{\"nodes\":[0]}]");
        } else {
            appendf(rest, 65536, "\"nodes\":[{\"mesh\":0}],\"scenes\":[{\"nodes\":[0]}]");
        }
        json = gltf_json(g, "limits.bin", rest);
        write_file("limits.bin", g->bin, g->n);
        write_file("limits.gltf", json, strlen(json));
        p = cook("limits.gltf", "li", &rep, &st, msg);
        if (variant < 2) {
            CHECK(st == SU_E_PARSE && p == NULL && msg[0] != '\0');
        } else if (variant == 2) {
            /* too deep for the walk over the scene, or too large for a skeleton: either way it says so */
            CHECK((st != SU_OK && msg[0] != '\0') || (p != NULL && rep.warnings == 1u && rep.joints == 0u && rep.clips == 0u));
        } else {
            CHECK(st == SU_OK && p != NULL && rep.joints == (variant == 3 ? 2u : 1u) && rep.clips == 1u && rep.warnings == 0u);
            CHECK(su_asset_pak_mesh(p, su_asset_id("li/mesh/q"), &mv) == SU_OK && mv.header->flags == SU_ASSET_MESH_FLAG_SKINNED);
            CHECK(fabsf(mv.vertices[2].pos[0] - 1.0f) < 1e-6f);
            CHECK(rep.lod_groups == (variant == 3 ? 1u : 0u) && rep.meshes == (variant == 3 ? 2u : 1u));
        }
        su_asset_pak_close(p);
        free(json);
        free(rest);
        free(g);
    }
}

/* Reject unsupported scalar encodings before cgltf's read_uint can silently yield joint zero. */
static void test_skin_component_types(void) {
    int variant;
    for (variant = 0; variant < 4; variant++) {
        G *g = calloc(1, sizeof *g);
        const float pos[9] = {0, 0, 0, 1, 0, 0, 0, 1, 0};
        const float floats[12] = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
        const uint16_t joints[12] = {0};
        const uint32_t ints[12] = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
        char rest[1024];
        char msg[256];
        char *json;
        uint32_t st;
        SuAssetCookReport rep;
        SuAssetPak *p;
        int ap = pos_acc(g, pos, 3);
        int aj = variant == 0 ? add_acc(g, floats, sizeof floats, 5126, 3, "VEC4", NULL)
                             : add_acc(g, joints, sizeof joints, 5123, 3, "VEC4",
                                       variant == 1 ? ",\"normalized\":true" : NULL);
        int aw = variant == 2 ? add_acc(g, ints, sizeof ints, 5125, 3, "VEC4", NULL)
                             : add_acc(g, floats, sizeof floats, 5126, 3, "VEC4", NULL);
        snprintf(rest, sizeof rest,
                 "\"meshes\":[{\"name\":\"skin\",\"primitives\":[{\"attributes\":{\"POSITION\":%d,"
                 "\"JOINTS_0\":%d,\"WEIGHTS_0\":%d}}]}],\"nodes\":[{\"mesh\":0}],\"scenes\":[{\"nodes\":[0]}]", ap, aj, aw);
        json = gltf_json(g, "skin_types.bin", rest);
        write_file("skin_types.bin", g->bin, g->n);
        write_file("skin_types.gltf", json, strlen(json));
        p = cook("skin_types.gltf", "types", &rep, &st, msg);
        if (variant < 3) {
            CHECK(st == SU_E_PARSE && p == NULL);
        } else {
            SuAssetSkinMeshView view;
            CHECK(st == SU_OK && p != NULL);
            if (p != NULL) {
                CHECK(su_asset_pak_mesh_skin(p, su_asset_id("types/mesh/skin"), &view) == SU_OK);
                CHECK(view.header->vertex_count == 3u && view.skin[2].weights[0] == 1.0f);
            }
        }
        su_asset_pak_close(p);
        free(json);
        free(g);
    }
}

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: test_asset_gltf WORKDIR\n");
        return 2;
    }
    snprintf(g_dir, sizeof g_dir, "%s", argv[1]);
    (void)MKDIR(g_dir);
    crc_init();
    CHECK(su_asset_import_available() == 1);
    test_scene_a();
    test_scene_paint();
    {
        /* scene A with SU_ASSET_COOK_BC: the opaque base colour becomes BC1 sRGB with the same mip count */
        SuAssetCookOptions o;
        SuAssetCookReport rep;
        uint8_t *b = NULL;
        size_t bl = 0;
        SuAssetPak *bp = NULL;
        SuAssetTextureView tv;
        char msg[256];
        memset(&o, 0, sizeof o);
        o.struct_size = sizeof o;
        o.name = "a";
        o.flags = SU_ASSET_COOK_BC;
        CHECK(su_asset_cook_gltf(path_of("scene_a.gltf"), &o, &b, &bl, &rep, msg) == SU_OK);
        CHECK(b != NULL && su_asset_pak_open(b, bl, 0, &bp, msg) == SU_OK);
        if (bp != NULL) {
            CHECK(su_asset_pak_texture(bp, su_asset_id("a/tex/checker.png.srgb"), &tv) == SU_OK);
            CHECK(tv.header->format == SU_TEX_BC1_SRGB && tv.header->mip_count == 3u && tv.mip_size[0] == 8u &&
                  tv.mip_size[2] == 8u);
            su_asset_pak_close(bp);
        }
        free(b);
    }
    test_scene_b();
    test_scene_c();
    test_scene_d();
    test_scene_color();
    test_scene_skin();
    test_skin_with_color();
    test_skin_component_types();
    test_scene_animated();
    test_animation_limits();
    test_errors();
    test_loader();
    printf("test_asset_gltf: %ld checks, %ld failures\n", g_checks, g_fail);
    return g_fail == 0 ? 0 : 1;
}
