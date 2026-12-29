/* Internal state of sutekh/outdoor.h: su_outdoor.c (creation, pools, packs, ground), su_outdoor_frame.c (one frame). */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#ifndef SU_OUTDOOR_INT_H
#define SU_OUTDOOR_INT_H

#include "render/su_render_vk_int.h"
#include "sutekh/outdoor.h"

#define OD_CASCADES 4u
#define OD_VIEWS (1u + OD_CASCADES)
#define OD_CLASSES 3u          /* 0 solid, 1 solid seen from both sides, 2 cut-out */
#define OD_MAX_DRAWS 4096u     /* 12 bits of a visible entry */
#define OD_MAX_MESHES 1024u
#define OD_MAX_MATERIALS 2048u
#define OD_MAX_FIGURES 256u
#define OD_MAX_FIGURE_DRAWS 4096u
#define OD_MAX_BONES 24576u
#define OD_MAX_GROUND_NODES 4096u  /* over all views */
#define OD_MAX_SEA_NODES 1024u
#define OD_GROUND_LEAF 64.0f
#define OD_GROUND_REACH 2.875f /* a square of side s is used up to this many s away (terrain.glsl) */
#define OD_SEA_LEAF 16.0f
#define OD_MAX_MOVING 16384u
#define OD_STAMPS 8u
#define OD_SKIES 3u            /* two shown, blended, and one in the making */
#define OD_BLOOM 6u
#define OD_WAVE_SIZE 256u
#define OD_WAVE_LAYERS 3u
#define OD_WAVES 24u
#define OD_GLOBAL_BINDINGS 21u
#define OD_PASS_BUFFERS 6u     /* bindings 0..5 of set 1 */
#define OD_PASS_IMAGES 4u      /* 6..9 */
#define OD_PASS_TEXTURES 4u    /* 10..13 */

typedef struct OdImage {
    VkImage img;
    VkDeviceMemory mem;
    VkImageView view;          /* everything */
    VkImageView level[14];     /* one level each (storage), when asked for */
    VkFormat format;
    uint32_t w, h, d, layers, levels;
} OdImage;

typedef struct OdVertex {
    float pos[3];
    uint32_t normal;           /* A2B10G10R10 snorm */
    uint32_t tangent;          /* same, the top two bits hold the bitangent's sign */
    float uv[2];
    uint32_t color;
} OdVertex;
_Static_assert(sizeof(OdVertex) == 32u, "outdoor vertex");

typedef struct OdMaterial {    /* common.glsl, struct Material */
    float color[4];
    uint32_t albedo, normal, arm, flags;
    float rough, metal, normal_scale, cutoff;
    float emissive[4];
} OdMaterial;
_Static_assert(sizeof(OdMaterial) == 64u, "outdoor material");

typedef struct OdDraw {        /* common.glsl, struct Draw */
    uint32_t material, lod;
    float near_size, far_size;
    float sphere[4];
} OdDraw;
_Static_assert(sizeof(OdDraw) == 32u, "outdoor draw");

typedef struct OdMeshGpu {     /* cull.comp, struct Mesh */
    float sphere[4];
    float lod_size[4];
    uint32_t first_draw[OD_CLASSES][4]; /* by level */
    uint32_t draw_count[4];    /* by level: 8 bits per class */
    uint32_t lods, flags;
    float min_size, shadow_min;
} OdMeshGpu;
_Static_assert(sizeof(OdMeshGpu) == 112u, "outdoor mesh");

typedef struct OdInst {        /* common.glsl, struct Inst */
    float rot[4];
    float pos[3];
    float scale;
    uint32_t mesh, tint;
    float seed;
    uint32_t flags;
} OdInst;
_Static_assert(sizeof(OdInst) == 48u && sizeof(SuOutdoorInstance) == 48u, "outdoor instance");

typedef struct OdSub {
    uint32_t first_index, index_count, material, cls;
} OdSub;

typedef struct OdLod {
    uint32_t first_vertex, vertex_count;
    uint32_t first_sub, sub_count;
    uint32_t first_weight;     /* relative to the mesh's weights */
} OdLod;

typedef struct OdMesh {
    int used;                  /* placed or drawn at least once: has draw records */
    uint64_t id;
    OdLod lod[SU_ASSET_MAX_LODS];
    float lod_size[4];
    uint32_t lods;
    float sphere[4];
    float min_size, shadow_min;
    uint32_t weights;          /* first entry in the weight pool, or UINT32_MAX */
    uint32_t static_count;     /* placed instances */
} OdMesh;

typedef struct OdDrawRef {     /* CPU side of a draw record */
    uint32_t mesh, lod, sub;
} OdDrawRef;

typedef struct OdGlobals {     /* common.glsl, Globals */
    float vp[16], inv_vp[16];
    float cam[4], view[4], fwd[4], light[4], sun[4], moon[4], wind[4], fog[4], ground[4], water[4], wave_len[4], storm[4], sky[4],
        shadow[4];
    float shadow_vp[OD_CASCADES][16];
    float shadow_size[4];
    float lights[SU_OUTDOOR_MAX_LIGHTS * 2u][4];
    float layer[SU_OUTDOOR_LAYERS][4];
    float grass[4], dry_grass[4], absorb[4], deep[4];
    uint32_t count[4];
} OdGlobals;

typedef struct OdSpare {       /* one frame in flight */
    Buffer ubo;
    Buffer stage;              /* instances, draw commands, visible entries and bones of the frame, copied on the GPU */
    Buffer ground_nodes, sea_nodes;
    Buffer puffs;
    VkQueryPool stamps;
    int stamped;
    VkDescriptorSet global, over;
} OdSpare;

enum { /* pass sets */
    OD_SET_CULL, OD_SET_SKIN, OD_SET_GRASS, OD_SET_WAVES, OD_SET_NOISE, OD_SET_TRANS, OD_SET_SKY0,
    OD_SET_LIGHT = OD_SET_SKY0 + OD_SKIES,
    OD_SET_AO, OD_SET_EXPOSE, OD_SET_BLOOM_DOWN, OD_SET_BLOOM_UP = OD_SET_BLOOM_DOWN + OD_BLOOM, OD_SET_COUNT = OD_SET_BLOOM_UP + OD_BLOOM
};

enum {
    OD_CS_CULL, OD_CS_SKIN, OD_CS_GRASS, OD_CS_WAVES, OD_CS_NOISE, OD_CS_TRANS, OD_CS_SKY, OD_CS_LIGHT, OD_CS_AO, OD_CS_BLOOM,
    OD_CS_EXPOSE, OD_CS_COUNT
};

enum {
    OD_PIPE_MESH, OD_PIPE_MESH_2S, OD_PIPE_CUTOUT, OD_PIPE_GROUND, OD_PIPE_GRASS, OD_PIPE_SKY, OD_PIPE_UNDER, OD_PIPE_SEA, OD_PIPE_FX,
    OD_PIPE_SHADOW, OD_PIPE_SHADOW_2S, OD_PIPE_SHADOW_CUT, OD_PIPE_SHADOW_GROUND, OD_PIPE_FINAL, OD_PIPE_CUTOUT_DEPTH, OD_PIPE_COUNT
};

typedef struct OdBlock {       /* textures share blocks of device memory */
    VkDeviceMemory mem;
    VkDeviceSize size, used;
    uint32_t type;
} OdBlock;

typedef struct OdRun { uint32_t first, count; } OdRun;

typedef struct OdPlan {        /* what od_prepare decided, for od_record */
    uint32_t moving, figures;  /* objects, then figures, after the placed instances */
    uint32_t bones;
    uint32_t views;            /* bit 0 camera, bit 1 + c cascade c */
    float plane[OD_VIEWS][5][4];
    OdRun fig[OD_VIEWS][OD_CLASSES]; /* in the figures' draw commands */
    uint32_t fig_cmds;
    struct { uint32_t src, dst, count, bone, first_weight; } skin[OD_MAX_FIGURES];
    uint32_t skins;
    OdRun ground[OD_VIEWS];
    uint32_t sea_nodes, puffs;
    uint32_t sky_first, sky_rows;
    int sky_all;
    uint32_t grass_squares;
    float grass_corner[1024][2];
    float grass_reach;
    float dt;
    int reset;
} OdPlan;

struct SuOutdoor {
    SuRenderer *r;
    SuOutdoorDesc desc;
    int low;
    VkSampleCountFlagBits samples;
    char error[256];
    /* pools */
    Buffer vb, ib, weights, insts, draws, visible, materials, meshes_gpu, cmds, light_state, blades, grass_cmd, bones, waves;
    uint32_t vertex_count, index_count, weight_count, texture_count, material_count;
    OdMesh *meshes;
    uint32_t mesh_count;
    OdSub *subs;
    uint32_t sub_count, sub_cap;
    OdMaterial *mats;
    uint64_t *mat_ids;
    uint64_t *tex_ids;
    OdImage *textures;
    OdBlock *blocks;
    uint32_t block_count;
    int mats_dirty;
    /* placed */
    SuOutdoorInstance *placed;
    uint32_t placed_count;
    int layout_dirty;          /* draws, meshes_gpu and instances must be written again */
    OdDraw *draw_table;
    OdDrawRef *draw_refs;
    uint32_t draw_count;
    uint32_t class_first[OD_CLASSES + 1u];
    uint32_t *mesh_dynamic;    /* this frame's objects per mesh */
    /* ground */
    int has_ground, has_sea;
    float half, spacing, water_level;
    uint32_t points;
    uint32_t layer_bits;       /* Globals.count.w */
    float layer[SU_OUTDOOR_LAYERS][4];
    float grass[4], dry_grass[4], absorb[4], deep[4]; /* as in Globals */
    float *height;
    float *node_lo, *node_hi;  /* heights of squares of OD_GROUND_LEAF */
    float outside_lo, outside_hi; /* of the land and the sea floor past the region's edge, see terrain.glsl */
    uint32_t node_side;
    OdImage img_height, img_shares0, img_shares1, img_shade, img_albedo, img_detail;
    Buffer grid_ib;            /* u16: 33 x 33 ground square, then the sea's */
    uint32_t sea_cells, sea_first, sea_indices;
    /* made on the GPU */
    OdImage noise, block, trans, sky[OD_SKIES], wave_d, wave_n;
    uint32_t sky_levels;
    uint32_t sky_row;          /* next row of the map in the making */
    uint32_t sky_at;           /* sky[sky_at] older, + 1 newer, + 2 in the making (mod OD_SKIES) */
    int sky_ready;
    double sky_time[OD_SKIES];
    int made_static;
    float wave_len[4];
    float wave_list[OD_WAVE_LAYERS * OD_WAVES * 2u][4];
    /* targets */
    uint32_t out_w, out_h, w, h;
    OdImage ms_color, ms_depth, scene, depth, over_depth, hdr, ao, bloom[OD_BLOOM];
    VkFramebuffer fb_solid, fb_over;
    OdImage shadow;
    VkImageView shadow_layer[OD_CASCADES];
    VkFramebuffer shadow_fb[OD_CASCADES];
    uint32_t cascades, shadow_size;
    float cascade_vp[OD_CASCADES][16];  /* at the time it was drawn */
    float cascade_cam[OD_CASCADES][3];
    float cascade_texel[OD_CASCADES];
    float cascade_reach[OD_CASCADES];
    float cascade_light[OD_CASCADES][3];
    int cascade_drawn[OD_CASCADES];
    /* pipelines */
    VkRenderPass solid_pass, over_pass, shadow_pass;
    VkDescriptorSetLayout global_dsl, pass_dsl, input_dsl;
    VkPipelineLayout draw_layout, compute_layout;
    VkDescriptorPool pool, bind_pool;
    VkDescriptorSet pass_set[OD_SET_COUNT];
    VkDescriptorSet final_set;
    VkPipeline cs[OD_CS_COUNT];
    VkPipeline pipe[OD_PIPE_COUNT];
    VkSampler repeat, clamp, nearest, compare;
    OdSpare spare[FRAMES_IN_FLIGHT];
    uint64_t frames;
    OdPlan plan;
    OdGlobals now;
    VkFormat hdr_format, depth_format;
    VkDeviceSize off_cmds, off_visible, off_bones, off_grass; /* sections of OdSpare.stage, after the instances */
    uint32_t visible_room;     /* entries of o->visible for culled instances */
    uint32_t blade_cap;
    float last_wave_height;
    SuOutdoorStats stats;
};

/* su_outdoor.c */
uint32_t od_fail(SuOutdoor *o, uint32_t code, const char *fmt, ...);
uint32_t od_targets(SuOutdoor *o);
uint32_t od_layout(SuOutdoor *o);
/* su_outdoor_frame.c, called by the renderer in this order. od_prepare does the CPU's part once the slot's last frame
 * is finished; od_record fills cmd outside any render pass; od_finish binds the last step inside the output pass, which
 * the renderer draws with one triangle; od_end follows that pass. */
uint32_t od_prepare(SuOutdoor *o, uint32_t slot, const SuRenderFrameDesc *frame);
void od_record(SuOutdoor *o, uint32_t slot, VkCommandBuffer cmd);
void od_finish(SuOutdoor *o, uint32_t slot, VkCommandBuffer cmd);
void od_end(SuOutdoor *o, uint32_t slot, VkCommandBuffer cmd);

#endif
