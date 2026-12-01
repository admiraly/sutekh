/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#ifndef SUTEKH_TEST_HUD_FONT_FIXTURE_H
#define SUTEKH_TEST_HUD_FONT_FIXTURE_H

#include <stdint.h>
#include <string.h>

#define FONT_W 64u
#define FONT_H 10u
#define FONT_GLYPHS 13u
#define FONT_ATLAS_OFFSET (36u + FONT_GLYPHS * 32u + 8u)
#define FONT_BYTES (FONT_ATLAS_OFFSET + FONT_W * FONT_H)
#define FONT_TEXT "gjpqy" "\xc3\xa4" "\xc3\xb6" "\xc3\xbc" "\xc3\x9f"

static void fixture_u32(uint8_t *p, uint32_t v) {
    for (unsigned i = 0; i < 4; ++i) {
        p[i] = (uint8_t)(v >> (8u * i));
    }
}

static void fixture_font(uint8_t bytes[FONT_BYTES]) {
    static const uint32_t glyphs[FONT_GLYPHS] = {' ', 'A', 'V', 'g', 'j', 'p', 'q', 'y',
                                               0xdfu, 0xe4u, 0xf6u, 0xfcu, 0xfffdu};
    uint8_t *atlas = bytes + FONT_ATLAS_OFFSET;
    memset(bytes, 0, FONT_BYTES);
    memcpy(bytes, "SUF1", 4);
    fixture_u32(bytes + 4, FONT_W);
    fixture_u32(bytes + 8, FONT_H);
    fixture_u32(bytes + 12, 8u);
    fixture_u32(bytes + 16, FONT_GLYPHS);
    fixture_u32(bytes + 20, 1u);
    fixture_u32(bytes + 24, 6u * 64u);
    fixture_u32(bytes + 28, (uint32_t)(-2 * 64));
    fixture_u32(bytes + 32, 9u * 64u);
    for (uint32_t i = 0; i < FONT_GLYPHS; ++i) {
        uint8_t *g = bytes + 36u + i * 32u;
        uint32_t x = i * 5u - (i != 0 ? 4u : 0u);
        fixture_u32(g, glyphs[i]);
        fixture_u32(g + 28, (i == 0 ? 2u : 4u) * 64u);
        if (i == 0) {
            continue;
        }
        fixture_u32(g + 4, x);
        fixture_u32(g + 8, 1);
        fixture_u32(g + 12, 3);
        fixture_u32(g + 16, 6);
        fixture_u32(g + 24, (uint32_t)((i >= 3 && i <= 7 ? -4 : -6) * 64));
        for (uint32_t row = 1; row <= 6; ++row) {
            atlas[row * FONT_W + x + i % 3u] = 255;
        }
    }
    fixture_u32(bytes + FONT_ATLAS_OFFSET - 8, (1u << 16) | 2u);
    fixture_u32(bytes + FONT_ATLAS_OFFSET - 4, (uint32_t)-64);
}
#endif
