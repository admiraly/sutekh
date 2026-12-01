/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#ifndef SUTEKH_HUD_FONT_H
#define SUTEKH_HUD_FONT_H

#include "sutekh/render.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SU_HUD_FONT_REPLACEMENT UINT32_C(0xfffd)

typedef struct SuHudFont {
    const uint8_t *glyphs, *pairs, *coverage; /* borrowed from validated SUF1 bytes */
    uint32_t glyph_count, pair_count;
    uint32_t width, height;
    uint32_t baked_px, replacement_index;
    float ascender, descender, line_height; /* at baked_px, descender <= 0 */
    uint32_t reserved;
} SuHudFont;

typedef struct SuHudTextStyle {
    float size;          /* logical pixels per em, positive */
    float pixel_density; /* drawable pixels per logical pixel, positive */
    float wrap_width;    /* logical pixels, 0 disables wrapping */
    uint32_t rgba;
} SuHudTextStyle;

typedef struct SuHudTextMetrics {
    float width, height; /* logical advance and line boxes, excluding ink overhang */
    float ascender, descender, line_height;
    uint32_t line_count;
} SuHudTextMetrics;

/* Validates a cooked font, borrowing its immutable bytes until the last use of out.
 * SU_E_PARSE for malformed bytes, SU_E_INVALID_ARGUMENT for NULL arguments. */
SU_RENDER_API uint32_t su_hud_font_open(const void *bytes, size_t size, SuHudFont *out);
/* Expands R8 coverage to straight-alpha white RGBA8_UNORM for su_render_texture_create.
 * Provide width * height * 4 bytes of separate storage. */
SU_RENDER_API uint32_t su_hud_font_rgba(const SuHudFont *font, uint8_t *rgba, size_t size);

/* Reads one codepoint and advances *text, leaving the NUL terminator unconsumed.
 * A valid supplementary character or malformed UTF-8 maximal subpart yields U+FFFD. */
SU_RENDER_API uint32_t su_hud_utf8_next(const char **text);

/* Both functions use the same layout. CR, LF and CRLF break lines. Soft breaks discard separator
 * spaces/tabs, splitting overlong words at codepoint boundaries. Tabs use four space advances.
 * Empty text has zero lines. A trailing explicit newline adds an empty line. */
SU_RENDER_API SuHudTextMetrics su_hud_font_measure(const SuHudFont *font, SuHudTextStyle style, const char *text);
/* x and y are the logical top-left of the line box. The returned batch covers the appended quads.
 * Supply the atlas texture created from this font. Insufficient capacity follows SuHud.dropped. */
SU_RENDER_API SuHudBatch su_hud_font_draw(SuHud *hud, const SuHudFont *font, SuRenderHandle texture,
                                         float x, float y, SuHudTextStyle style, const char *text);

#ifdef __cplusplus
}
#endif
#endif
