#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 admiraly
# SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
"""Cook a licensed TTF/OTF face into a single-font Sutekh asset pack."""
import argparse
import hashlib
import struct
from pathlib import Path

PILLOW_VERSION = "12.3.0"
FONTTOOLS_VERSION = "4.62.1"
REPLACEMENT = 0xFFFD
MAX_GLYPHS = 1024
FEATURES = ["-liga", "-clig", "-dlig", "-calt"]


def glyph_range(value):
    parts = value.split("-")
    try:
        first, last = int(parts[0], 16), int(parts[-1], 16)
    except ValueError as exc:
        raise argparse.ArgumentTypeError("expected hex codepoint or range, e.g. 0100-017f") from exc
    if len(parts) > 2 or not 1 <= first <= last <= 0xFFFF or first <= 0xDFFF and last >= 0xD800:
        raise argparse.ArgumentTypeError("range must contain only nonzero BMP scalar values")
    return range(first, last + 1)


def fixed(value):
    return round(value * 64)


def cook(path, px, width, ranges):
    import PIL
    import fontTools
    from fontTools.ttLib import TTFont
    from PIL import ImageFont, features

    if PIL.__version__ != PILLOW_VERSION or fontTools.__version__ != FONTTOOLS_VERSION:
        raise ValueError(f"install Pillow=={PILLOW_VERSION} and fonttools=={FONTTOOLS_VERSION}")
    if not features.check_feature("raqm"):
        raise ValueError("Pillow needs RAQM for kerning")
    with TTFont(path, fontNumber=0) as face:
        cmap = face.getBestCmap() or {}
        ascent = face["hhea"].ascent
        descent = face["hhea"].descent
        line_gap = face["hhea"].lineGap
        units = face["head"].unitsPerEm
    selected = {cp for span in ranges for cp in span if cp in cmap}
    selected.update((32, REPLACEMENT))
    if not len(selected) <= MAX_GLYPHS or 32 not in cmap:
        raise ValueError(f"font must cover space and selection must contain at most {MAX_GLYPHS} glyphs")
    if ascent <= 0 or descent > 0 or ascent - descent + line_gap <= 0 or units <= 0:
        raise ValueError("font has unsupported horizontal metrics")

    font = ImageFont.truetype(str(path), px, layout_engine=ImageFont.Layout.RAQM)
    glyphs, sample_chars, masks = [], [], []
    x = y = 1
    row_height = 0
    for cp in sorted(selected):
        # Prefer U+FFFD. A face may supply '?' or its .notdef glyph instead.
        sample = chr(cp if cp != REPLACEMENT or cp in cmap else 63)
        mask, (left, top) = font.getmask2(sample, mode="L", anchor="ls", direction="ltr", features=FEATURES)
        w, h = mask.size
        if w == 0 or h == 0:
            w = h = 0
        if cp == REPLACEMENT and (w == 0 or not any(mask)):
            raise ValueError("font has no visible replacement glyph")
        advance = fixed(font.getlength(sample, direction="ltr", features=FEATURES))
        if advance < 0:
            raise ValueError("font has a negative horizontal advance")
        if w:
            if w + 2 > width:
                raise ValueError("glyph exceeds atlas width")
            if x + w >= width:
                x, y, row_height = 1, y + row_height + 2, 0
            if y + h >= 4096:
                raise ValueError("atlas exceeds 4096 rows")
            glyphs.append((cp, x, y, w, h, fixed(left), fixed(top), advance))
            masks.append((x, y, w, h, bytes(mask)))
            x += w + 2
            row_height = max(row_height, h)
        else:
            glyphs.append((cp, 0, 0, 0, 0, 0, 0, advance))
        sample_chars.append(sample)

    height = y + row_height + 1
    atlas = bytearray(width * height)
    for x, y, w, h, mask in masks:
        for row in range(h):
            offset = (y + row) * width + x
            atlas[offset:offset + w] = mask[row * w:(row + 1) * w]

    pairs = []
    for left, a in enumerate(sample_chars):
        for right, b in enumerate(sample_chars):
            pair = a + b
            # Subtract a run with kerning disabled to isolate pair adjustment from substitutions.
            with_kern = font.getlength(pair, direction="ltr", features=FEATURES)
            without_kern = font.getlength(pair, direction="ltr", features=FEATURES + ["-kern"])
            delta = fixed(with_kern - without_kern)
            if delta:
                pairs.append(struct.pack("<Ii", left << 16 | right, delta))

    header = struct.pack("<4s5I3i", b"SUF1", width, height, px, len(glyphs), len(pairs),
                         fixed(ascent * px / units), fixed(descent * px / units),
                         fixed((ascent - descent + line_gap) * px / units))
    return header + b"".join(struct.pack("<5I3i", *glyph) for glyph in glyphs) + b"".join(pairs) + atlas


def pack(name, payload):
    digest = hashlib.sha256
    asset_id = int.from_bytes(digest(("sutekh.asset.v1:" + name).encode()).digest()[:8], "little") or 1
    entry = struct.pack("<QIIQQ32s", asset_id, 5, 1, 128, len(payload), digest(payload).digest())
    body = entry + payload
    return struct.pack("<8sIIQ32sQ", b"SUAPAK\0\1", 1, 1, 64 + len(body), digest(body).digest(), 0) + body


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("font", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--name", required=True, help="stable resource name passed to su_asset_id")
    parser.add_argument("--size", type=int, default=48, help="baked pixels per em")
    parser.add_argument("--width", type=int, default=512, help="atlas width in pixels")
    parser.add_argument("--range", type=glyph_range, action="append", help="additional BMP hex range")
    parser.add_argument("--raw", action="store_true", help="emit SUF1 payload for su_asset_writer_add_hud_font")
    args = parser.parse_args()
    if not args.name or not 1 <= args.size <= 512 or not 3 <= args.width <= 4096:
        parser.error("require a name, size in 1..512, and atlas width in 3..4096")
    ranges = [range(32, 127), range(160, 256)] + (args.range or [])
    try:
        payload = cook(args.font, args.size, args.width, ranges)
        args.output.write_bytes(payload if args.raw else pack(args.name, payload))
    except (ImportError, OSError, ValueError) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
