/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#include "sutekh/hud_font.h"
#include "sutekh/status.h"

#include <math.h>
#include <string.h>

#define HEADER_SIZE 36u
#define GLYPH_SIZE 32u
#define PAIR_SIZE 8u

static uint32_t read_u32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static float read_metric(const uint8_t *p) {
    uint32_t v = read_u32(p);
    return (v <= INT32_MAX ? (float)v : -(float)(UINT32_MAX - v + 1u)) / 64.0f;
}

static uint32_t glyph_index(const SuHudFont *font, uint32_t cp) {
    uint32_t lo = 0, hi = font->glyph_count;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2u;
        uint32_t key = read_u32(font->glyphs + mid * GLYPH_SIZE);
        if (key == cp) {
            return mid;
        }
        if (key < cp) {
            lo = mid + 1u;
        } else {
            hi = mid;
        }
    }
    return font->replacement_index;
}

uint32_t su_hud_font_open(const void *bytes, size_t size, SuHudFont *out) {
    const uint8_t *p = bytes;
    SuHudFont font = {0};
    uint32_t previous = 0;
    size_t glyph_bytes, pair_bytes, coverage_bytes;
    if (out == NULL || bytes == NULL) {
        return SU_E_INVALID_ARGUMENT;
    }
    if (size < HEADER_SIZE || memcmp(p, "SUF1", 4u) != 0) {
        return SU_E_PARSE;
    }
    font.width = read_u32(p + 4);
    font.height = read_u32(p + 8);
    font.baked_px = read_u32(p + 12);
    font.glyph_count = read_u32(p + 16);
    font.pair_count = read_u32(p + 20);
    font.ascender = read_metric(p + 24);
    font.descender = read_metric(p + 28);
    font.line_height = read_metric(p + 32);
    if (font.width == 0 || font.width > 4096u || font.height == 0 || font.height > 4096u ||
        font.baked_px == 0 || font.baked_px > 512u || font.glyph_count == 0 || font.glyph_count > 65535u ||
        font.pair_count > 1048576u || font.ascender <= 0.0f || font.descender > 0.0f ||
        font.line_height <= 0.0f) {
        return SU_E_PARSE;
    }
    glyph_bytes = (size_t)font.glyph_count * GLYPH_SIZE;
    pair_bytes = (size_t)font.pair_count * PAIR_SIZE;
    coverage_bytes = (size_t)font.width * font.height;
    if (size != HEADER_SIZE + glyph_bytes + pair_bytes + coverage_bytes) {
        return SU_E_PARSE;
    }
    font.glyphs = p + HEADER_SIZE;
    font.pairs = font.glyphs + glyph_bytes;
    font.coverage = font.pairs + pair_bytes;
    font.replacement_index = font.glyph_count;
    for (uint32_t i = 0; i < font.glyph_count; ++i) {
        const uint8_t *g = font.glyphs + i * GLYPH_SIZE;
        uint32_t cp = read_u32(g), x = read_u32(g + 4), y = read_u32(g + 8);
        uint32_t w = read_u32(g + 12), h = read_u32(g + 16);
        if (cp <= previous || cp > 0xffffu || (cp >= 0xd800u && cp <= 0xdfffu) ||
            x > font.width || y > font.height || w > font.width - x || h > font.height - y ||
            read_metric(g + 28) < 0.0f) {
            return SU_E_PARSE;
        }
        if (cp == SU_HUD_FONT_REPLACEMENT && w != 0 && h != 0) {
            font.replacement_index = i;
        }
        previous = cp;
    }
    if (font.replacement_index == font.glyph_count || glyph_index(&font, 32u) == font.replacement_index) {
        return SU_E_PARSE;
    }
    previous = 0;
    for (uint32_t i = 0; i < font.pair_count; ++i) {
        uint32_t key = read_u32(font.pairs + i * PAIR_SIZE);
        if ((i != 0 && key <= previous) || (key >> 16) >= font.glyph_count ||
            (key & 0xffffu) >= font.glyph_count) {
            return SU_E_PARSE;
        }
        previous = key;
    }
    *out = font;
    return SU_OK;
}

uint32_t su_hud_font_rgba(const SuHudFont *font, uint8_t *rgba, size_t size) {
    size_t pixels;
    if (font == NULL || font->coverage == NULL || rgba == NULL) {
        return SU_E_INVALID_ARGUMENT;
    }
    pixels = (size_t)font->width * font->height;
    if (size / 4u < pixels) {
        return SU_E_RESOURCE_LIMIT;
    }
    for (size_t i = 0; i < pixels; ++i) {
        rgba[i * 4u] = rgba[i * 4u + 1u] = rgba[i * 4u + 2u] = 255u;
        rgba[i * 4u + 3u] = font->coverage[i];
    }
    return SU_OK;
}

uint32_t su_hud_utf8_next(const char **text) {
    const unsigned char *p = (const unsigned char *)*text;
    uint32_t lead = *p, cp, count;
    if (lead == 0) {
        return 0;
    }
    *text = (const char *)++p;
    if (lead < 0x80u) {
        return lead;
    }
    if (lead < 0xc2u || lead > 0xf4u) {
        return SU_HUD_FONT_REPLACEMENT;
    }
    count = lead < 0xe0u ? 1u : lead < 0xf0u ? 2u : 3u;
    cp = lead & (0x7fu >> (count + 1u));
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t b = *p;
        if (b < 0x80u || b > 0xbfu ||
            (i == 0 && ((lead == 0xe0u && b < 0xa0u) || (lead == 0xedu && b > 0x9fu) ||
                        (lead == 0xf0u && b < 0x90u) || (lead == 0xf4u && b > 0x8fu)))) {
            return SU_HUD_FONT_REPLACEMENT;
        }
        cp = (cp << 6) | (b & 0x3fu);
        *text = (const char *)++p;
    }
    return cp <= 0xffffu ? cp : SU_HUD_FONT_REPLACEMENT;
}

static float kerning(const SuHudFont *font, uint32_t left, uint32_t right) {
    uint32_t lo = 0, hi = font->pair_count;
    uint32_t key = (left << 16) | right;
    if (left == font->glyph_count) {
        return 0.0f;
    }
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2u;
        const uint8_t *pair = font->pairs + mid * PAIR_SIZE;
        uint32_t current = read_u32(pair);
        if (current == key) {
            return read_metric(pair + 4);
        }
        if (current < key) {
            lo = mid + 1u;
        } else {
            hi = mid;
        }
    }
    return 0.0f;
}

static int separator(uint32_t cp) {
    return cp == ' ' || cp == '\t';
}

static float glyph_advance(const SuHudFont *font, uint32_t cp, uint32_t index) {
    return read_metric(font->glyphs + index * GLYPH_SIZE + 28) * (cp == '\t' ? 4.0f : 1.0f);
}

typedef struct FontLine {
    const char *end, *next; /* next is NULL at end of layout */
    float width;
} FontLine;

static FontLine font_line(const SuHudFont *font, const char *start, float limit) {
    const char *p = start, *break_at = NULL, *after_break = NULL;
    float width = 0.0f, break_width = 0.0f;
    uint32_t previous = font->glyph_count;
    int on_space = 0;
    for (;;) {
        const char *at = p;
        uint32_t cp = su_hud_utf8_next(&p);
        uint32_t index;
        float end;
        if (cp == 0 || cp == '\r' || cp == '\n') {
            if (cp == '\r' && *p == '\n') {
                ++p;
            }
            return (FontLine){at, cp == 0 ? NULL : p, width};
        }
        if (separator(cp)) {
            if (!on_space && at != start) {
                break_at = at;
                break_width = width;
            }
            after_break = p;
            on_space = 1;
        } else {
            on_space = 0;
        }
        index = glyph_index(font, cp == '\t' ? ' ' : cp);
        end = width + (cp == '\t' ? 0.0f : kerning(font, previous, index)) + glyph_advance(font, cp, index);
        if (end > limit && at != start) {
            if (break_at != NULL) {
                while (separator((unsigned char)*after_break)) {
                    ++after_break;
                }
                if (*after_break == '\r' || *after_break == '\n') {
                    char newline = *after_break++;
                    if (newline == '\r' && *after_break == '\n') {
                        ++after_break;
                    }
                } else if (*after_break == '\0') {
                    after_break = NULL;
                }
                return (FontLine){break_at, after_break, break_width};
            }
            return (FontLine){at, at, width};
        }
        width = end;
        previous = cp == '\t' ? font->glyph_count : index;
    }
}

static void draw_line(SuHud *hud, const SuHudFont *font, const char *p, const char *end,
                      float x, float baseline, float scale, uint32_t color) {
    float pen = 0.0f;
    uint32_t previous = font->glyph_count;
    while (p != end) {
        uint32_t cp = su_hud_utf8_next(&p);
        uint32_t index = glyph_index(font, cp == '\t' ? ' ' : cp);
        const uint8_t *g = font->glyphs + index * GLYPH_SIZE;
        uint32_t left = read_u32(g + 4), top = read_u32(g + 8);
        uint32_t w = read_u32(g + 12), h = read_u32(g + 16);
        pen += cp == '\t' ? 0.0f : kerning(font, previous, index);
        if (!separator(cp) && w != 0 && h != 0) {
            const float uv[4] = {(float)left / (float)font->width, (float)top / (float)font->height,
                                 (float)(left + w) / (float)font->width, (float)(top + h) / (float)font->height};
            su_hud_sprite(hud, x + (pen + read_metric(g + 20)) * scale,
                          baseline + read_metric(g + 24) * scale, (float)w * scale, (float)h * scale, uv, color);
        }
        pen += glyph_advance(font, cp, index);
        previous = cp == '\t' ? font->glyph_count : index;
    }
}

static SuHudTextMetrics layout(SuHud *hud, const SuHudFont *font, float x, float y,
                               SuHudTextStyle style, const char *p) {
    SuHudTextMetrics metrics = {0};
    float scale, drawable_scale, limit;
    if (font == NULL || font->glyphs == NULL || p == NULL || !isfinite(style.size) || style.size <= 0.0f ||
        !isfinite(style.wrap_width) || style.wrap_width < 0.0f) {
        return metrics;
    }
    scale = style.size / (float)font->baked_px;
    drawable_scale = scale * style.pixel_density;
    limit = style.wrap_width > 0.0f ? style.wrap_width / scale : INFINITY;
    metrics.ascender = font->ascender * scale;
    metrics.descender = font->descender * scale;
    metrics.line_height = font->line_height * scale;
    if (*p == '\0') {
        return metrics;
    }
    while (p != NULL) {
        FontLine line = font_line(font, p, limit);
        metrics.width = fmaxf(metrics.width, line.width * scale);
        if (hud != NULL) {
            float baseline = y + (font->ascender + (float)metrics.line_count * font->line_height) * drawable_scale;
            draw_line(hud, font, p, line.end, x, baseline, drawable_scale, style.rgba);
        }
        ++metrics.line_count;
        p = line.next;
    }
    metrics.height = (float)metrics.line_count * metrics.line_height;
    return metrics;
}

SuHudTextMetrics su_hud_font_measure(const SuHudFont *font, SuHudTextStyle style, const char *text) {
    return layout(NULL, font, 0.0f, 0.0f, style, text);
}

SuHudBatch su_hud_font_draw(SuHud *hud, const SuHudFont *font, SuRenderHandle texture,
                            float x, float y, SuHudTextStyle style, const char *text) {
    uint32_t first = hud == NULL ? 0u : hud->count;
    if (hud != NULL && texture != 0 && isfinite(style.pixel_density) && style.pixel_density > 0.0f) {
        layout(hud, font, x * style.pixel_density, y * style.pixel_density, style, text);
    }
    return su_hud_batch(texture, first, hud);
}
