# Lit 2D sprites

`SuRenderFrameDesc.lit_2d` draws a frame's 2D sprites as lit surfaces instead of blending them straight into the
scene. Sprites and a procedural ground write albedo, normals, heights and emission into surface buffers. Light is then
computed for the visible rectangle: every emissive pixel lights its surroundings with area shadows, and lamps, cones
and the sun cast shadows from the height field. Fog, water, gas, weather and colour grading follow. The result enters
the HDR scene, so bloom, tonemapping and the HUD work as before. This is presentation only, not simulation state.

`lit_2d == NULL` keeps the plain sprite path unchanged, and so does a caller of API 17
or earlier (`struct_size` up to `SU_RENDER_FRAME_DESC_V17_SIZE`), whose descriptor has no such field. A frame that shows an
outdoor scene (`sutekh/outdoor.h`) draws no sprites and ignores `lit_2d`.

```c
if (su_render_lit2d_supported(renderer)) {
    SuRender2dLit lit = {0};
    lit.albedo = albedo; lit.emissive = emissive; lit.normal = normal;
    lit.view_min[0] = left; lit.view_min[1] = top;     /* tiles, y DOWN */
    lit.view_size[0] = 40.0f; lit.view_size[1] = 22.5f;
    lit.margin = 8.0f;
    lit.cells = cells; lit.cell_x = x0; lit.cell_y = y0; lit.cell_w = w; lit.cell_h = h;
    lit.lights = lamps; lit.light_count = lamp_count;
    lit.look = look;
    frame.lit_2d = &lit;
}
```

Keep the arrays alive through `su_render_frame_ex`.

## Input

- Units are tiles with x right and y down. Sprites keep the y-up offsets of the plain path, so tile `(x, y)` is
  `offset = {x, -y}`. `offset.z` is the height of the sprite's base. The sprite projection is not used.
- All sprites share three atlases with the same layout; batch textures and filters are ignored. `STRAIGHT` and
  `PREMULTIPLIED` batches read `albedo` (straight alpha) and `normal`; `ADDITIVE` batches read `emissive`.
- The normal atlas is linear: `rg = normal.xy * 0.5 + 0.5` (x right, y down), `b` = height relative to the sprite's
  relief, `a` = gloss.
- `SU_RENDER_2D_RELIEF(h)` is the height of the surface above `offset.z` in 1/32 tile: what casts shadows.
  `SU_RENDER_2D_MATERIAL(m)` selects the response (`SU_LIT2D_MAT_*`). `SU_RENDER_2D_UNLIT` shows a sprite at its own
  brightness. The plain path rejects these flags.
- `cells` is a row-major window of the map, one `SU_LIT2D_CELL` per tile. Tiles outside it fade to black. Both sizes
  zero means no map.
- `margin` tiles around the view still light and shade it.
- `look.style[0]` selects the ground; `SU_LIT2D_GROUND_NONE` is black, for a caller that draws its own floor.

The frame needs at least one sprite. Non-finite values, a lamp radius of zero, an unknown ground, a view larger than
2048 tiles or further than `SU_LIT2D_MAX_COORD` from the origin, and counts over the limits return
`SU_E_INVALID_ARGUMENT`. If an atlas is not resident yet, the frame is drawn without the sprites and counts them in
`SuRenderStats.dropped`.

## Method

1. Ground, then sprites, into four surface buffers at 16 texels per tile (fewer for large views), and again at output
   resolution.
2. A mip chain of emission, extinction, height and albedo.
3. Five radiance cascades for the light of emissive pixels; one bounce comes from the previous frame's light.
4. Lamps, cones, sun and ambient occlusion at half resolution, marching the height mips for shadows.
5. One composite draw in the scene pass: edge-aware upsampling, highlights, reflections, atmosphere, weather, grading.

The surface buffers cover whole blocks of the coarsest cascade, so probes do not swim while the camera pans. Each
ground style is a specialization of one shader and is compiled when first shown, which can delay that frame.

## Limits

- Light is two-dimensional with one height per texel: no light passes under a bridge or a roof.
- At most 64 lamps affect one 16 x 16 pixel block; further ones are skipped there.
- The previous frame's light feeds the bounce, so an image depends on the frame before it. Compare images only after
  the same sequence of frames.
- A resize or a larger view waits for the device and reallocates the buffers.

## Requirements and tests

A graphics queue with compute, 19 storage images and 26 sampled images per stage, four colour attachments, and
storage use and linear filtering of `R16G16B16A16_SFLOAT`. `su_render_lit2d_supported` answers this and builds the pipelines on
its first call; otherwise `lit_2d` returns `SU_E_UNSUPPORTED_METHOD`.

`test_render_lit2d` checks lamps, cones, sun, glow and their shadows, unlit sprites, every ground and weather, refused
input, a missing atlas, and that plain frames are identical before and after.
