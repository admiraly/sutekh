# Outdoor scenes

<!-- SPDX-FileCopyrightText: 2026 admiraly -->
<!-- SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 -->

`include/sutekh/outdoor.h` is an optional second scene path of `su_render`. It draws one region of up to a few km:
ground from a height map, a sea with a shoreline, a sky with clouds, grass, placed models, moving objects, characters
bent by bones, lamps, smoke, fire and rain. Frames without an outdoor scene are drawn exactly as before.

## Use

1. `su_outdoor_create` on a renderer. It names what is missing when the device cannot do it, and nothing else changes.
2. `su_outdoor_add_pack` for every `.supak` with models. `su_outdoor_material` says which materials are leaves, cloth,
   skin or hair; `su_outdoor_model_weights` gives a model bones.
3. `su_outdoor_ground` with the heights and the look of the land, then `su_outdoor_place` with all that stands still.
4. Every frame, a `SuOutdoorFrame` in `SuRenderFrameDesc.outdoor_frame` (and the scene in `.outdoor`): time, sun, moon,
   weather, and whatever moves. Camera and HUD work as usual. The other scene fields are ignored for such a frame.

`su_outdoor_ground` can be called again at any time, for example when the camera enters another region. It waits for
the GPU.

## Choosing the look

`SuOutdoorGround.layers` holds one to eight kinds of ground, each with its own pictures, scale, strength of relief, how
dark waves leave it and how much grass grows on it. Two maps say how much of each lies where. `slope_layer` takes over on
steep ground by itself. Snow, desert or volcanic land needs other pictures, not other code. Grass and water have
colours of their own, `edge_hills` shapes the land beyond the region, and without `shore` there is no sea. Fields left at
zero give a green coast.

## Conventions

- Region space is in metres around `SuOutdoorFrame.origin`, y up.
- `points` x `points` heights; every cell is two triangles, split as the header says. A simulation that uses the same
  split keeps feet exactly on the ground that is drawn.
- `time_s` alone drives waves, wind and clouds, so hosts that share a clock see the same sea.
  `su_outdoor_sea_height` returns the long swell for things that float. It is for presentation: floats, not
  deterministic across machines.
- Vertex colours: r sway in the wind, g flutter, b tint mask, a occlusion.
- Limits: 8 layers, 32 lamps (the nearest), 256 characters, 16384 moving objects and 8192 puffs per frame.

## Cost

Placed models stay on the GPU, where a compute pass picks the visible ones and their level of detail. The sky map is
refreshed a few rows per frame, distant shadow maps every few frames. `SU_OUTDOOR_LOW` is meant for graphics built into
the processor: one sample per pixel, no contact shadows, no mirrored scenery, less grass.

Measured in one application's wooded coast scene (not part of this repository; about 160,000 blades of grass, four
shadow maps), GPU time from `SuOutdoorStats.gpu_total_ms`, Mesa 26.2.4:

| Device | Setting | Size | GPU ms, by view |
| --- | --- | --- | --- |
| Intel Arc A770 | full, 4 samples | 2560 x 1440 | 6.2 to 9.5 |
| Intel Arc A770 | full, 4 samples | 1920 x 1080 | 4.8 to 7.0 |
| Intel UHD 770 | full, 4 samples | 1280 x 720 | 34 to 50 |
| Intel UHD 770 | `SU_OUTDOOR_LOW` | 1280 x 720 | 12 to 23 |

These are observations, not budgets. NVIDIA and AMD devices have not been measured.

## Not covered

One outdoor scene per frame and one camera. Objects, effects and particles of `SuRenderFrameDesc` cannot be mixed into
it. A device needs Vulkan 1.2 with descriptor indexing, multi-draw indirect, indirect draws with a first instance, depth
clamping, BC textures and a graphics queue that also computes.

Tests: `test_render_outdoor` (`render_outdoor` in ctest). Shaders: `src/render/outdoor`, compiled by
`tools/compile_shaders.py`.
