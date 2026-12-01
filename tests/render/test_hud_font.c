/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#include "sutekh/asset.h"
#include "sutekh/hud_font.h"
#include "hud_font_fixture.h"

#include <stdio.h>
#include <stdlib.h>

static unsigned checks, fails;
#define CHECK(x) do { \
    ++checks; \
    if (!(x)) { ++fails; fprintf(stderr, "line %d: %s\n", __LINE__, #x); } \
} while (0)

#ifdef SU_TEST_WRAP_ALLOC
static unsigned allocation_calls;
static int count_allocations;
void *__real_malloc(size_t size);
void *__real_calloc(size_t count, size_t size);
void *__real_realloc(void *p, size_t size);
void *__wrap_malloc(size_t size) {
    allocation_calls += (unsigned)count_allocations;
    return __real_malloc(size);
}
void *__wrap_calloc(size_t count, size_t size) {
    allocation_calls += (unsigned)count_allocations;
    return __real_calloc(count, size);
}
void *__wrap_realloc(void *p, size_t size) {
    allocation_calls += (unsigned)count_allocations;
    return __real_realloc(p, size);
}
#endif

static void test_utf8(void) {
    const char *p = "A\xc3\xa4\xc3\xb6\xc3\xbc\xc3\x9f\xe2\x82\xac";
    CHECK(su_hud_utf8_next(&p) == 'A');
    CHECK(su_hud_utf8_next(&p) == 0xe4u);
    CHECK(su_hud_utf8_next(&p) == 0xf6u);
    CHECK(su_hud_utf8_next(&p) == 0xfcu);
    CHECK(su_hud_utf8_next(&p) == 0xdfu);
    CHECK(su_hud_utf8_next(&p) == 0x20acu);
    CHECK(su_hud_utf8_next(&p) == 0u && *p == '\0');
    p = "\xf0\x9f\x98\x80\xe2\x82";
    CHECK(su_hud_utf8_next(&p) == SU_HUD_FONT_REPLACEMENT && (uint8_t)*p == 0xe2u);
    CHECK(su_hud_utf8_next(&p) == SU_HUD_FONT_REPLACEMENT && *p == '\0');
    p = "\xe0\x80\xed\xa0\x80\xc2" "A";
    for (unsigned i = 0; i < 6; ++i) {
        CHECK(su_hud_utf8_next(&p) == SU_HUD_FONT_REPLACEMENT);
    }
    CHECK(su_hud_utf8_next(&p) == 'A');
}

static void test_font(const SuHudFont *font) {
    SuHudTextStyle style = {8, 1, 0, UINT32_MAX};
    SuHudTextMetrics m = su_hud_font_measure(font, style, "AV");
    SuHudVertex vertices[54];
    SuHud hud;
    SuHudBatch batch;
    CHECK(m.width == 7 && m.height == 9 && m.line_count == 1);
    CHECK(m.ascender == 6 && m.descender == -2 && m.line_height == 9);
    CHECK(su_hud_font_measure(font, style, "").line_count == 0);
    CHECK(su_hud_font_measure(font, style, "A\r\n\rV\n").line_count == 4);
    CHECK(su_hud_font_measure(font, style, "A\tV").width == 16);
    CHECK(su_hud_font_measure(font, style, FONT_TEXT).width == 36);
    style.wrap_width = 11;
    m = su_hud_font_measure(font, style, "AV AV");
    CHECK(m.width == 7 && m.line_count == 2 && m.height == 18);
    m = su_hud_font_measure(font, style, "\xc3\xa4\xc3\xb6\xc3\xbc");
    CHECK(m.width == 8 && m.line_count == 2);
    m = su_hud_font_measure(font, style, "AV          ");
    CHECK(m.width == 7 && m.line_count == 1);
    CHECK(su_hud_font_measure(font, style, "AV          \r\nV").line_count == 2);
    CHECK(su_hud_font_measure(font, style, "AV          \n").line_count == 2);
    style.wrap_width = 1;
    CHECK(su_hud_font_measure(font, style, "AVA").line_count == 3);

    style.wrap_width = 11;
    style.pixel_density = 2;
    CHECK(su_hud_font_measure(font, style, "AV AV").width == 7);
    su_hud_begin(&hud, vertices, 54, 128, 128);
    su_hud_rect(&hud, 0, 0, 1, 1, UINT32_MAX);
    batch = su_hud_font_draw(&hud, font, 1, 2, 3, style, "AV AV");
    CHECK(batch.first_vertex == 6 && batch.vertex_count == 24 && batch.texture == 1);
    CHECK(vertices[6].pos[0] == 4 && vertices[6].pos[1] == 6);
    CHECK(vertices[12].pos[0] == 10 && vertices[18].pos[1] == 24);
    su_hud_begin(&hud, vertices, 6, 128, 128);
    batch = su_hud_font_draw(&hud, font, 1, 0, 0, style, "\xe2\x82\xac" "\xff");
    CHECK(batch.vertex_count == 6 && hud.dropped == 1);
    CHECK(vertices[0].uv[0] == (float)((FONT_GLYPHS - 1u) * 5u - 4u) / (float)FONT_W);

    style.wrap_width = 0;
#ifdef SU_TEST_WRAP_ALLOC
    count_allocations = 1;
#endif
    for (unsigned i = 0; i < 100; ++i) {
        su_hud_begin(&hud, vertices, 54, 128, 128);
        batch = su_hud_font_draw(&hud, font, 1, 0, 0, style, FONT_TEXT);
    }
#ifdef SU_TEST_WRAP_ALLOC
    count_allocations = 0;
    CHECK(allocation_calls == 0u);
#endif
    CHECK(batch.vertex_count == 54 && hud.dropped == 0);
}

int main(void) {
    uint8_t bytes[FONT_BYTES];
    uint8_t rgba[FONT_W * FONT_H * 4u];
    SuHudFont font;
    SuAssetWriter *writer = NULL;
    SuAssetPak *pak = NULL;
    uint8_t *pack_bytes = NULL;
    size_t size = 0;
    uint64_t id = su_asset_id("test/font");
    fixture_font(bytes);
    test_utf8();
    CHECK(su_hud_font_open(bytes, sizeof bytes - 1u, &font) == SU_E_PARSE);
    CHECK(su_hud_font_open(bytes, sizeof bytes, &font) == SU_OK);
    CHECK(su_hud_font_rgba(&font, rgba, sizeof rgba - 1u) == SU_E_RESOURCE_LIMIT);
    CHECK(su_hud_font_rgba(&font, rgba, sizeof rgba) == SU_OK);
    CHECK(rgba[0] == 255 && rgba[3] == 0 && rgba[(FONT_W + 2u) * 4u + 3u] == 255);

    if (su_asset_writer_create(&writer) != SU_OK) {
        return 1;
    }
    fixture_u32(bytes + 36u + 32u + 4u, FONT_W);
    CHECK(su_asset_writer_add_hud_font(writer, id, bytes, sizeof bytes) == SU_E_PARSE);
    fixture_font(bytes);
    CHECK(su_asset_writer_add_hud_font(writer, id, bytes, sizeof bytes) == SU_OK);
    CHECK(su_asset_writer_finish(writer, &pack_bytes, &size) == SU_OK);
    CHECK(su_asset_pak_open(pack_bytes, size, SU_ASSET_PAK_VERIFY_ENTRIES, &pak, NULL) == SU_OK);
    CHECK(su_asset_pak_hud_font(pak, id, &font) == SU_OK);
    if (fails == 0) {
        test_font(&font);
    }
    free(pack_bytes);
    su_asset_pak_close(pak);
    su_asset_writer_destroy(writer);
    printf("hud font: %u checks, %u failures\n", checks, fails);
    return fails == 0 ? 0 : 1;
}
