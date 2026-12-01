# Scalable HUD fonts

Cook a licensed TrueType or OpenType font during asset preparation. Use a Python environment with the pinned offline
dependencies documented in [Backends and dependency decisions](BACKENDS_AND_DEPENDENCIES.md).

```sh
python -m pip install Pillow==12.3.0 fonttools==4.62.1
python tools/cook_hud_font.py MyFont.ttf hud.supak --name ui/body --size 48
```

The cooker includes printable ASCII and Latin-1 glyphs present in the face. Add BMP ranges with repeatable options such
as `--range 0100-017f`. It also includes space and U+FFFD, using a visible question mark or the face's missing-glyph
box when U+FFFD is absent. `--raw` writes a SUF1 payload for `su_asset_writer_add_hud_font` when combining fonts with
other resources.

Open `hud.supak` with `su_asset_pak_open_file`, then call
`su_asset_pak_hud_font(pack, su_asset_id("ui/body"), &font)`. Keep the pack open through layout and emission. To
use standalone SUF1 bytes, call `su_hud_font_open` and keep those bytes alive instead.

At load time, expand the R8 pixels with `su_hud_font_rgba` into `font.width * font.height * 4` bytes. Create a
single-level `SU_TEX_RGBA8_UNORM` texture with `su_render_texture_create`. Use `SU_RENDER_UPLOAD_COPY` to discard the
expansion buffer after successful submission. Draw once the texture is ready. The caller owns the texture handle and
releases it through `su_render_release`.

```c
SuHudTextStyle style = {16.0f, window_metrics.pixel_density, 240.0f, UINT32_C(0xffffffff)};
SuHudTextMetrics m = su_hud_font_measure(&font, style, label);
SuHudBatch batch = su_hud_font_draw(&hud, &font, texture, 12.0f, 16.0f, style, label);
```

Set up the HUD with drawable dimensions. Text size, wrap width, origin and returned measurements are in logical pixels.
Use density 1 in a pixel-coordinate HUD. Submit the returned batch through `SuRenderFrameDesc.hud_batches`. The
default linear sampler filters coverage. Bake near or above the largest intended drawable text size, or cook separate
sizes for a broad density range. Advance-based measurement excludes overhang. The line origin is the top of the line
box, with baseline at ascender. Wrapping uses ASCII space and tab separators and can split overlong words at
codepoint boundaries. This layout supports horizontal left-to-right text with pair kerning. Complex shaping and
Unicode line-breaking rules are outside its scope.

## SUF1 payload for asset type 5, version 1

All integers are little-endian. Signed metrics and kerning are two's-complement 26.6 pixel units at the baked size.
No padding or trailing bytes.

| Block | Layout |
| --- | --- |
| Header, 36 bytes | ASCII `SUF1`, u32 width, height, baked pixels per em, glyph count, pair count, i32 ascender, descender, line height |
| Glyphs, 32 bytes each | u32 BMP codepoint, atlas x, y, width, height, i32 x bearing, y bearing, advance. Sort by codepoint. Bearings are relative to the baseline pen, with positive y downward. Empty boxes still advance. |
| Pairs, 8 bytes each | u32 key (`left glyph index << 16 | right glyph index`), i32 adjustment. Keys sorted and unique. Absent pairs have zero adjustment. |
| Coverage | width × height R8 bytes, row-major, row 0 at the top. The cooker surrounds glyphs with zero coverage for filtering. |

The loader bounds dimensions to 4096, bake size to 512, glyph count to 65535 and pair count to 1048576. The cooker
caps selections at 1024 glyphs since it probes all selected pairs. The legacy 5×7 HUD keeps its existing API.
