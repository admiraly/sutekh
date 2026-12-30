/* ASTC, the block compression of phone GPUs (sutekh/asset.h: su_asset_astc_encode, su_astc_decode_block). Project-authored
 * from the format's description in the Khronos Data Format Specification 1.3, chapter "ASTC".
 *
 * Every block is 16 bytes: 4x4 texels are 8 bits per texel, 6x6 are 3.56. A block holds a small grid of weights (packed
 * from the top bit down, "bounded integer sequences" of bits, trits and quints), and endpoint colours (from the bottom
 * up) between which the weights blend.
 *
 * The decoder reads all of 2D LDR: any weight grid, dual planes, up to four partitions, every LDR endpoint mode and
 * constant blocks. HDR and reserved encodings give magenta, as in hardware.
 *
 * The encoder writes one or two ramps (partitions) with direct endpoints: for each block it tries a fixed list of weight
 * grids and precisions (and, where alpha varies, alpha in a plane of its own), fits the endpoints by least squares, and
 * keeps the one with the smallest error. Blocks that one ramp does not describe are divided into two groups of texels,
 * by colour and by the nearer of two lines, and the format's fixed divisions closest to those are tried. No time or
 * random input, no fast-math: a build gives the same bytes for the same image. */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "sutekh/asset.h"
#include "sutekh/dds.h"

#define MAX_TEXELS 144u /* 12 x 12 */
#define MAX_WEIGHTS 64u
#define RANGES 21u

/* ---------- integer sequences ---------- */

typedef struct Range {
    uint16_t levels;
    uint8_t bits, trits, quints;
} Range;

static const Range RANGE[RANGES] = {
    {2, 1, 0, 0},  {3, 0, 1, 0},  {4, 2, 0, 0},  {5, 0, 0, 1},  {6, 1, 1, 0},   {8, 3, 0, 0},   {10, 1, 0, 1},
    {12, 2, 1, 0}, {16, 4, 0, 0}, {20, 2, 0, 1}, {24, 3, 1, 0}, {32, 5, 0, 0},  {40, 3, 0, 1},  {48, 4, 1, 0},
    {64, 6, 0, 0}, {80, 4, 0, 1}, {96, 5, 1, 0}, {128, 7, 0, 0}, {160, 5, 0, 1}, {192, 6, 1, 0}, {256, 8, 0, 0}};

/* The number of bits n values of a range take. */
static uint32_t sequence_bits(uint32_t range, uint32_t n) {
    const Range *q = &RANGE[range];
    return n * q->bits + (q->trits ? (8u * n + 4u) / 5u : 0u) + (q->quints ? (7u * n + 2u) / 3u : 0u);
}

/* n <= 16 bits from position at of a 128-bit block, lowest first; bits from end on read as zero. */
static uint32_t get_bits(const uint8_t *b, uint32_t at, uint32_t n, uint32_t end) {
    uint32_t v = 0, i;
    for (i = 0; i < n; i++) {
        const uint32_t p = at + i;
        if (p < end) {
            v |= (uint32_t)((b[p >> 3] >> (p & 7u)) & 1u) << i;
        }
    }
    return v;
}

static void put_bits(uint8_t *b, uint32_t at, uint32_t n, uint32_t v, uint32_t end) {
    uint32_t i;
    for (i = 0; i < n; i++) {
        const uint32_t p = at + i;
        if (p < end && ((v >> i) & 1u) != 0u) {
            b[p >> 3] |= (uint8_t)(1u << (p & 7u));
        }
    }
}

/* Five trits from 8 bits. */
static void trits_of(uint32_t t, uint8_t out[5]) {
    uint32_t c;
    if (((t >> 2) & 7u) == 7u) {
        c = (((t >> 5) & 7u) << 2) | (t & 3u);
        out[4] = out[3] = 2;
    } else {
        c = t & 31u;
        if (((t >> 5) & 3u) == 3u) {
            out[4] = 2;
            out[3] = (uint8_t)((t >> 7) & 1u);
        } else {
            out[4] = (uint8_t)((t >> 7) & 1u);
            out[3] = (uint8_t)((t >> 5) & 3u);
        }
    }
    if ((c & 3u) == 3u) {
        out[2] = 2;
        out[1] = (uint8_t)((c >> 4) & 1u);
        out[0] = (uint8_t)((((c >> 3) & 1u) << 1) | (((c >> 2) & 1u) & (~(c >> 3) & 1u)));
    } else if (((c >> 2) & 3u) == 3u) {
        out[2] = out[1] = 2;
        out[0] = (uint8_t)(c & 3u);
    } else {
        out[2] = (uint8_t)((c >> 4) & 1u);
        out[1] = (uint8_t)((c >> 2) & 3u);
        out[0] = (uint8_t)((((c >> 1) & 1u) << 1) | ((c & 1u) & (~(c >> 1) & 1u)));
    }
}

/* Three quints from 7 bits. */
static void quints_of(uint32_t q, uint8_t out[3]) {
    if (((q >> 1) & 3u) == 3u && ((q >> 5) & 3u) == 0u) {
        const uint32_t b0 = q & 1u;
        out[2] = (uint8_t)((b0 << 2) | ((((q >> 4) & 1u) & ~b0 & 1u) << 1) | (((q >> 3) & 1u) & ~b0 & 1u));
        out[1] = out[0] = 4;
    } else {
        uint32_t c;
        if (((q >> 1) & 3u) == 3u) {
            out[2] = 4;
            c = (((q >> 3) & 3u) << 3) | ((~(q >> 5) & 3u) << 1) | (q & 1u);
        } else {
            out[2] = (uint8_t)((q >> 5) & 3u);
            c = q & 31u;
        }
        if ((c & 7u) == 5u) {
            out[1] = 4;
            out[0] = (uint8_t)((c >> 3) & 3u);
        } else {
            out[1] = (uint8_t)((c >> 3) & 3u);
            out[0] = (uint8_t)(c & 7u);
        }
    }
}

/* Where the bits of the packed trits or quints go: after the plain bits of each value. */
static const uint8_t TRIT_PIECE[5] = {2, 2, 1, 2, 1};
static const uint8_t QUINT_PIECE[3] = {3, 2, 2};

static void read_sequence(const uint8_t *b, uint32_t at, uint32_t range, uint32_t n, uint8_t *out) {
    const Range *q = &RANGE[range];
    const uint32_t end = at + sequence_bits(range, n);
    const uint32_t group = q->trits ? 5u : q->quints ? 3u : 1u;
    uint32_t i, k;
    for (i = 0; i < n; i += group) {
        uint32_t packed = 0, shift = 0;
        uint32_t m[5] = {0, 0, 0, 0, 0};
        uint8_t high[5] = {0, 0, 0, 0, 0};
        for (k = 0; k < group; k++) {
            const uint32_t piece = q->trits ? TRIT_PIECE[k] : q->quints ? QUINT_PIECE[k] : 0u;
            m[k] = get_bits(b, at, q->bits, end);
            at += q->bits;
            packed |= get_bits(b, at, piece, end) << shift;
            at += piece;
            shift += piece;
        }
        if (q->trits) {
            trits_of(packed, high);
        } else if (q->quints) {
            quints_of(packed, high);
        }
        for (k = 0; k < group && i + k < n; k++) {
            out[i + k] = (uint8_t)(((uint32_t)high[k] << q->bits) | m[k]);
        }
    }
}

/* ---------- values of codes ---------- */

/* Endpoint component 0..255 of a code. */
static uint32_t color_value(uint32_t range, uint32_t code) {
    const Range *q = &RANGE[range];
    const uint32_t m = code & ((1u << q->bits) - 1u), d = code >> q->bits;
    const uint32_t a = (m & 1u) ? 0x1FFu : 0u;
    uint32_t b = 0, c = 0, t;
#define BIT(i) ((m >> (i)) & 1u)
    if (!q->trits && !q->quints) {
        uint32_t v = m << (8u - q->bits), s = q->bits;
        while (s < 8u) {
            v |= v >> s;
            s *= 2u;
        }
        return v & 255u;
    }
    if (q->trits) {
        switch (q->bits) {
        case 0: return d == 0u ? 0u : d == 1u ? 128u : 255u; /* not used for colours */
        case 1: c = 204; break;
        case 2: c = 93; b = BIT(1) * 0x116u; break;
        case 3: c = 44; b = BIT(1) * 0x085u | BIT(2) * 0x10Au; break;
        case 4: c = 22; b = BIT(1) * 0x041u | BIT(2) * 0x082u | BIT(3) * 0x104u; break;
        case 5: c = 11; b = BIT(1) * 0x020u | BIT(2) * 0x040u | BIT(3) * 0x081u | BIT(4) * 0x102u; break;
        default: c = 5; b = BIT(1) * 0x010u | BIT(2) * 0x020u | BIT(3) * 0x040u | BIT(4) * 0x080u | BIT(5) * 0x101u; break;
        }
    } else {
        switch (q->bits) {
        case 0: return d * 255u / 4u; /* not used for colours */
        case 1: c = 113; break;
        case 2: c = 54; b = BIT(1) * 0x10Cu; break;
        case 3: c = 26; b = BIT(1) * 0x082u | BIT(2) * 0x105u; break;
        case 4: c = 13; b = BIT(1) * 0x040u | BIT(2) * 0x081u | BIT(3) * 0x102u; break;
        default: c = 6; b = BIT(1) * 0x020u | BIT(2) * 0x040u | BIT(3) * 0x080u | BIT(4) * 0x101u; break;
        }
    }
    t = (d * c + b) ^ a;
    return (a & 0x80u) | (t >> 2);
}

/* Weight 0..64 of a code. */
static uint32_t weight_value(uint32_t range, uint32_t code) {
    const Range *q = &RANGE[range];
    const uint32_t m = code & ((1u << q->bits) - 1u), d = code >> q->bits;
    uint32_t v;
    if (!q->trits && !q->quints) {
        uint32_t s = q->bits;
        v = m << (6u - q->bits);
        while (s < 6u) {
            v |= v >> s;
            s *= 2u;
        }
        v &= 63u;
    } else if (q->bits == 0u) {
        static const uint8_t trit[3] = {0, 32, 63};
        static const uint8_t quint[5] = {0, 16, 32, 47, 63};
        v = q->trits ? trit[d] : quint[d];
    } else {
        const uint32_t a = (m & 1u) ? 0x7Fu : 0u;
        uint32_t b = 0, c;
        if (q->trits) {
            c = q->bits == 1u ? 50u : q->bits == 2u ? 23u : 11u;
            b = q->bits == 2u ? BIT(1) * 0x45u : q->bits == 3u ? (BIT(1) * 0x21u | BIT(2) * 0x42u) : 0u;
        } else {
            c = q->bits == 1u ? 28u : 13u;
            b = q->bits == 2u ? BIT(1) * 0x42u : 0u;
        }
        v = (d * c + b) ^ a;
        v = (a & 0x20u) | (v >> 2);
    }
#undef BIT
    return v > 32u ? v + 1u : v;
}

/* ---------- block structure ---------- */

typedef struct Mode {
    uint32_t w, h, range, dual;
} Mode;

static int read_mode(uint32_t m, Mode *o) {
    const uint32_t a = (m >> 5) & 3u, b = (m >> 7) & 3u;
    uint32_t r, high = (m >> 9) & 1u;
    o->dual = (m >> 10) & 1u;
    if ((m & 3u) != 0u) {
        r = ((m >> 4) & 1u) | ((m & 3u) << 1);
        switch ((m >> 2) & 3u) {
        case 0: o->w = b + 4u; o->h = a + 2u; break;
        case 1: o->w = b + 8u; o->h = a + 2u; break;
        case 2: o->w = a + 2u; o->h = b + 8u; break;
        default:
            if ((b & 2u) != 0u) {
                o->w = (b & 1u) + 2u;
                o->h = a + 2u;
            } else {
                o->w = a + 2u;
                o->h = (b & 1u) + 6u;
            }
            break;
        }
    } else {
        r = ((m >> 4) & 1u) | (((m >> 2) & 3u) << 1);
        if (((m >> 2) & 3u) == 0u) {
            return 0;
        }
        switch (b) {
        case 0: o->w = 12; o->h = a + 2u; break;
        case 1: o->w = a + 2u; o->h = 12; break;
        case 2:
            o->w = a + 6u;
            o->h = ((m >> 9) & 3u) + 6u;
            o->dual = high = 0;
            break;
        default:
            if (a > 1u) {
                return 0;
            }
            o->w = a == 0u ? 6u : 10u;
            o->h = a == 0u ? 10u : 6u;
            break;
        }
    }
    if (r < 2u) {
        return 0;
    }
    o->range = r - 2u + 6u * high;
    return 1;
}

/* The finest endpoint precision for n values in bits; RANGES when not even 6 levels fit. */
static uint32_t color_range(uint32_t n, uint32_t bits) {
    uint32_t r = RANGES;
    while (r-- > 4u) {
        if (sequence_bits(r, n) <= bits) {
            return r;
        }
    }
    return RANGES;
}

/* The four grid weights that make up a texel's weight, and their shares in sixteenths. */
typedef struct Infill {
    uint8_t at[4], share[4];
} Infill;

static void make_infill(uint32_t bw, uint32_t bh, uint32_t w, uint32_t h, Infill *out) {
    const uint32_t dx = (1024u + bw / 2u) / (bw - 1u), dy = (1024u + bh / 2u) / (bh - 1u);
    uint32_t x, y;
    for (y = 0; y < bh; y++) {
        for (x = 0; x < bw; x++) {
            const uint32_t gx = (dx * x * (w - 1u) + 32u) >> 6, gy = (dy * y * (h - 1u) + 32u) >> 6;
            const uint32_t jx = gx >> 4, fx = gx & 15u, jy = gy >> 4, fy = gy & 15u;
            const uint32_t w11 = (fx * fy + 8u) >> 4;
            const uint32_t x1 = jx + 1u < w ? 1u : 0u, y1 = jy + 1u < h ? w : 0u, p = jy * w + jx;
            Infill *f = &out[y * bw + x];
            f->at[0] = (uint8_t)p;
            f->at[1] = (uint8_t)(p + x1);
            f->at[2] = (uint8_t)(p + y1);
            f->at[3] = (uint8_t)(p + y1 + x1);
            f->share[3] = (uint8_t)w11;
            f->share[2] = (uint8_t)(fy - w11);
            f->share[1] = (uint8_t)(fx - w11);
            f->share[0] = (uint8_t)(16u - fx - fy + w11);
        }
    }
}

/* ---------- decoding ---------- */

static int clamp255(int v) {
    return v < 0 ? 0 : v > 255 ? 255 : v;
}

static void bit_transfer(int *a, int *b) {
    *b = (*b >> 1) | (*a & 0x80);
    *a = (*a >> 1) & 0x3F;
    if ((*a & 0x20) != 0) {
        *a -= 0x40;
    }
}

static void set4(int *e, int r, int g, int b, int a) {
    e[0] = clamp255(r);
    e[1] = clamp255(g);
    e[2] = clamp255(b);
    e[3] = clamp255(a);
}

static void contracted(int *e, int r, int g, int b, int a) {
    set4(e, (r + b) >> 1, (g + b) >> 1, b, a);
}

/* Endpoints of an LDR mode; 0 for an HDR one. */
static int endpoints(uint32_t mode, const int *in, int e0[4], int e1[4]) {
    int v[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    memcpy(v, in, (2u * (mode >> 2) + 2u) * sizeof v[0]);
    switch (mode) {
    case 0:
        set4(e0, v[0], v[0], v[0], 255);
        set4(e1, v[1], v[1], v[1], 255);
        return 1;
    case 1: {
        const int l0 = (v[0] >> 2) | (v[1] & 0xC0), l1 = l0 + (v[1] & 0x3F);
        set4(e0, l0, l0, l0, 255);
        set4(e1, l1, l1, l1, 255);
        return 1;
    }
    case 4:
        set4(e0, v[0], v[0], v[0], v[2]);
        set4(e1, v[1], v[1], v[1], v[3]);
        return 1;
    case 5:
        bit_transfer(&v[1], &v[0]);
        bit_transfer(&v[3], &v[2]);
        set4(e0, v[0], v[0], v[0], v[2]);
        set4(e1, v[0] + v[1], v[0] + v[1], v[0] + v[1], v[2] + v[3]);
        return 1;
    case 6:
        set4(e0, (v[0] * v[3]) >> 8, (v[1] * v[3]) >> 8, (v[2] * v[3]) >> 8, 255);
        set4(e1, v[0], v[1], v[2], 255);
        return 1;
    case 10:
        set4(e0, (v[0] * v[3]) >> 8, (v[1] * v[3]) >> 8, (v[2] * v[3]) >> 8, v[4]);
        set4(e1, v[0], v[1], v[2], v[5]);
        return 1;
    case 8:
    case 12: {
        const int a0 = mode == 8u ? 255 : v[6], a1 = mode == 8u ? 255 : v[7];
        if (v[1] + v[3] + v[5] >= v[0] + v[2] + v[4]) {
            set4(e0, v[0], v[2], v[4], a0);
            set4(e1, v[1], v[3], v[5], a1);
        } else {
            contracted(e0, v[1], v[3], v[5], a1);
            contracted(e1, v[0], v[2], v[4], a0);
        }
        return 1;
    }
    case 9:
    case 13: {
        int a0 = 255, a1 = 255;
        bit_transfer(&v[1], &v[0]);
        bit_transfer(&v[3], &v[2]);
        bit_transfer(&v[5], &v[4]);
        if (mode == 13u) {
            bit_transfer(&v[7], &v[6]);
            a0 = v[6];
            a1 = v[6] + v[7];
        }
        if (v[1] + v[3] + v[5] >= 0) {
            set4(e0, v[0], v[2], v[4], a0);
            set4(e1, v[0] + v[1], v[2] + v[3], v[4] + v[5], a1);
        } else {
            contracted(e0, v[0] + v[1], v[2] + v[3], v[4] + v[5], a1);
            contracted(e1, v[0], v[2], v[4], a0);
        }
        return 1;
    }
    default:
        return 0;
    }
}

static uint32_t partition_of(uint32_t seed, uint32_t x, uint32_t y, uint32_t count, int small_block) {
    uint32_t s[13], r, sh1, sh2, sh3, a, b, c, d, i;
    if (small_block) {
        x <<= 1;
        y <<= 1;
    }
    seed += (count - 1u) * 1024u;
    r = seed;
    r ^= r >> 15;
    r -= r << 17;
    r += r << 7;
    r += r << 4;
    r ^= r >> 5;
    r += r << 16;
    r ^= r >> 7;
    r ^= r >> 3;
    r ^= r << 6;
    r ^= r >> 17;
    for (i = 1; i <= 8u; i++) {
        s[i] = (r >> (4u * (i - 1u))) & 15u;
    }
    s[9] = (r >> 18) & 15u;
    s[10] = (r >> 22) & 15u;
    s[11] = (r >> 26) & 15u;
    s[12] = ((r >> 30) | (r << 2)) & 15u;
    for (i = 1; i <= 12u; i++) {
        s[i] *= s[i];
    }
    if ((seed & 1u) != 0u) {
        sh1 = (seed & 2u) != 0u ? 4u : 5u;
        sh2 = count == 3u ? 6u : 5u;
    } else {
        sh1 = count == 3u ? 6u : 5u;
        sh2 = (seed & 2u) != 0u ? 4u : 5u;
    }
    sh3 = (seed & 16u) != 0u ? sh1 : sh2;
    for (i = 1; i <= 8u; i++) {
        s[i] >>= (i & 1u) != 0u ? sh1 : sh2;
    }
    for (i = 9; i <= 12u; i++) {
        s[i] >>= sh3;
    }
    a = (s[1] * x + s[2] * y + (r >> 14)) & 63u;
    b = (s[3] * x + s[4] * y + (r >> 10)) & 63u;
    c = count < 3u ? 0u : (s[5] * x + s[6] * y + (r >> 6)) & 63u;
    d = count < 4u ? 0u : (s[7] * x + s[8] * y + (r >> 2)) & 63u;
    return a >= b && a >= c && a >= d ? 0u : b >= c && b >= d ? 1u : c >= d ? 2u : 3u;
}

/* What the hardware gives for a UNORM8 view of the blend, before the sRGB curve of an sRGB format. */
static uint8_t blend(int c0, int c1, uint32_t w, int srgb) {
    const uint32_t a = ((uint32_t)c0 << 8) | (srgb ? 0x80u : (uint32_t)c0), b = ((uint32_t)c1 << 8) | (srgb ? 0x80u : (uint32_t)c1);
    const uint32_t v = (a * (64u - w) + b * w + 32u) >> 6;
    return (uint8_t)(srgb ? v >> 8 : (v * 255u + 32767u) / 65535u);
}

static void magenta(uint32_t n, uint8_t *out) {
    uint32_t i;
    for (i = 0; i < n; i++) {
        out[i * 4u] = out[i * 4u + 2u] = out[i * 4u + 3u] = 255;
        out[i * 4u + 1u] = 0;
    }
}

uint32_t su_astc_decode_block(uint32_t block_width, uint32_t block_height, int srgb, const uint8_t block[16], uint8_t *out) {
    const uint32_t texels = block_width * block_height;
    uint8_t turned[16], codes[MAX_WEIGHTS], colors[18];
    uint8_t grid[2][MAX_WEIGHTS];
    Infill infill[MAX_TEXELS];
    int e0[4][4], e1[4][4], values[18], hdr[4] = {0, 0, 0, 0};
    uint32_t cem[4], parts, first, below, count, plane = 4, i, k, p, n = 0, range, seed = 0, bits;
    Mode m;
    if (block == NULL || out == NULL || block_width < 4u || block_width > 12u || block_height < 4u || block_height > 12u) {
        return SU_E_INVALID_ARGUMENT;
    }
    bits = get_bits(block, 0, 11, 128);
    if ((bits & 0x1FFu) == 0x1FCu) { /* one colour, 16 bits per component */
        const uint32_t s0 = get_bits(block, 12, 13, 128), s1 = get_bits(block, 25, 13, 128);
        const uint32_t t0 = get_bits(block, 38, 13, 128), t1 = get_bits(block, 51, 13, 128);
        const int no_extent = (s0 & s1 & t0 & t1) == 0x1FFFu;
        if ((bits & 0x200u) != 0u || get_bits(block, 10, 2, 128) != 3u || (!no_extent && (s0 >= s1 || t0 >= t1))) {
            magenta(texels, out);
            return SU_OK;
        }
        for (i = 0; i < texels; i++) {
            for (k = 0; k < 4u; k++) {
                const uint32_t v = get_bits(block, 64u + 16u * k, 16, 128);
                out[i * 4u + k] = (uint8_t)(srgb ? v >> 8 : (v * 255u + 32767u) / 65535u);
            }
        }
        return SU_OK;
    }
    if (!read_mode(bits, &m) || m.w > block_width || m.h > block_height || (count = m.w * m.h * (m.dual + 1u)) > MAX_WEIGHTS ||
        sequence_bits(m.range, count) < 24u || sequence_bits(m.range, count) > 96u) {
        magenta(texels, out);
        return SU_OK;
    }
    parts = get_bits(block, 11, 2, 128) + 1u;
    below = 128u - sequence_bits(m.range, count);
    if (parts == 1u) {
        cem[0] = get_bits(block, 13, 4, 128);
        first = 17;
    } else {
        uint32_t t = get_bits(block, 23, 6, 128);
        seed = get_bits(block, 13, 10, 128);
        first = 29;
        if ((t & 3u) == 0u) {
            for (p = 0; p < parts; p++) {
                cem[p] = t >> 2;
            }
        } else {
            const uint32_t more = 3u * parts - 4u, base = (t & 3u) - 1u;
            below -= more;
            t |= get_bits(block, below, more, 128) << 6;
            for (p = 0; p < parts; p++) {
                cem[p] = ((base + ((t >> (2u + p)) & 1u)) << 2) | ((t >> (2u + parts + 2u * p)) & 3u);
            }
        }
    }
    if (m.dual) {
        below -= 2u;
        plane = get_bits(block, below, 2, 128);
    }
    for (p = 0; p < parts; p++) {
        n += 2u * (cem[p] >> 2) + 2u;
    }
    range = n <= 18u && below > first ? color_range(n, below - first) : RANGES;
    if ((parts == 4u && m.dual) || range == RANGES) {
        magenta(texels, out);
        return SU_OK;
    }
    read_sequence(block, first, range, n, colors);
    for (i = 0; i < n; i++) {
        values[i] = (int)color_value(range, colors[i]);
    }
    for (p = 0, n = 0; p < parts; p++) {
        hdr[p] = !endpoints(cem[p], values + n, e0[p], e1[p]); /* magenta where the partition reaches */
        n += 2u * (cem[p] >> 2) + 2u;
    }
    memset(turned, 0, sizeof turned);
    for (i = 0; i < 128u; i++) {
        put_bits(turned, i, 1, get_bits(block, 127u - i, 1, 128), 128);
    }
    read_sequence(turned, 0, m.range, count, codes);
    for (i = 0; i < count; i++) {
        grid[m.dual ? i & 1u : 0u][m.dual ? i >> 1 : i] = (uint8_t)weight_value(m.range, codes[i]);
    }
    make_infill(block_width, block_height, m.w, m.h, infill);
    for (i = 0; i < texels; i++) {
        const Infill *f = &infill[i];
        uint32_t w[2] = {8, 8};
        p = parts == 1u ? 0u : partition_of(seed, i % block_width, i / block_width, parts, texels < 31u);
        if (hdr[p]) {
            magenta(1, out + i * 4u);
            continue;
        }
        for (k = 0; k < 4u; k++) {
            w[0] += (uint32_t)grid[0][f->at[k]] * f->share[k];
            w[1] += m.dual ? (uint32_t)grid[1][f->at[k]] * f->share[k] : 0u;
        }
        for (k = 0; k < 4u; k++) {
            out[i * 4u + k] = blend(e0[p][k], e1[p][k], w[k == plane ? 1 : 0] >> 4, srgb && k < 3u);
        }
    }
    return SU_OK;
}

/* ---------- encoding ---------- */

typedef struct Config { /* one way to spend the 128 bits */
    uint8_t w, h, range, dual;
} Config;

typedef struct Plan { /* a Config for a block size and endpoint mode, ready to use */
    Config c;
    uint32_t mode_bits, color, count;
    Infill infill[36];
    uint32_t ramps;
} Plan;

enum { KIND_OPAQUE, KIND_ALPHA, KIND_NORMAL, KIND_OPAQUE2, KIND_ALPHA2, KINDS }; /* the last two: with two ramps */
#define DIVISIONS 1024u

typedef struct Encoder {
    uint32_t bw, bh, texels;
    uint8_t trits[3][3][3][3][3]; /* [t4][t3][t2][t1][t0] -> 8 bits */
    uint8_t quints[5][5][5];
    uint8_t color_of[RANGES][256];    /* nearest code for a value */
    uint8_t color_at[RANGES][256];    /* value of a code */
    uint8_t weight_of[12][65];
    uint8_t weight_at[12][32];
    Plan plan[KINDS][16];
    uint32_t plans[KINDS];
    uint64_t division[DIVISIONS];     /* the texels of the second ramp, bit = texel; 0 or all: not usable */
} Encoder;

typedef struct Trial {
    float error;
    const Plan *plan;
    uint8_t weights[MAX_WEIGHTS]; /* codes, in stream order */
    uint8_t colors[16];
    uint32_t division;
} Trial;

/* Block mode bits of a grid and precision; 0 when there is no such mode. */
static uint32_t find_mode(const Config *c) {
    uint32_t m;
    Mode o;
    for (m = 1; m < 2048u; m++) {
        if ((m & 0x1FFu) != 0x1FCu && read_mode(m, &o) && o.w == c->w && o.h == c->h && o.range == c->range && o.dual == c->dual) {
            return m;
        }
    }
    return 0;
}

static void add_plan(Encoder *e, uint32_t kind, uint32_t values, uint32_t w, uint32_t h, uint32_t range, uint32_t dual) {
    const uint32_t ramps = kind >= KIND_OPAQUE2 ? 2u : 1u;
    Plan *p = &e->plan[kind][e->plans[kind]];
    const uint32_t count = w * h * (dual + 1u), bits = sequence_bits(range, count);
    const uint32_t used = (ramps == 2u ? 29u : 17u) + bits + (dual ? 2u : 0u);
    if (e->plans[kind] == 16u || w > e->bw || h > e->bh || count > MAX_WEIGHTS || bits < 24u || bits > 96u || used >= 128u) {
        return;
    }
    memset(p, 0, sizeof *p);
    p->c.w = (uint8_t)w;
    p->c.h = (uint8_t)h;
    p->c.range = (uint8_t)range;
    p->c.dual = (uint8_t)dual;
    p->mode_bits = find_mode(&p->c);
    p->color = color_range(values, 128u - used);
    p->count = count;
    p->ramps = ramps;
    if (p->mode_bits == 0u || p->color == RANGES) {
        return;
    }
    make_infill(e->bw, e->bh, w, h, p->infill);
    e->plans[kind]++;
}

static Encoder *make_encoder(uint32_t bw, uint32_t bh) {
    Encoder *e = calloc(1, sizeof *e);
    uint32_t r, i, v;
    if (e == NULL) {
        return NULL;
    }
    e->bw = bw;
    e->bh = bh;
    e->texels = bw * bh;
    for (i = 256; i-- > 0u;) { /* downwards: the smallest code stays, whose unused high bits are zero */
        uint8_t t[5];
        trits_of(i, t);
        e->trits[t[4]][t[3]][t[2]][t[1]][t[0]] = (uint8_t)i;
    }
    for (i = 128; i-- > 0u;) {
        uint8_t q[3];
        quints_of(i, q);
        e->quints[q[2]][q[1]][q[0]] = (uint8_t)i;
    }
    for (r = 4; r < RANGES; r++) {
        for (i = 0; i < RANGE[r].levels; i++) {
            e->color_at[r][i] = (uint8_t)color_value(r, i);
        }
        for (v = 0; v < 256u; v++) {
            uint32_t best = 1000;
            for (i = 0; i < RANGE[r].levels; i++) {
                const uint32_t d = e->color_at[r][i] > v ? e->color_at[r][i] - v : v - e->color_at[r][i];
                if (d < best) {
                    best = d;
                    e->color_of[r][v] = (uint8_t)i;
                }
            }
        }
    }
    for (r = 0; r < 12u; r++) {
        for (i = 0; i < RANGE[r].levels; i++) {
            e->weight_at[r][i] = (uint8_t)weight_value(r, i);
        }
        for (v = 0; v < 65u; v++) {
            uint32_t best = 1000;
            for (i = 0; i < RANGE[r].levels; i++) {
                const uint32_t d = e->weight_at[r][i] > v ? e->weight_at[r][i] - v : v - e->weight_at[r][i];
                if (d < best) {
                    best = d;
                    e->weight_of[r][v] = (uint8_t)i;
                }
            }
        }
    }
    for (r = 0; r < DIVISIONS; r++) {
        for (i = 0; i < e->texels; i++) {
            e->division[r] |= (uint64_t)partition_of(r, i % bw, i / bw, 2, e->texels < 31u) << i;
        }
    }
    if (bw == 4u) {
        for (r = 1; r <= 5u; r++) { /* 3 to 8 levels */
            add_plan(e, KIND_OPAQUE2, 12, 4, 4, r, 0);
        }
        for (r = 1; r <= 4u; r++) {
            add_plan(e, KIND_ALPHA2, 16, 4, 4, r, 0);
        }
        for (r = 5; r <= 9u; r++) { /* 8 to 20 levels */
            add_plan(e, 0, 6, 4, 4, r, 0);
            add_plan(e, 1, 8, 4, 4, r, 0);
        }
        add_plan(e, 0, 6, 4, 2, 9, 0);
        add_plan(e, 0, 6, 2, 4, 9, 0);
        add_plan(e, 1, 8, 4, 4, 1, 1);
        add_plan(e, 1, 8, 4, 4, 2, 1);
        add_plan(e, 1, 8, 4, 3, 4, 1);
        add_plan(e, 2, 4, 4, 4, 2, 1);
        add_plan(e, 2, 4, 4, 4, 3, 1);
        add_plan(e, 2, 4, 4, 4, 4, 1);
    } else {
        add_plan(e, KIND_OPAQUE2, 12, 6, 6, 0, 0);
        add_plan(e, KIND_OPAQUE2, 12, 6, 6, 1, 0);
        add_plan(e, KIND_OPAQUE2, 12, 5, 5, 1, 0);
        add_plan(e, KIND_OPAQUE2, 12, 5, 5, 2, 0);
        add_plan(e, KIND_OPAQUE2, 12, 6, 4, 1, 0);
        add_plan(e, KIND_OPAQUE2, 12, 4, 6, 1, 0);
        add_plan(e, KIND_OPAQUE2, 12, 4, 4, 2, 0);
        add_plan(e, KIND_OPAQUE2, 12, 4, 4, 4, 0);
        add_plan(e, KIND_ALPHA2, 16, 6, 6, 0, 0);
        add_plan(e, KIND_ALPHA2, 16, 5, 5, 0, 0);
        add_plan(e, KIND_ALPHA2, 16, 5, 5, 1, 0);
        add_plan(e, KIND_ALPHA2, 16, 4, 4, 1, 0);
        add_plan(e, KIND_ALPHA2, 16, 4, 4, 2, 0);
        add_plan(e, 0, 6, 6, 6, 1, 0);
        add_plan(e, 0, 6, 6, 6, 2, 0);
        add_plan(e, 0, 6, 6, 5, 3, 0);
        add_plan(e, 0, 6, 5, 6, 3, 0);
        add_plan(e, 0, 6, 5, 5, 3, 0);
        add_plan(e, 0, 6, 5, 5, 4, 0);
        add_plan(e, 0, 6, 5, 5, 5, 0);
        add_plan(e, 0, 6, 6, 4, 5, 0);
        add_plan(e, 0, 6, 4, 6, 5, 0);
        add_plan(e, 0, 6, 4, 4, 7, 0);
        add_plan(e, 0, 6, 4, 4, 8, 0);
        add_plan(e, 0, 6, 6, 3, 7, 0);
        add_plan(e, 0, 6, 3, 6, 7, 0);
        add_plan(e, 0, 6, 3, 3, 11, 0);
        add_plan(e, 1, 8, 6, 6, 1, 0);
        add_plan(e, 1, 8, 5, 5, 2, 0);
        add_plan(e, 1, 8, 5, 5, 4, 0);
        add_plan(e, 1, 8, 4, 4, 5, 0);
        add_plan(e, 1, 8, 4, 4, 7, 0);
        add_plan(e, 1, 8, 5, 5, 0, 1);
        add_plan(e, 1, 8, 4, 4, 1, 1);
        add_plan(e, 1, 8, 4, 4, 2, 1);
        add_plan(e, 1, 8, 4, 3, 4, 1);
        add_plan(e, 1, 8, 3, 4, 4, 1);
        add_plan(e, 1, 8, 3, 3, 7, 1);
    }
    return e;
}

static void write_sequence(const Encoder *e, uint8_t *b, uint32_t at, uint32_t range, uint32_t n, const uint8_t *codes) {
    const Range *q = &RANGE[range];
    const uint32_t end = at + sequence_bits(range, n);
    const uint32_t group = q->trits ? 5u : q->quints ? 3u : 1u, mask = (1u << q->bits) - 1u;
    uint32_t i, k;
    for (i = 0; i < n; i += group) {
        uint32_t packed = 0;
        uint8_t v[5] = {0, 0, 0, 0, 0};
        for (k = 0; k < group && i + k < n; k++) {
            v[k] = codes[i + k];
        }
        if (q->trits) {
            packed = e->trits[v[4] >> q->bits][v[3] >> q->bits][v[2] >> q->bits][v[1] >> q->bits][v[0] >> q->bits];
        } else if (q->quints) {
            packed = e->quints[v[2] >> q->bits][v[1] >> q->bits][v[0] >> q->bits];
        }
        for (k = 0; k < group; k++) {
            const uint32_t piece = q->trits ? TRIT_PIECE[k] : q->quints ? QUINT_PIECE[k] : 0u;
            put_bits(b, at, q->bits, v[k] & mask, end);
            at += q->bits;
            put_bits(b, at, piece, packed & ((1u << piece) - 1u), end);
            at += piece;
            packed >>= piece;
        }
    }
}

/* The texels of a block in the order the endpoint mode has its components: colour, or for a normal map x and y. */
typedef struct Texels {
    float v[36][4];
    uint32_t parts;      /* components: 3, 4 or 2 */
} Texels;

typedef struct Line {
    float mean[4], axis[4];
} Line;

#define HAS(set, i) (((set) >> (i)) & 1u)

/* The line that fits components [first, last) of a set of texels best, pointing to the brighter side. */
static void line_of(const Texels *px, uint32_t n, uint64_t set, uint32_t first, uint32_t last, Line *o) {
    float cov[4][4] = {{0}}, most = 0.0f, count = 0.0f, up = 0.0f;
    float *mean = o->mean, *axis = o->axis;
    uint32_t i, a, b, step;
    memset(o, 0, sizeof *o);
    for (i = 0; i < n; i++) {
        for (a = first; a < last && HAS(set, i); a++) {
            mean[a] += px->v[i][a];
        }
        count += HAS(set, i) ? 1.0f : 0.0f;
    }
    for (a = first; a < last; a++) {
        mean[a] /= fmaxf(count, 1.0f);
    }
    for (i = 0; i < n; i++) {
        for (a = first; a < last && HAS(set, i); a++) {
            for (b = first; b < last; b++) {
                cov[a][b] += (px->v[i][a] - mean[a]) * (px->v[i][b] - mean[b]);
            }
        }
    }
    for (a = first; a < last; a++) { /* start with the row of the component that varies most */
        if (cov[a][a] > most) {
            most = cov[a][a];
            memcpy(axis, cov[a], sizeof o->axis);
        }
    }
    for (step = 0; step < 8u && most > 0.0f; step++) {
        float next[4] = {0, 0, 0, 0}, big = 0.0f;
        for (a = first; a < last; a++) {
            for (b = first; b < last; b++) {
                next[a] += cov[a][b] * axis[b];
            }
            big = fmaxf(big, fabsf(next[a]));
        }
        if (big <= 0.0f) {
            break;
        }
        for (a = 0; a < 4u; a++) {
            axis[a] = next[a] / big;
        }
    }
    for (a = first; a < last && a < 3u; a++) {
        up += axis[a];
    }
    for (a = 0; a < 4u && up < 0.0f; a++) {
        axis[a] = -axis[a];
    }
}

static float along(const Texels *px, uint32_t i, uint32_t first, uint32_t last, const Line *l) {
    float t = 0.0f;
    uint32_t a;
    for (a = first; a < last; a++) {
        t += (px->v[i][a] - l->mean[a]) * l->axis[a];
    }
    return t;
}

/* Position of each texel of a set along its line, 0..1 between the outermost ones. */
static void ideal_weights(const Texels *px, uint32_t n, uint64_t set, uint32_t first, uint32_t last, float *t) {
    float lo = 1e30f, hi = -1e30f;
    uint32_t i;
    Line l;
    line_of(px, n, set, first, last, &l);
    for (i = 0; i < n; i++) {
        if (HAS(set, i)) {
            t[i] = along(px, i, first, last, &l);
            lo = fminf(lo, t[i]);
            hi = fmaxf(hi, t[i]);
        }
    }
    for (i = 0; i < n; i++) {
        if (HAS(set, i)) {
            t[i] = hi - lo > 1e-6f ? (t[i] - lo) / (hi - lo) : 0.0f;
        }
    }
}

static uint32_t clamp_round(float v, uint32_t most) {
    return v <= 0.0f ? 0u : v >= (float)most ? most : (uint32_t)(v + 0.5f);
}

/* Grid codes for the wanted weight of each texel; matter[] is how much a texel's weight changes its colour. */
static void to_grid(const Encoder *e, const Plan *p, const float *t, const float *matter, uint8_t *codes) {
    const uint32_t grid = (uint32_t)p->c.w * p->c.h;
    float sum[MAX_WEIGHTS], total[MAX_WEIGHTS];
    uint32_t i, k;
    memset(sum, 0, sizeof sum);
    memset(total, 0, sizeof total);
    for (i = 0; i < e->texels; i++) {
        for (k = 0; k < 4u; k++) {
            sum[p->infill[i].at[k]] += t[i] * matter[i] * (float)p->infill[i].share[k];
            total[p->infill[i].at[k]] += matter[i] * (float)p->infill[i].share[k];
        }
    }
    if (grid < e->texels) { /* one step towards the grid whose infill is t, against the blur of the averaging */
        float now[MAX_WEIGHTS], more[MAX_WEIGHTS];
        for (i = 0; i < grid; i++) {
            now[i] = total[i] > 0.0f ? sum[i] / total[i] : 0.0f;
            more[i] = 0.0f;
        }
        for (i = 0; i < e->texels; i++) {
            float w = 0.0f;
            for (k = 0; k < 4u; k++) {
                w += now[p->infill[i].at[k]] * (float)p->infill[i].share[k] / 16.0f;
            }
            for (k = 0; k < 4u; k++) {
                more[p->infill[i].at[k]] += (t[i] - w) * matter[i] * (float)p->infill[i].share[k];
            }
        }
        for (i = 0; i < grid; i++) {
            sum[i] = now[i] * total[i] + 1.2f * more[i];
        }
    }
    for (i = 0; i < grid; i++) {
        codes[i] = e->weight_of[p->c.range][clamp_round(total[i] > 0.0f ? 64.0f * sum[i] / total[i] : 0.0f, 64)];
    }
}

static void from_grid(const Encoder *e, const Plan *p, const uint8_t *codes, float *w) {
    uint32_t i, k;
    for (i = 0; i < e->texels; i++) {
        uint32_t s = 8;
        for (k = 0; k < 4u; k++) {
            s += (uint32_t)e->weight_at[p->c.range][codes[p->infill[i].at[k]]] * p->infill[i].share[k];
        }
        w[i] = (float)(s >> 4) / 64.0f;
    }
}

/* Best endpoints of component a of a set of texels for the weights, as codes; returns the summed squared error. */
static float fit(const Encoder *e, const Texels *px, uint64_t set, uint32_t a, const float *w, uint32_t range, uint8_t code[2],
                 float value[2]) {
    float aa = 0, ab = 0, bb = 0, ca = 0, cb = 0, n = 0, det, x0, x1, error = 0;
    uint32_t i;
    for (i = 0; i < e->texels; i++) {
        const float v = w[i], u = 1.0f - v, c = px->v[i][a];
        if (!HAS(set, i)) {
            continue;
        }
        n += 1.0f;
        aa += u * u;
        ab += u * v;
        bb += v * v;
        ca += u * c;
        cb += v * c;
    }
    det = aa * bb - ab * ab;
    if (det > 1e-4f) {
        x0 = (ca * bb - cb * ab) / det;
        x1 = (cb * aa - ca * ab) / det;
    } else {
        x0 = x1 = (ca + cb) / fmaxf(n, 1.0f);
    }
    code[0] = e->color_of[range][clamp_round(x0, 255)];
    code[1] = e->color_of[range][clamp_round(x1, 255)];
    value[0] = (float)e->color_at[range][code[0]];
    value[1] = (float)e->color_at[range][code[1]];
    for (i = 0; i < e->texels; i++) {
        const float d = value[0] + (value[1] - value[0]) * w[i] - px->v[i][a];
        error += HAS(set, i) ? d * d : 0.0f;
    }
    return error;
}

/* Tries a plan with the wanted weights t[plane][texel] and, with two ramps, a division; the better result stays in best. */
static void attempt(const Encoder *e, const Plan *p, const Texels *px, uint32_t division, float t[2][36], Trial *best) {
    const uint64_t all = ((uint64_t)1 << e->texels) - 1u, second = p->ramps == 2u ? e->division[division] : 0u;
    const uint64_t set[2] = {all & ~second, second};
    const uint32_t grid = (uint32_t)p->c.w * p->c.h, planes = p->c.dual ? 2u : 1u;
    const uint32_t split = p->c.dual ? px->parts - 1u : px->parts; /* the last component has the second plane */
    float want[2][36], w[2][36], matter[2][36];
    uint8_t codes[2][MAX_WEIGHTS];
    uint32_t round, i, a, k, g;
    memcpy(want, t, sizeof want);
    for (i = 0; i < 36u; i++) {
        matter[0][i] = matter[1][i] = 1.0f;
    }
    for (round = 0; round < 3u; round++) {
        float error = 0.0f, value[2][4][2];
        uint8_t color[2][4][2];
        uint32_t turn = 0, keep = 0;
        for (k = 0; k < planes; k++) {
            to_grid(e, p, want[k], matter[k], codes[k]);
            from_grid(e, p, codes[k], w[k]);
        }
        for (g = 0; g < p->ramps; g++) {
            float s0 = 0.0f, s1 = 0.0f;
            for (a = 0; a < px->parts; a++) {
                error += fit(e, px, set[g], a, w[a < split ? 0 : 1], p->color, color[g][a], value[g][a]);
                if (a < 3u) {
                    s0 += value[g][a][0];
                    s1 += value[g][a][1];
                }
            }
            /* RGB modes read a darker second endpoint as another encoding: turn the ramp around instead */
            turn |= px->parts > 2u && s1 < s0 ? 1u : 0u;
            keep |= px->parts > 2u && s1 > s0 ? 1u : 0u;
        }
        if (error < best->error && !(turn && keep)) { /* the ramps share their weights, so they turn together or not at all */
            best->error = error;
            best->plan = p;
            best->division = division;
            for (g = 0; g < p->ramps; g++) {
                for (a = 0; a < px->parts; a++) {
                    /* a second plane turns with the first: the endpoints of a component stay together either way */
                    best->colors[2u * (g * px->parts + a)] = color[g][a][turn];
                    best->colors[2u * (g * px->parts + a) + 1u] = color[g][a][1u - turn];
                }
            }
            for (k = 0; k < planes; k++) {
                for (i = 0; i < grid; i++) {
                    best->weights[i * planes + k] =
                        turn ? e->weight_of[p->c.range][64u - e->weight_at[p->c.range][codes[k][i]]] : codes[k][i];
                }
            }
        }
        if (error > 2.0f * best->error) {
            return; /* more rounds gain far less than that */
        }
        for (k = 0; k < planes && round < 2u; k++) { /* the best weights for these endpoints */
            const uint32_t from = k == 0u ? 0u : split, to = k == 0u ? split : px->parts;
            float len[2] = {0.0f, 0.0f};
            for (g = 0; g < p->ramps; g++) {
                for (a = from; a < to; a++) {
                    len[g] += (value[g][a][1] - value[g][a][0]) * (value[g][a][1] - value[g][a][0]);
                }
            }
            for (i = 0; i < e->texels; i++) {
                const uint32_t in = HAS(second, i) ? 1u : 0u;
                float dot = 0.0f;
                for (a = from; a < to; a++) {
                    dot += (px->v[i][a] - value[in][a][0]) * (value[in][a][1] - value[in][a][0]);
                }
                want[k][i] = len[in] > 0.0f ? fminf(fmaxf(dot / len[in], 0.0f), 1.0f) : 0.0f;
                matter[k][i] = p->ramps == 2u ? len[in] + 0.01f : 1.0f;
            }
        }
    }
}

static uint32_t bits_in(uint64_t v) {
    v = v - ((v >> 1) & 0x5555555555555555u);
    v = (v & 0x3333333333333333u) + ((v >> 2) & 0x3333333333333333u);
    return (uint32_t)((((v + (v >> 4)) & 0x0F0F0F0F0F0F0F0Fu) * 0x0101010101010101u) >> 56);
}

/* Two ways to divide the texels: around two colours, and from there to the nearer of two lines. */
static void divide(const Encoder *e, const Texels *px, uint64_t guess[2]) {
    const uint64_t all = ((uint64_t)1 << e->texels) - 1u;
    float c[2][4], lo = 1e30f, hi = -1e30f;
    uint32_t i, a, g, step;
    uint64_t set = 0;
    Line l[2];
    line_of(px, e->texels, all, 0, px->parts, &l[0]);
    memset(c, 0, sizeof c);
    for (i = 0; i < e->texels; i++) {
        const float t = along(px, i, 0, px->parts, &l[0]);
        if (t < lo) {
            lo = t;
            memcpy(c[0], px->v[i], px->parts * sizeof(float));
        }
        if (t > hi) {
            hi = t;
            memcpy(c[1], px->v[i], px->parts * sizeof(float));
        }
    }
    for (step = 0; step < 8u; step++) {
        const uint64_t before = set;
        set = 0;
        for (i = 0; i < e->texels; i++) {
            float d[2] = {0.0f, 0.0f};
            for (g = 0; g < 2u; g++) {
                float dot = 0.0f, len = 0.0f;
                for (a = 0; a < px->parts; a++) {
                    const float v = px->v[i][a] - (step < 4u ? c[g][a] : l[g].mean[a]);
                    d[g] += v * v;
                    dot += v * l[g].axis[a];
                    len += l[g].axis[a] * l[g].axis[a];
                }
                d[g] -= step >= 4u && len > 0.0f ? dot * dot / len : 0.0f;
            }
            set |= (uint64_t)(d[1] < d[0]) << i;
        }
        if (set == 0u || set == all) {
            set = before;
        }
        if (step == 3u) {
            guess[0] = set;
        }
        for (g = 0; g < 2u; g++) {
            line_of(px, e->texels, g != 0u ? set : all & ~set, 0, px->parts, &l[g]);
            memcpy(c[g], l[g].mean, sizeof c[g]);
        }
    }
    guess[1] = set;
}

#define NEAREST 4u

/* Two-ramp trials: the divisions of the format nearest to each guess. */
static void try_two(const Encoder *e, uint32_t kind, const Texels *px, Trial *best) {
    const uint64_t all = ((uint64_t)1 << e->texels) - 1u;
    uint64_t guess[2];
    uint32_t near[2][NEAREST], off[2][NEAREST], g, i, k, m;
    float t[2][36];
    divide(e, px, guess);
    memset(near, 0, sizeof near);
    memset(off, 0xFF, sizeof off);
    memset(t, 0, sizeof t);
    for (g = 0; g < 2u && !(g == 1u && guess[1] == guess[0]); g++) {
        for (i = 0; i < DIVISIONS; i++) {
            const uint32_t d = bits_in(e->division[i] ^ guess[g]), o = d < e->texels - d ? d : e->texels - d;
            if (e->division[i] == 0u || e->division[i] == all || o >= off[g][NEAREST - 1u]) {
                continue;
            }
            for (k = 0; k < NEAREST && e->division[near[g][k]] != e->division[i]; k++) {
            }
            if (k < NEAREST && off[g][k] != UINT32_MAX) {
                continue; /* the same division under another number */
            }
            for (k = NEAREST - 1u; k > 0u && off[g][k - 1u] > o; k--) {
                off[g][k] = off[g][k - 1u];
                near[g][k] = near[g][k - 1u];
            }
            off[g][k] = o;
            near[g][k] = i;
        }
        for (k = 0; k < NEAREST && off[g][k] != UINT32_MAX; k++) {
            const uint64_t second = e->division[near[g][k]];
            ideal_weights(px, e->texels, all & ~second, 0, px->parts, t[0]);
            ideal_weights(px, e->texels, second, 0, px->parts, t[0]);
            for (m = 0; m < e->plans[kind]; m++) {
                attempt(e, &e->plan[kind][m], px, near[g][k], t, best);
            }
        }
    }
}

static void encode_block(const Encoder *e, int normal, const uint8_t *rgba, uint8_t out[16]) {
    Texels px;
    Trial best;
    float whole[2][36], apart[2][36];
    uint8_t turned[16];
    uint32_t i, k, alpha = 0, varies = 0, kind, first = 17, cem;
    const uint64_t all = ((uint64_t)1 << e->texels) - 1u;
    for (i = 0; i < e->texels; i++) {
        alpha |= rgba[i * 4u + 3u] != 255u;
        varies |= memcmp(rgba + i * 4u, rgba, normal ? 2u : 4u) != 0;
    }
    memset(out, 0, 16);
    if (!varies) { /* a constant block, everywhere valid */
        const uint8_t c[4] = {rgba[0], normal ? rgba[0] : rgba[1], normal ? rgba[0] : rgba[2], normal ? rgba[1] : rgba[3]};
        put_bits(out, 0, 12, 0xDFCu, 128);
        for (i = 12; i < 64u; i++) {
            put_bits(out, i, 1, 1, 128);
        }
        for (k = 0; k < 4u; k++) {
            put_bits(out, 64u + 16u * k, 16, (uint32_t)c[k] * 257u, 128);
        }
        return;
    }
    kind = normal ? KIND_NORMAL : alpha ? KIND_ALPHA : KIND_OPAQUE;
    cem = normal ? 4u : alpha ? 12u : 8u;
    px.parts = normal ? 2u : alpha ? 4u : 3u;
    for (i = 0; i < e->texels; i++) {
        for (k = 0; k < px.parts; k++) {
            px.v[i][k] = (float)rgba[i * 4u + k];
        }
    }
    best.error = 1e30f;
    best.plan = NULL;
    best.division = 0;
    ideal_weights(&px, e->texels, all, 0, px.parts, whole[0]);
    memcpy(whole[1], whole[0], sizeof whole[1]);
    if (kind != KIND_OPAQUE) {
        ideal_weights(&px, e->texels, all, 0, px.parts - 1u, apart[0]);
        ideal_weights(&px, e->texels, all, px.parts - 1u, px.parts, apart[1]);
    }
    for (i = 0; i < e->plans[kind]; i++) {
        attempt(e, &e->plan[kind][i], &px, 0, e->plan[kind][i].c.dual ? apart : whole, &best);
    }
    if (!normal && best.error > 0.5f * (float)(e->texels * px.parts)) {
        try_two(e, kind == KIND_ALPHA ? KIND_ALPHA2 : KIND_OPAQUE2, &px, &best);
    }
    if (best.plan == NULL) {
        return; /* not reached: every kind has a plan */
    }
    put_bits(out, 0, 11, best.plan->mode_bits, 128);
    if (best.plan->ramps == 2u) {
        put_bits(out, 11, 2, 1, 128);
        put_bits(out, 13, 10, best.division, 128);
        put_bits(out, 23, 6, cem << 2, 128); /* the same endpoint mode for both */
        first = 29;
    } else {
        put_bits(out, 13, 4, cem, 128);
    }
    write_sequence(e, out, first, best.plan->color, 2u * px.parts * best.plan->ramps, best.colors);
    memset(turned, 0, sizeof turned);
    write_sequence(e, turned, 0, best.plan->c.range, best.plan->count, best.weights);
    for (i = 0; i < sequence_bits(best.plan->c.range, best.plan->count); i++) {
        put_bits(out, 127u - i, 1, get_bits(turned, i, 1, 128), 128);
    }
    if (best.plan->c.dual) { /* alpha is the component with weights of its own */
        put_bits(out, 128u - sequence_bits(best.plan->c.range, best.plan->count) - 2u, 2, 3, 128);
    }
}

uint32_t su_asset_astc_encode(uint32_t format, const uint8_t *rgba, uint32_t width, uint32_t height, uint8_t *out) {
    const int normal = format == SU_TEX_ASTC_4X4_NORMAL;
    uint32_t size, bx, by, x, y;
    uint8_t px[36 * 4];
    Encoder *e;
    if (rgba == NULL || out == NULL || width == 0u || height == 0u ||
        (size = su_asset_texture_block(format)) == 0u || format < SU_TEX_ASTC_4X4_UNORM || format > SU_TEX_ASTC_4X4_NORMAL) {
        return SU_E_INVALID_ARGUMENT;
    }
    e = make_encoder(size, size);
    if (e == NULL) {
        return SU_E_RESOURCE_LIMIT;
    }
    for (by = 0; by < (height + size - 1u) / size; by++) {
        for (bx = 0; bx < (width + size - 1u) / size; bx++) {
            for (y = 0; y < size; y++) {
                for (x = 0; x < size; x++) { /* the edge repeats */
                    const uint32_t sx = bx * size + x < width ? bx * size + x : width - 1u;
                    const uint32_t sy = by * size + y < height ? by * size + y : height - 1u;
                    memcpy(px + (y * size + x) * 4u, rgba + ((size_t)sy * width + sx) * 4u, 4);
                }
            }
            encode_block(e, normal, px, out);
            out += 16;
        }
    }
    free(e);
    return SU_OK;
}

/* ---------- any block format to RGBA8 ---------- */

uint32_t su_asset_texture_decode(uint32_t format, const uint8_t *data, uint32_t width, uint32_t height, uint8_t *rgba) {
    const uint32_t size = su_asset_texture_block(format);
    const int astc = format >= SU_TEX_ASTC_4X4_UNORM && format <= SU_TEX_ASTC_4X4_NORMAL;
    const int srgb = format == SU_TEX_ASTC_4X4_SRGB || format == SU_TEX_ASTC_6X6_SRGB;
    const uint32_t bytes = (uint32_t)su_asset_texture_level_size(format, 1, 1);
    uint8_t px[36 * 4];
    uint32_t bx, by, y, k;
    if (data == NULL || rgba == NULL || width == 0u || height == 0u || size == 0u) {
        return SU_E_INVALID_ARGUMENT;
    }
    if (size == 1u) {
        if (format != SU_TEX_RGBA8_UNORM && format != SU_TEX_RGBA8_SRGB) {
            return SU_E_UNSUPPORTED_METHOD;
        }
        memcpy(rgba, data, (size_t)width * height * 4u);
        return SU_OK;
    }
    for (by = 0; by * size < height; by++) {
        for (bx = 0; bx * size < width; bx++, data += bytes) {
            const uint32_t n = width - bx * size < size ? width - bx * size : size;
            const uint32_t st = astc ? su_astc_decode_block(size, size, srgb, data, px) : su_bc_decode_block(format, data, px);
            if (st != SU_OK) {
                return st;
            }
            if (format == SU_TEX_ASTC_4X4_NORMAL) {
                for (k = 0; k < size * size; k++) { /* as the renderer's view shows it */
                    px[k * 4u + 1u] = px[k * 4u + 3u];
                    px[k * 4u + 2u] = 0;
                    px[k * 4u + 3u] = 255;
                }
            }
            for (y = 0; y < size && by * size + y < height; y++) {
                memcpy(rgba + ((size_t)(by * size + y) * width + bx * size) * 4u, px + (size_t)y * size * 4u, (size_t)n * 4u);
            }
        }
    }
    return SU_OK;
}
