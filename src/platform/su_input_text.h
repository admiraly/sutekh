/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#ifndef SU_INPUT_TEXT_H
#define SU_INPUT_TEXT_H

#include <string.h>

#include "sutekh/input.h"

/* Width of the next UTF-8 scalar, or zero for malformed input. The source is NUL-terminated. */
static inline uint32_t su_utf8_width(const char *text) {
    const unsigned char *s = (const unsigned char *)text;
    const unsigned char lead = s[0];
    uint32_t width;
    if (lead < 0x80u) {
        return lead != 0u ? 1u : 0u;
    }
    if (lead < 0xc2u || lead > 0xf4u) {
        return 0u;
    }
    width = lead < 0xe0u ? 2u : lead < 0xf0u ? 3u : 4u;
    if ((lead == 0xe0u && s[1] < 0xa0u) || (lead == 0xedu && s[1] >= 0xa0u) ||
        (lead == 0xf0u && s[1] < 0x90u) || (lead == 0xf4u && s[1] >= 0x90u)) {
        return 0u;
    }
    for (uint32_t i = 1u; i < width; ++i) {
        if ((s[i] & 0xc0u) != 0x80u) {
            return 0u;
        }
    }
    return width;
}

static inline int su_utf8_valid(const char *s) {
    while (*s != '\0') {
        uint32_t width = su_utf8_width(s);
        if (width == 0u) {
            return 0;
        }
        s += width;
    }
    return 1;
}

static inline void su_input_text_append(SuInputText *out, const char *s) {
    if (s == NULL || out->truncated != 0u) {
        return;
    }
    while (*s != '\0') {
        uint32_t width = su_utf8_width(s);
        if (width == 0u) {
            ++s;
            continue;
        }
        if (width >= sizeof out->utf8 - out->bytes) {
            out->truncated = 1u;
            break;
        }
        memcpy(out->utf8 + out->bytes, s, width);
        out->bytes += width;
        s += width;
    }
    out->utf8[out->bytes] = '\0';
}

/* WM_CHAR delivers UTF-16 code units. Keep a high surrogate across message batches and
 * drop unpaired surrogates. Control characters are handled as navigation/editing keys. */
static inline void su_input_text_utf16(SuInputText *out, uint32_t *high, uint32_t unit, uint32_t repeat) {
    uint32_t pending = *high;
    unsigned char utf8[5] = {0};
    *high = 0u;
    if (unit >= 0xd800u && unit <= 0xdbffu) {
        *high = unit;
        return;
    }
    if (unit >= 0xdc00u && unit <= 0xdfffu) {
        if (pending == 0u) {
            return;
        }
        unit = 0x10000u + ((pending - 0xd800u) << 10u) + (unit - 0xdc00u);
    }
    if (unit < 0x20u || unit == 0x7fu || unit > 0x10ffffu) {
        return;
    }
    if (unit < 0x80u) {
        utf8[0] = (unsigned char)unit;
    } else if (unit < 0x800u) {
        utf8[0] = (unsigned char)(0xc0u | (unit >> 6u));
        utf8[1] = (unsigned char)(0x80u | (unit & 0x3fu));
    } else if (unit < 0x10000u) {
        utf8[0] = (unsigned char)(0xe0u | (unit >> 12u));
        utf8[1] = (unsigned char)(0x80u | ((unit >> 6u) & 0x3fu));
        utf8[2] = (unsigned char)(0x80u | (unit & 0x3fu));
    } else {
        utf8[0] = (unsigned char)(0xf0u | (unit >> 18u));
        utf8[1] = (unsigned char)(0x80u | ((unit >> 12u) & 0x3fu));
        utf8[2] = (unsigned char)(0x80u | ((unit >> 6u) & 0x3fu));
        utf8[3] = (unsigned char)(0x80u | (unit & 0x3fu));
    }
    while (repeat > 0u && out->truncated == 0u) {
        su_input_text_append(out, (const char *)utf8);
        --repeat;
    }
}

/* Validate before copying, leaving an empty result on invalid data or insufficient space. */
static inline uint32_t su_input_clipboard_copy(const char *text, char *out, size_t capacity, size_t *required) {
    if (!su_utf8_valid(text)) {
        return SU_E_PARSE;
    }
    *required = strlen(text) + 1u;
    if (out == NULL) {
        return SU_OK;
    }
    if (capacity < *required) {
        return SU_E_RESOURCE_LIMIT;
    }
    memcpy(out, text, *required);
    return SU_OK;
}

#endif
