/* Sutekh outdoor scenes (generation 1): land, sea, sky, plants and lit characters for one region of a few km.
 *
 * An optional second scene path of su_render. A host creates a SuOutdoor on its renderer, gives it the region's ground,
 * packs of models and the things that stand still, and then passes a SuOutdoorFrame with every su_render_frame_ex call
 * (SuRenderFrameDesc.outdoor and .outdoor_frame). The frame's camera and HUD are used as usual; the object, effect and
 * sky fields of SuRenderFrameDesc are ignored for such a frame. Frames without an outdoor scene are drawn exactly as
 * before.
 *
 * How it stays cheap
 *   - Placed models live on the GPU. A compute pass picks the visible ones and their level of detail and writes the
 *     draw calls, so the CPU cost does not grow with the number of trees.
 *   - The sky with its clouds is one map, refreshed a few rows per frame; the background, mirrors, haze and the light on
 *     shaded sides all read it.
 *   - Distant shadow maps are redrawn only every few frames.
 *   - Characters are bent by their bones once and then drawn as plain meshes by every pass.
 *   - Edges are smoothed by multisampling, which leaves nothing behind moving things.
 *
 * Needs Vulkan 1.2 with descriptor indexing, multi-draw indirect and first-instance indirect draws (every desktop GPU of
 * the last ten years); su_outdoor_create says what is missing otherwise.
 *
 * Presentation only: nothing here feeds back into a simulation. One thread, the renderer's. */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#ifndef SUTEKH_OUTDOOR_H
#define SUTEKH_OUTDOOR_H

#include "sutekh/asset.h"
#include "sutekh/render.h"
#include "sutekh/status.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SU_OUTDOOR_API_VERSION 1u

/* Fewer texture reads per pixel, no mirrored scenery, no contact shadows: for graphics built into the processor. */
#define SU_OUTDOOR_LOW 0x1u

typedef struct SuOutdoorDesc {
    uint32_t struct_size;          /* sizeof(SuOutdoorDesc) */
    uint32_t flags;                /* SU_OUTDOOR_* */
    uint32_t samples;              /* per pixel: 1, 2 or 4; 0 = 4 (1 with SU_OUTDOOR_LOW) */
    float render_scale;            /* size of the 3D picture relative to the output, 0.5..1; 0 = 1 */
    uint32_t shadow_size;          /* texels per side of each shadow map; 0 = 1536 (1024 with SU_OUTDOOR_LOW) */
    uint32_t max_vertices;         /* pool shared by all models; 0 = 6 million */
    uint32_t max_indices;          /* 0 = 24 million */
    uint32_t max_instances;        /* placed models plus each frame's objects and figures; 0 = 65536 */
    uint32_t max_visible;          /* entries of the draw lists of all views; 0 = 4 million */
    uint32_t max_figure_vertices;  /* vertices bent by bones per frame; 0 = 1.5 million */
    uint32_t max_textures;         /* 0 = 1024 */
    uint32_t max_blades;           /* grass blades drawn at once; 0 = 160000 (40000 with SU_OUTDOOR_LOW) */
    uint32_t sky_size;             /* texels per side of the sky map; 0 = 1536 (768 with SU_OUTDOOR_LOW) */
} SuOutdoorDesc;

typedef struct SuOutdoor SuOutdoor;

uint32_t su_outdoor_create(SuRenderer *r, const SuOutdoorDesc *desc, SuOutdoor **out, char message[256]);
/* Before the renderer is destroyed. Waits for the device. */
void su_outdoor_destroy(SuOutdoor *o);

/* Adds every texture, material and model of a pack and waits for the copy to the GPU. A model must have one node; its
 * LODs become levels of detail, its lod_screen values the sizes at which they switch. Vertex colours, when present, mean:
 * r how far the point swings in the wind, g how much it flutters, b how strongly an instance's tint colours it,
 * a occlusion. A material's metal-roughness picture holds occlusion in its red channel. SU_E_RESOURCE_LIMIT when a pool is
 * full. */
uint32_t su_outdoor_add_pack(SuOutdoor *o, const SuAssetPak *pak);
#define SU_OUTDOOR_NO_MODEL 0xFFFFFFFFu
/* The number of a model by its resource id (su_asset_id("<asset>/model")), or SU_OUTDOOR_NO_MODEL. */
uint32_t su_outdoor_model(const SuOutdoor *o, uint64_t id);
/* Bounding sphere of the most detailed level, model space. */
uint32_t su_outdoor_model_bounds(const SuOutdoor *o, uint32_t model, float center_radius[4]);
/* Below which size on screen (fraction of the picture's height) a model is no longer drawn, and no longer casts a
 * shadow. 0 keeps the defaults 0.004 and 0.012. */
uint32_t su_outdoor_model_limits(SuOutdoor *o, uint32_t model, float min_size, float shadow_min_size);

/* How a material reacts to light, beyond what a pack stores. */
#define SU_OUTDOOR_FOLIAGE 0x1u        /* thin leaves: light shines through */
#define SU_OUTDOOR_WIND 0x2u           /* moves in the wind by its vertex colours */
#define SU_OUTDOOR_IMPOSTOR 0x4u       /* a square that always faces the camera and shows one of eight pictures */
#define SU_OUTDOOR_SKIN 0x8u
#define SU_OUTDOOR_CLOTH 0x10u
#define SU_OUTDOOR_TINT_MASK 0x20u     /* an instance's tint applies where the vertex colour's blue says so */
#define SU_OUTDOOR_HAIR 0x40u
uint32_t su_outdoor_material(SuOutdoor *o, uint64_t id, uint32_t flags, float wind);

/* Bone weights for every vertex of a model's levels, one after the other. */
typedef struct SuOutdoorWeights {
    uint8_t bone[4];
    uint8_t weight[4];             /* 255 = all of it */
} SuOutdoorWeights;
uint32_t su_outdoor_model_weights(SuOutdoor *o, uint32_t model, const SuOutdoorWeights *weights, uint32_t count);

/* The region's ground: a square of points x points heights, spacing metres apart, centred on the region's origin; row by
 * row, x first, then z. Each cell is split into the triangles (x0 z0, x1 z0, x0 z1) and (x1 z0, x1 z1, x0 z1).
 * Up to eight layers cover it, each with pictures of its own; where several meet, the higher parts of one stick out of
 * the other. */
#define SU_OUTDOOR_LAYERS 8u           /* most layers of one region */
#define SU_OUTDOOR_NO_LAYER 0xFFFFFFFFu
/* Stays on steep slopes and is laid on them from the side, so its picture is not stretched. */
#define SU_OUTDOOR_LAYER_ROCK 0x1u
/* One kind of ground: sand, grass, rock, snow ... */
typedef struct SuOutdoorLayer {
    uint64_t albedo;               /* pictures in SuOutdoorGround.pak: colour, alpha = relief */
    uint64_t detail;               /* normal x y, roughness, occlusion */
    float size;                    /* metres one picture covers */
    float bumps;                   /* strength of its normals; 0 = 1 */
    float soak;                    /* 0..1: how dark the waves leave it */
    float grass;                   /* 0..1: how much grass grows on it */
    uint32_t flags;                /* SU_OUTDOOR_LAYER_* */
    uint32_t reserved;             /* 0 */
} SuOutdoorLayer;
typedef struct SuOutdoorGround {
    uint32_t struct_size;
    uint32_t points;
    float spacing;
    const float *height;
    const float *shore;            /* metres to the shoreline: positive on land, negative at sea; NULL: no sea */
    uint32_t map_size;             /* side of the maps below, which cover the whole region */
    const uint8_t *shares0;        /* RGBA: share of layers 0 to 3 */
    const uint8_t *shares1;        /* RGBA: share of layers 4 to 7; may be NULL with four layers or fewer */
    const uint8_t *shade;          /* RGBA: open sky at the ground, height of the canopy (255 = 40 m), its cover, spare;
                                    * NULL: open land */
    const SuAssetPak *pak;         /* the layers' pictures: all of one size and format per kind */
    uint32_t layer_count;          /* 1..SU_OUTDOOR_LAYERS */
    uint32_t slope_layer;          /* takes over by itself where the ground is steep; SU_OUTDOOR_NO_LAYER: none */
    SuOutdoorLayer layers[SU_OUTDOOR_LAYERS];
    float grass_color[3];          /* linear; all 0 = a green meadow */
    float dry_grass_color[3];      /* of the dry blades in between; all 0 = straw */
    float grass_height;            /* m, of the tallest blades; 0 = 0.8 */
    float edge_hills;              /* m: how high the land outside of the region rises; 0 = it goes on level */
    float water_level;
    float swell[2];                /* where the long waves run to, unit; 0 0 = +x */
    float water_absorption[3];     /* share of red, green, blue lost per metre of water, 1/m; all 0 = clear coastal water */
    float water_color[3];          /* linear, what deep water sends back; all 0 = grey green */
} SuOutdoorGround;
uint32_t su_outdoor_ground(SuOutdoor *o, const SuOutdoorGround *g);

#define SU_OUTDOOR_NO_SHADOW 0x1u
#define SU_OUTDOOR_HIDDEN 0x2u
typedef struct SuOutdoorInstance {
    SuQuatf rot;
    float pos[3];                  /* region space, metres */
    float scale;
    uint32_t model;
    uint32_t tint;                 /* 0xAABBGGRR, sRGB; 0xFFFFFFFF leaves the colours alone */
    float seed;                    /* 0..1, varies the wind's timing and a plant's colour */
    uint32_t flags;
} SuOutdoorInstance;
/* Replaces everything that stands still. */
uint32_t su_outdoor_place(SuOutdoor *o, const SuOutdoorInstance *instances, uint32_t count);

typedef struct SuOutdoorFigure {
    SuOutdoorInstance at;          /* its model has weights */
    uint32_t first_bone;           /* into SuOutdoorFrame.bones, in bones */
    uint32_t reserved;
} SuOutdoorFigure;

typedef struct SuOutdoorLight {
    float pos[3];
    float radius;
    float color[3];                /* linear, candela-like */
    float reserved;
} SuOutdoorLight;
#define SU_OUTDOOR_MAX_LIGHTS 32u  /* the nearest are kept */

#define SU_PUFF_SMOKE 0u
#define SU_PUFF_FLAME 1u
#define SU_PUFF_SPRAY 2u
#define SU_PUFF_RAIN 3u
#define SU_PUFF_SPARK 4u
#define SU_PUFF_BEAM 5u            /* a glowing line from pos to pos + color[0..2]; color[3] is its brightness */
typedef struct SuOutdoorPuff {
    float pos[3];
    float size;                    /* half its width */
    float color[4];                /* linear; alpha = how dense */
    float kind;                    /* SU_PUFF_* */
    float seed;
    float age;                     /* 0..1 */
    float stretch;                 /* height over width */
} SuOutdoorPuff;
#define SU_OUTDOOR_MAX_PUFFS 8192u

typedef struct SuOutdoorFrame {
    uint32_t struct_size;
    uint32_t reset;                /* 1 after a jump: the picture's brightness adapts at once, the sky is made anew */
    SuWorldPos origin;             /* of the region */
    double time_s;                 /* drives waves, wind and clouds; hosts that share it see the same sea */
    float dt_s;                    /* since the last frame */
    float sun_dir[3];              /* towards the sun, unit */
    float sun_strength;            /* 0 = 20 */
    float moon_dir[3];
    float moon_strength;           /* 0 = none */
    float cloud;                   /* 0..1 */
    float wind[2];                 /* direction, unit */
    float wind_strength;           /* 0..1 */
    float storm;                   /* 0..1: the storm is overhead */
    float rain;                    /* 0..1: how wet everything is */
    float fog;                     /* haze at sea level, 1/m; 0 = 0.00035 */
    float fog_height;              /* it thins to a third over this height, m; 0 = 90 */
    float storm_dir[2];            /* towards a storm out at sea */
    float storm_far;               /* 0..1 */
    float flash;                   /* lightning, 0..1 */
    float wave_height;             /* 1 = a fresh breeze */
    float surf_height;             /* m, of the rollers at the beach */
    float exposure;                /* 0 = 1 */
    float grass_reach;             /* m; 0 = 70 (30 with SU_OUTDOOR_LOW), negative = none */
    float shadow_reach;            /* m; 0 = 420 (160 with SU_OUTDOOR_LOW) */
    const SuOutdoorInstance *objects; /* things that move or change */
    uint32_t object_count;
    uint32_t figure_count;
    const SuOutdoorFigure *figures;
    const float *bones;            /* 12 floats each: three rows of the matrix from bind pose to pose, model space */
    uint32_t bone_count;
    uint32_t light_count;
    const SuOutdoorLight *lights;
    const SuOutdoorPuff *puffs;    /* back to front */
    uint32_t puff_count;
} SuOutdoorFrame;

/* Height of the swell at a place of the region, over the still level, for things that float. The two longest wave layers
 * at the scale of the last frame, without the beach's rollers. */
float su_outdoor_sea_height(const SuOutdoor *o, float x, float z, double time_s);

typedef struct SuOutdoorStats {
    uint32_t width, height;        /* of the 3D picture */
    uint32_t samples;
    uint32_t instances;            /* standing still + moving */
    uint32_t draws;                /* draw records the GPU chooses from */
    uint32_t ground_squares, sea_squares;
    uint32_t figures;
    uint32_t shadow_maps;          /* redrawn in the last frame */
    double cpu_ms;                 /* recording */
    /* GPU time of a recent frame per step, -1 without timestamps */
    double gpu_prepare_ms;         /* waves, sky, culling, bones */
    double gpu_shadow_ms;
    double gpu_solid_ms;
    double gpu_contact_ms;         /* contact shadows */
    double gpu_sea_ms;             /* sea and effects */
    double gpu_finish_ms;
    double gpu_total_ms;
} SuOutdoorStats;
uint32_t su_outdoor_stats(const SuOutdoor *o, SuOutdoorStats *out);
const char *su_outdoor_last_error(const SuOutdoor *o);

#ifdef __cplusplus
}
#endif

#endif
