/* Sutekh assets (M5): cooked, hash-addressed resource packs, a glTF 2.0 importer that cooks them, and a background
 * loader.
 *
 * Pipeline
 *   source (.gltf / .glb with PNG, JPEG or KTX2 images)
 *     -> su_asset_cook_gltf (offline, or on the background loader; library su_asset_import, built when the pinned
 *        cgltf and stb_image are present: tools/bootstrap_asset_deps.py)
 *     -> pack bytes (format below; written to disk by tools such as examples/asset/asset_cook)
 *     -> su_asset_pak_open (library su_asset, always built, no third-party code): full validation, then zero-copy
 *        views of meshes, textures, materials, models and HUD fonts
 *     -> the renderer uploads them asynchronously (sutekh/render.h, su_render_upload_pak).
 *
 * Pack format, version 1 (all integers little-endian; floats IEEE-754 binary32):
 *   header, 64 bytes: magic "SUAPAK\0\1", u32 version, u32 entry_count, u64 total_size,
 *                     u8 content_sha256[32] (SHA-256 of every byte after the header), u64 reserved (0)
 *   entry table, entry_count x 64 bytes, sorted by id, ids unique and nonzero:
 *                     u64 id, u32 type, u32 type_version, u64 offset, u64 size, u8 sha256[32] (of the payload)
 *   payloads at 16-byte aligned offsets, in table order, not overlapping, inside total_size.
 * The pack is addressed by content_sha256 (su_asset_pak_digest); each resource by its stable id, which comes from
 * a name (su_asset_id), not from its content, so a re-cooked source keeps its ids while their hashes change, and by
 * its payload hash (content-addressed caching of single resources).
 * su_asset_pak_open checks everything above, the content hash (which covers every payload and the table), every
 * payload's internal layout (counts, ranges, index bounds, finite positions, mip sizes) and every cross-reference
 * (materials -> textures, meshes -> materials, models -> meshes); with SU_ASSET_PAK_VERIFY_ENTRIES also every
 * payload hash (a second pass over the bytes). A pack that opens is safe to hand to the renderer.
 *
 * Payload layouts (version 1 of each type) are the structs below, written as-is, except
 * HUD fonts, whose SUF1 byte layout is specified in docs/HUD_FONTS.md.
 *
 * Threading: a pack is immutable after open and may be read from any thread. The loader runs one worker thread. */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#ifndef SUTEKH_ASSET_H
#define SUTEKH_ASSET_H

#include <stddef.h>
#include <stdint.h>

#include "sutekh/status.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SU_ASSET_PAK_VERSION 1u

#define SU_ASSET_MESH 1u
#define SU_ASSET_TEXTURE 2u
#define SU_ASSET_MATERIAL 3u
#define SU_ASSET_MODEL 4u
#define SU_ASSET_HUD_FONT 5u
#define SU_ASSET_SKELETON 6u
#define SU_ASSET_CLIP 7u

/* Stable resource id of a name: the first 8 bytes (little-endian) of SHA-256("sutekh.asset.v1:" + name), with 0
 * mapped to 1 (0 means "none"). The importer names resources "<asset>/mesh/<mesh>", "<asset>/tex/<image>.<srgb|
 * linear>", "<asset>/mat/<material>", "<asset>/model", "<asset>/skeleton", "<asset>/anim/<animation>" (glTF names when
 * present and unique, else "#<index>"). */
uint64_t su_asset_id(const char *name);

/* ---- payload types ---- */

/* 56 bytes. Tangent w is the bitangent sign (glTF convention: bitangent = cross(normal, tangent.xyz) * w). */
typedef struct SuAssetVertex {
    float pos[3];
    float normal[3];
    float tangent[4];
    float uv0[2];
    float uv1[2];
} SuAssetVertex;

/* 32 bytes: a contiguous index range drawn with one material (a glTF primitive). */
typedef struct SuAssetSubmesh {
    uint32_t first_index;
    uint32_t index_count;
    uint64_t material;     /* material id, or 0 for the renderer's default material */
    float center[3];       /* bounding sphere of the range, mesh space */
    float radius;
} SuAssetSubmesh;

#define SU_ASSET_MESH_SKIN_VERSION 2u
#define SU_ASSET_MESH_FLAG_SKINNED 0x1u
#define SU_ASSET_MAX_JOINTS 256u

/* 64 bytes, followed by submesh_count SuAssetSubmesh, vertex_count SuAssetVertex, index_count u32,
 * and (when type_version == SU_ASSET_MESH_SKIN_VERSION) vertex_count SuAssetSkinVertex. */
typedef struct SuAssetMeshHeader {
    uint32_t vertex_count;
    uint32_t index_count;      /* a multiple of 3: triangle list, counter-clockwise front faces */
    uint32_t submesh_count;
    uint32_t flags;            /* 0 or SU_ASSET_MESH_FLAG_SKINNED */
    float aabb_min[3];
    float aabb_max[3];
    float center[3];           /* bounding sphere of the whole mesh */
    float radius;
    uint32_t joint_count;      /* 0 unless SU_ASSET_MESH_FLAG_SKINNED (1..SU_ASSET_MAX_JOINTS) */
    uint32_t reserved;
} SuAssetMeshHeader;

typedef struct SuAssetMeshView {
    uint64_t id;
    const SuAssetMeshHeader *header;
    const SuAssetSubmesh *submeshes;
    const SuAssetVertex *vertices;
    const uint32_t *indices;
} SuAssetMeshView;

/* Mesh type_version 3: same layout as version 1, with flags = SU_ASSET_MESH_FLAG_COLOR and vertex_count
 * SuAssetVertexColor records appended immediately after the indices. */
#define SU_ASSET_MESH_COLOR_VERSION 3u
#define SU_ASSET_MESH_FLAG_COLOR 0x2u

/* 16 bytes: linear RGBA per-vertex color (glTF COLOR_0). */
typedef struct SuAssetVertexColor {
    float rgba[4];
} SuAssetVertexColor;
/* 24 bytes: per-vertex skinning data for SU_ASSET_MESH type_version 2. */
typedef struct SuAssetSkinVertex {
    uint16_t joints[4];
    float weights[4];
} SuAssetSkinVertex;

typedef struct SuAssetSkinMeshView {
    uint64_t id;
    const SuAssetMeshHeader *header;
    const SuAssetSubmesh *submeshes;
    const SuAssetVertex *vertices;
    const uint32_t *indices;
    const SuAssetSkinVertex *skin;
} SuAssetSkinMeshView;

/* Texture formats. BCn are block-compressed 4x4 (BC1/BC4: 8 bytes per block, others 16): desktop GPUs. ASTC blocks
 * are 4x4 or 6x6 texels in 16 bytes: phone GPUs. */
#define SU_TEX_RGBA8_UNORM 1u
#define SU_TEX_RGBA8_SRGB 2u
#define SU_TEX_BC1_UNORM 3u
#define SU_TEX_BC1_SRGB 4u
#define SU_TEX_BC3_UNORM 5u
#define SU_TEX_BC3_SRGB 6u
#define SU_TEX_BC4_UNORM 7u
#define SU_TEX_BC5_UNORM 8u
#define SU_TEX_BC7_UNORM 9u
#define SU_TEX_BC7_SRGB 10u
#define SU_TEX_BC2_UNORM 11u       /* 16 bytes per block: 4-bit explicit alpha, then BC1 colour */
#define SU_TEX_BC2_SRGB 12u
#define SU_TEX_BC6H_UF16 13u       /* HDR, unsigned half-float RGB, 16 bytes per block */
#define SU_TEX_BC6H_SF16 14u       /* HDR, signed half-float RGB */
#define SU_TEX_RGBA16F 15u         /* 8 bytes per texel, linear half floats (BC6H fallback, HDR sprites) */
#define SU_TEX_ASTC_4X4_UNORM 16u  /* 8 bits per texel */
#define SU_TEX_ASTC_4X4_SRGB 17u
#define SU_TEX_ASTC_6X6_UNORM 18u  /* 3.56 bits per texel */
#define SU_TEX_ASTC_6X6_SRGB 19u
#define SU_TEX_ASTC_4X4_NORMAL 20u /* two channels, like BC5: the blocks hold x as luminance and y as alpha, each with
                                    * its own weights; the renderer samples it as (x, y, 0, 1) */
#define SU_TEX_FORMAT_COUNT 21u

#define SU_ASSET_MAX_MIPS 16u

/* 64 + 16 * mip_count bytes of header, then the mip data. */
typedef struct SuAssetTextureHeader {
    uint32_t width;
    uint32_t height;
    uint32_t format;           /* SU_TEX_* */
    uint32_t mip_count;        /* 1..16; level i is max(1, width >> i) x max(1, height >> i) */
    uint32_t flags;            /* SU_ASSET_TEX_FLAG_* */
    uint32_t reserved[11];
} SuAssetTextureHeader;
#define SU_ASSET_TEX_FLAG_NORMAL_MAP 0x1u

typedef struct SuAssetMip {
    uint64_t offset;           /* from the start of the payload */
    uint64_t size;
} SuAssetMip;

typedef struct SuAssetTextureView {
    uint64_t id;
    const SuAssetTextureHeader *header;
    const uint8_t *mip_data[SU_ASSET_MAX_MIPS];
    uint64_t mip_size[SU_ASSET_MAX_MIPS];
} SuAssetTextureView;

/* Block-compresses one RGBA8 image (bytes as stored: sRGB-encoded for the _SRGB formats) into SU_TEX_BC1_*,
 * SU_TEX_BC3_* (with alpha), SU_TEX_BC4_UNORM (red) or SU_TEX_BC5_UNORM (red and green); out holds
 * su_asset_texture_level_size(format, width, height) bytes. A simple encoder (principal-axis endpoints, one
 * least-squares refinement for colour), not a quality-tuned one. BC7 is not encoded. */
uint32_t su_asset_bc_encode(uint32_t format, const uint8_t *rgba, uint32_t width, uint32_t height, uint8_t *out);

/* The same for the ASTC formats: 6x6 is the usual choice for colour, 4x4 for fine detail, SU_TEX_ASTC_4X4_NORMAL for
 * normal maps (red and green are kept). Alpha is stored where a block has any that is not 255. One build
 * gives the same bytes for the same image. Offline work: a few seconds per million texels. */
uint32_t su_asset_astc_encode(uint32_t format, const uint8_t *rgba, uint32_t width, uint32_t height, uint8_t *out);

/* One ASTC block of any 2D size from 4x4 to 12x12 to RGBA8 (block_width * block_height * 4 bytes, rows first). The
 * whole LDR profile is read; HDR, reserved and malformed blocks give magenta, as on a GPU. srgb selects how an _SRGB
 * format rounds its colours; they stay sRGB-encoded. SU_E_INVALID_ARGUMENT for a NULL pointer or a bad size. */
uint32_t su_astc_decode_block(uint32_t block_width, uint32_t block_height, int srgb, const uint8_t block[16], uint8_t *out);

/* One level of any 8-bit format to RGBA8 (width * height * 4 bytes) with the channels a shader would sample; colours
 * of the _SRGB formats stay sRGB-encoded. SU_E_UNSUPPORTED_METHOD for the half-float formats (sutekh/dds.h has their
 * decoders). The renderer uses it when a device cannot sample a block format. */
uint32_t su_asset_texture_decode(uint32_t format, const uint8_t *data, uint32_t width, uint32_t height, uint8_t *rgba);

/* Bytes of one mip level of a format, or 0 for an unknown format. */
uint64_t su_asset_texture_level_size(uint32_t format, uint32_t width, uint32_t height);
/* Side of a format's blocks in texels: 1 (uncompressed), 4 or 6; 0 for an unknown format. */
uint32_t su_asset_texture_block(uint32_t format);
/* 1 for the _SRGB formats. */
int su_asset_texture_is_srgb(uint32_t format);
const char *su_asset_texture_format_name(uint32_t format);

#define SU_ASSET_ALPHA_OPAQUE 0u
#define SU_ASSET_ALPHA_MASK 1u
#define SU_ASSET_ALPHA_BLEND 2u

#define SU_ASSET_SLOT_BASE_COLOR 0u   /* sRGB */
#define SU_ASSET_SLOT_METAL_ROUGH 1u  /* linear; roughness in G, metallic in B (glTF) */
#define SU_ASSET_SLOT_NORMAL 2u       /* linear, tangent space */
#define SU_ASSET_SLOT_EMISSIVE 3u     /* sRGB */
#define SU_ASSET_SLOT_OCCLUSION 4u    /* linear, R */
#define SU_ASSET_SLOT_COUNT 5u

/* Texture slot info: bits 0-7 the UV set (0 or 1), bits 8-11 wrap S, bits 12-15 wrap T. */
#define SU_ASSET_WRAP_REPEAT 0u
#define SU_ASSET_WRAP_CLAMP 1u
#define SU_ASSET_WRAP_MIRROR 2u
#define SU_ASSET_TEX_INFO(uv, wrap_s, wrap_t) ((uint32_t)(uv) | ((uint32_t)(wrap_s) << 8) | ((uint32_t)(wrap_t) << 12))

/* 128 bytes. Metallic-roughness PBR (glTF core plus KHR_materials_emissive_strength). */
typedef struct SuAssetMaterial {
    float base_color[4];       /* linear RGBA factor */
    float emissive[3];         /* linear RGB factor */
    float emissive_strength;   /* multiplier (1 without the extension) */
    float metallic;
    float roughness;
    float normal_scale;
    float occlusion_strength;
    float alpha_cutoff;        /* SU_ASSET_ALPHA_MASK */
    uint32_t alpha_mode;       /* SU_ASSET_ALPHA_* */
    uint32_t double_sided;
    uint32_t unlit;            /* KHR_materials_unlit */
    uint64_t texture[SU_ASSET_SLOT_COUNT];   /* texture ids, 0 = none */
    uint32_t tex_info[SU_ASSET_SLOT_COUNT];  /* SU_ASSET_TEX_INFO */
    uint32_t reserved[1];
} SuAssetMaterial;

/* Default factors: white, no emission, metallic 1, roughness 1 (the glTF defaults), opaque. */
void su_asset_material_default(SuAssetMaterial *m);

/* ---- layered paint material (optional second material model) ----
 *
 * A material entry of type_version 2 is a SuAssetMaterial followed by a SuAssetPaint. The first 128 bytes keep
 * their glTF meaning where the paint model uses them (see render.h for the exact shading and blend):
 *   base_color     multiplies the albedo map (rgb) and its alpha
 *   metallic       multiplies the metalness read from the material map (map absent or channel NONE: the value)
 *   roughness      multiplies the roughness read from the roughness map (same rule)
 *   normal_scale   scales the tangent-space x/y of the normal map
 *   occlusion_strength  blend of the AO map into ambient light: ao = mix(1, map, strength)
 *   emissive, emissive_strength   the base glow colour (linear RGB) and intensity: glow = glow map x colour x intensity
 *   alpha_*, double_sided   as for PBR (unlit is ignored)
 * Its texture[] / tex_info[] are unused (zero); the paint model has its own eight slots below.
 * A version 1 material is plain PBR-lite, exactly as before; a pack of only version 1 materials is unchanged. */

/* Paint texture slots. Colour space is part of the slot and is checked: SRGB slots take *_SRGB texture formats,
 * LINEAR slots take the others (BC4, BC5 and ASTC_4X4_NORMAL included). A texture of the wrong kind makes the material (and a pack
 * containing it) invalid. The glow slot takes either: its format chooses an sRGB colour map or a linear mask. */
#define SU_PAINT_SLOT_ALBEDO 0u     /* sRGB   rgb albedo, a coverage */
#define SU_PAINT_SLOT_NORMAL 1u     /* linear two-channel tangent-space normal (BC5 style: r = x, g = y, z rebuilt) */
#define SU_PAINT_SLOT_ROUGHNESS 2u  /* linear one channel, selected by channel[SU_PAINT_CH_ROUGHNESS] */
#define SU_PAINT_SLOT_MATERIAL 3u   /* linear, channels meant by channel[SU_PAINT_CH_METAL] and [SU_PAINT_CH_SPECULAR] */
#define SU_PAINT_SLOT_MASK 4u       /* linear, r g b a = weight of layer 0 1 2 3 */
#define SU_PAINT_SLOT_GLOW 5u       /* sRGB rgb glow map, or linear: a one-channel glow mask (BC4 style), selected by
                                     * channel[SU_PAINT_CH_GLOW] (see render.h) */
#define SU_PAINT_SLOT_DIRT 6u       /* linear one channel, selected by channel[SU_PAINT_CH_DIRT] */
#define SU_PAINT_SLOT_AO 7u         /* linear one channel, selected by channel[SU_PAINT_CH_AO] */
#define SU_PAINT_SLOT_COUNT 8u

/* Which texel channel a one-channel input reads: 0 r, 1 g, 2 b, 3 a; SU_PAINT_CH_NONE: do not read the map. */
#define SU_PAINT_CH_ROUGHNESS 0u
#define SU_PAINT_CH_METAL 1u
#define SU_PAINT_CH_SPECULAR 2u
#define SU_PAINT_CH_DIRT 3u
#define SU_PAINT_CH_AO 4u
#define SU_PAINT_CH_GLOW 5u          /* used only when the glow slot holds a linear texture (a mask); default 0 = r */
#define SU_PAINT_CH_COUNT 6u
#define SU_PAINT_CH_NONE 4u

#define SU_PAINT_MAX_LAYERS 4u
#define SU_PAINT_LAYER_MULTIPLY 0x1u     /* blend: multiply instead of lerp (see render.h) */
#define SU_PAINT_LAYER_GLOW_TINT 0x2u    /* the layer recolours the glow it covers with glow_color x glow_strength */
#define SU_PAINT_LAYER_TINT 0x4u         /* blend: tint the raw albedo map by the layer colour (see render.h); not with MULTIPLY */

/* 48 bytes. Layer k is driven by channel k of the mask map. */
typedef struct SuAssetPaintLayer {
    float color[3];            /* linear RGB */
    float roughness;           /* 0..1 */
    float metallic;            /* 0..1 */
    float opacity;             /* scales the mask weight, 0..1 */
    float glow_color[3];       /* linear RGB, used with SU_PAINT_LAYER_GLOW_TINT */
    float glow_strength;       /* >= 0 */
    uint32_t flags;            /* SU_PAINT_LAYER_* */
    uint32_t reserved;
} SuAssetPaintLayer;

/* 336 bytes. */
typedef struct SuAssetPaint {
    uint64_t texture[SU_PAINT_SLOT_COUNT];   /* texture ids, 0 = none (a neutral default is used, see render.h) */
    uint32_t tex_info[SU_PAINT_SLOT_COUNT];  /* SU_ASSET_TEX_INFO */
    uint32_t layer_count;      /* 0..4; layers 0..layer_count-1 exist */
    uint8_t layer_order[4];    /* application order: entry i is the layer applied i-th; a permutation of 0..layer_count-1 */
    uint8_t channel[8];        /* SU_PAINT_CH_* index -> 0..3 or SU_PAINT_CH_NONE */
    float specular;            /* dielectric specular scale: F0 = 0.08 * specular * map (0.5 = the usual 0.04) */
    float dirt_amount;         /* 0..1, scales the dirt map (no map: uniform dirt) */
    float dirt_darken;         /* 0..1, albedo *= 1 - dirt * darken */
    float dirt_roughen;        /* 0..1, roughness = mix(roughness, 1, dirt * roughen) */
    uint32_t reserved[4];
    SuAssetPaintLayer layer[SU_PAINT_MAX_LAYERS];
} SuAssetPaint;

/* Zero layers, identity order, channels: roughness r, metal r, specular none (constant), dirt r, ao r, glow r; specular 0.5,
 * dirt amount 0 (darken 0.6, roughen 0.5). Layer defaults: white, roughness 1, metallic 0, opacity 1, lerp. */
void su_asset_paint_default(SuAssetPaint *p);

/* ---- stylized / toon material (optional third material model) ----
 *
 * A material entry of type_version 3 is a SuAssetMaterial followed by a SuAssetToon. The first 128 bytes supply
 * base_color, emissive/emissive_strength, normal_scale, occlusion_strength, alpha_*, double_sided, unlit,
 * texture[0..4] (slot 1 metal/roughness unused), and tex_info[0..4]. */
#define SU_ASSET_MATERIAL_TOON_VERSION 3u
#define SU_TOON_HALF_LAMBERT 0x1u
#define SU_TOON_USE_VERTEX_COLOR 0x2u
#define SU_TOON_RIM_LIT_MASK 0x4u

/* 112 bytes. */
typedef struct SuAssetToon {
    float uv_scale[2];          /* default 1, 1 */
    float uv_offset[2];         /* default 0, 0 */
    float uv_rotation;          /* radians, default 0 */
    uint32_t reserved0;         /* must be zero */
    float shadow_color[3];      /* default 0.35, 0.35, 0.45 */
    float shade_threshold;      /* [-1, 1], default 0 */
    float shade_softness;       /* >= 0, default 0.05 */
    uint32_t diffuse_bands;     /* 1..8, default 1 */
    float specular_color[3];    /* default 1, 1, 1 */
    float specular_threshold;   /* 0..1, default 0.9 */
    float specular_softness;    /* >= 0, default 0.02 */
    float specular_intensity;   /* >= 0, default 0 */
    float glossiness;           /* >= 1, default 32 */
    float rim_color[3];         /* default 1, 1, 1 */
    float rim_power;            /* > 0, default 3 */
    float rim_intensity;        /* >= 0, default 0 */
    uint32_t flags;             /* SU_TOON_* */
    uint32_t reserved[3];       /* must be zero */
} SuAssetToon;

void su_asset_toon_default(SuAssetToon *t);

#define SU_ASSET_MAX_LODS 4u

/* 128 bytes: a placed mesh. lod_mesh[0] is the full-detail mesh; lod_mesh[i] is used while the object's projected
 * bounding-sphere diameter is below lod_screen[i] of the viewport height (lod_screen strictly decreasing, in (0, 1];
 * lod_screen[0] is unused and 1). */
typedef struct SuAssetModelNode {
    float transform[16];       /* model space from mesh space, column-major */
    uint64_t lod_mesh[SU_ASSET_MAX_LODS];
    float lod_screen[SU_ASSET_MAX_LODS];
    uint32_t lod_count;        /* 1..4 */
    uint32_t name_hash;        /* low 32 bits of su_asset_id(node name), for lookups by the host; 0 if unnamed */
    uint32_t reserved[2];
} SuAssetModelNode;

/* 64 bytes, followed by node_count SuAssetModelNode. */
typedef struct SuAssetModelHeader {
    uint32_t node_count;
    uint32_t flags;
    float center[3];           /* bounding sphere of every node's LOD 0, model space */
    float radius;
    float aabb_min[3];
    float aabb_max[3];
    uint32_t reserved[4];
} SuAssetModelHeader;

typedef struct SuAssetModelView {
    uint64_t id;
    const SuAssetModelHeader *header;
    const SuAssetModelNode *nodes;
} SuAssetModelView;

/* ---- skeletons and clips (sutekh/anim.h plays them) ----
 *
 * A skeleton is a hierarchy of joints and a list of binds. The skin stream of a mesh (SuAssetSkinVertex.joints) names
 * binds, and so do the matrices of SuRenderFrameDesc.skin_matrices: matrix k is the joint's model-space matrix times
 * bind k's inverse. Skinned meshes are stored where the bind pose puts them in model space, so a model without joint
 * matrices is drawn in its bind pose. */
#define SU_ASSET_NO_JOINT 0xFFFFFFFFu

/* 40 bytes: a joint relative to its parent (or to the model, without one). Rotation x, y, z, w. */
typedef struct SuAssetJointPose {
    float translation[3];
    float rotation[4];
    float scale[3];
} SuAssetJointPose;

/* 48 bytes. */
typedef struct SuAssetJoint {
    uint32_t parent;           /* an earlier joint, or SU_ASSET_NO_JOINT */
    uint32_t name_hash;        /* low 32 bits of su_asset_id(node name), 0 if unnamed */
    SuAssetJointPose rest;     /* where the joint is when no clip moves it */
} SuAssetJoint;

/* 80 bytes. */
typedef struct SuAssetBind {
    uint32_t joint;
    uint32_t reserved[3];      /* zero */
    float inverse[16];         /* from model space to the joint's space in the bind pose, column-major */
} SuAssetBind;

/* 32 bytes, followed by joint_count SuAssetJoint and bind_count SuAssetBind. */
typedef struct SuAssetSkeletonHeader {
    uint32_t joint_count;      /* 1..SU_ASSET_MAX_JOINTS */
    uint32_t bind_count;       /* 0..SU_ASSET_MAX_JOINTS */
    uint32_t root;             /* the joint that carries the figure through the world (root motion) */
    uint32_t reserved[5];      /* zero */
} SuAssetSkeletonHeader;

typedef struct SuAssetSkeletonView {
    uint64_t id;
    const SuAssetSkeletonHeader *header;
    const SuAssetJoint *joints;
    const SuAssetBind *binds;
} SuAssetSkeletonView;

#define SU_ASSET_CLIP_ROTATES 0x1u
#define SU_ASSET_CLIP_MOVES 0x2u
#define SU_ASSET_CLIP_SCALES 0x4u

/* 16 bytes: where a joint's keys start. A set bit in animated means frame_count keys, a clear one a single key. */
typedef struct SuAssetClipTrack {
    uint32_t rotation, translation, scale;
    uint32_t animated;         /* SU_ASSET_CLIP_ROTATES, _MOVES, _SCALES */
} SuAssetClipTrack;

/* 8 bytes: a named moment (a foot touches the ground, a blade reaches its target). */
typedef struct SuAssetClipEvent {
    float seconds;             /* 0..duration, in rising order */
    uint32_t name_hash;        /* low 32 bits of su_asset_id(name) */
} SuAssetClipEvent;

/* 64 bytes, followed by joint_count SuAssetClipTrack, rotation_count x 4 int16 (x, y, z, w, 32767 = 1; the shorter way
 * from key to key), translation_count x 3 float, scale_count x 3 float and event_count SuAssetClipEvent. Key i of an
 * animated track is at i * duration / (frame_count - 1). */
typedef struct SuAssetClipHeader {
    uint64_t skeleton;         /* the skeleton it was made for; may be in another pack */
    float duration;            /* seconds, >= 0 */
    uint32_t frame_count;      /* >= 1; >= 2 when the duration is not 0 */
    uint32_t joint_count;      /* that of the skeleton */
    uint32_t rotation_count;
    uint32_t translation_count;
    uint32_t scale_count;
    uint32_t event_count;
    uint32_t name_hash;        /* low 32 bits of su_asset_id(animation name), 0 if unnamed */
    uint32_t reserved[6];      /* zero */
} SuAssetClipHeader;

typedef struct SuAssetClipView {
    uint64_t id;
    const SuAssetClipHeader *header;
    const SuAssetClipTrack *tracks;
    const int16_t *rotations;
    const float *translations;
    const float *scales;
    const SuAssetClipEvent *events;
} SuAssetClipView;

/* ---- reading packs ---- */

typedef struct SuAssetPak SuAssetPak;
struct SuHudFont;

typedef struct SuAssetEntry {
    uint64_t id;
    uint32_t type;
    uint32_t type_version;
    uint64_t offset;
    uint64_t size;
    uint8_t sha256[32];
} SuAssetEntry;

/* Validates a pack (see above) and returns a handle. The bytes are copied into an owned 16-byte aligned buffer
 * unless flags has SU_ASSET_PAK_BORROW, in which case they must stay valid and unchanged until close and be 16-byte
 * aligned. Status: SU_E_PARSE (malformed, or a hash differs; message says which), SU_E_RESOURCE_LIMIT
 * (allocation), SU_E_INVALID_ARGUMENT. message (optional) is 256 bytes. */
#define SU_ASSET_PAK_BORROW 0x1u
#define SU_ASSET_PAK_VERIFY_ENTRIES 0x2u
uint32_t su_asset_pak_open(const void *bytes, size_t len, uint32_t flags, SuAssetPak **out, char message[256]);
/* Reads a whole file and opens it (owned copy). SU_E_IO when the file cannot be read. */
uint32_t su_asset_pak_open_file(const char *path, SuAssetPak **out, char message[256]);
void su_asset_pak_close(SuAssetPak *pak);

uint32_t su_asset_pak_entry_count(const SuAssetPak *pak);
uint32_t su_asset_pak_entry(const SuAssetPak *pak, uint32_t index, SuAssetEntry *out);
/* Index of id in the table; SU_E_INVALID_ARGUMENT when absent or of another type. type 0 matches any type.
 * The typed accessors below return the same status for an unknown id. */
uint32_t su_asset_pak_find(const SuAssetPak *pak, uint64_t id, uint32_t type, uint32_t *index);
void su_asset_pak_digest(const SuAssetPak *pak, uint8_t sha256[32]);
const uint8_t *su_asset_pak_bytes(const SuAssetPak *pak, size_t *len);

uint32_t su_asset_pak_mesh(const SuAssetPak *pak, uint64_t id, SuAssetMeshView *out);
/* Per-vertex colors of a mesh entry of type_version SU_ASSET_MESH_COLOR_VERSION (SU_E_INVALID_ARGUMENT for v1 or unknown id). */
uint32_t su_asset_pak_mesh_colors(const SuAssetPak *pak, uint64_t id, const SuAssetVertexColor **out);
uint32_t su_asset_pak_mesh_skin(const SuAssetPak *pak, uint64_t id, SuAssetSkinMeshView *out);
uint32_t su_asset_pak_texture(const SuAssetPak *pak, uint64_t id, SuAssetTextureView *out);
uint32_t su_asset_pak_material(const SuAssetPak *pak, uint64_t id, SuAssetMaterial *out);
/* The paint part of a material entry of type_version 2 (SU_E_INVALID_ARGUMENT for a plain PBR material or unknown id).
 * su_asset_pak_material still returns the first 128 bytes of either version. */
uint32_t su_asset_pak_paint(const SuAssetPak *pak, uint64_t id, SuAssetPaint *out);
/* The toon part of a material entry of type_version SU_ASSET_MATERIAL_TOON_VERSION (SU_E_INVALID_ARGUMENT otherwise). */
uint32_t su_asset_pak_toon(const SuAssetPak *pak, uint64_t id, SuAssetToon *out);
uint32_t su_asset_pak_model(const SuAssetPak *pak, uint64_t id, SuAssetModelView *out);
uint32_t su_asset_pak_skeleton(const SuAssetPak *pak, uint64_t id, SuAssetSkeletonView *out);
uint32_t su_asset_pak_clip(const SuAssetPak *pak, uint64_t id, SuAssetClipView *out);

/* Borrows a validated font from the pack. Use sutekh/hud_font.h for the complete view type. */
uint32_t su_asset_pak_hud_font(const SuAssetPak *pak, uint64_t id, struct SuHudFont *out);

/* ---- writing packs (the importer uses this; hosts can cook procedural content with it too) ---- */

typedef struct SuAssetWriter SuAssetWriter;

uint32_t su_asset_writer_create(SuAssetWriter **out);
void su_asset_writer_destroy(SuAssetWriter *w);
/* SU_E_INVALID_ARGUMENT for id 0 or a duplicate id. Bounds, spheres and payload layout are computed here. */
uint32_t su_asset_writer_add_mesh(SuAssetWriter *w, uint64_t id, const SuAssetVertex *vertices, uint32_t vertex_count,
                                  const uint32_t *indices, uint32_t index_count, const SuAssetSubmesh *submeshes,
                                  uint32_t submesh_count);
/* Mesh with per-vertex linear RGBA colors (type_version SU_ASSET_MESH_COLOR_VERSION). */
uint32_t su_asset_writer_add_colored_mesh(SuAssetWriter *w, uint64_t id, const SuAssetVertex *vertices,
                                          const SuAssetVertexColor *colors, uint32_t vertex_count,
                                          const uint32_t *indices, uint32_t index_count, const SuAssetSubmesh *submeshes,
                                          uint32_t submesh_count);
/* A skinned mesh (type_version SU_ASSET_MESH_SKIN_VERSION). joint_count in 1..SU_ASSET_MAX_JOINTS. */
uint32_t su_asset_writer_add_skinned_mesh(SuAssetWriter *w, uint64_t id, const SuAssetVertex *vertices,
                                          uint32_t vertex_count, const uint32_t *indices, uint32_t index_count,
                                          const SuAssetSubmesh *submeshes, uint32_t submesh_count,
                                          const SuAssetSkinVertex *skin, uint32_t joint_count);
/* mip_data[i] holds level i (su_asset_texture_level_size bytes). */
uint32_t su_asset_writer_add_texture(SuAssetWriter *w, uint64_t id, uint32_t width, uint32_t height, uint32_t format,
                                     uint32_t flags, uint32_t mip_count, const uint8_t *const *mip_data);
uint32_t su_asset_writer_add_material(SuAssetWriter *w, uint64_t id, const SuAssetMaterial *m);
/* A paint material (type_version 2): m and p are validated as the reader would (finite values, layer order a
 * permutation, channels, texture colour spaces are checked when the pack is opened). */
uint32_t su_asset_writer_add_paint_material(SuAssetWriter *w, uint64_t id, const SuAssetMaterial *m, const SuAssetPaint *p);
/* A toon material (type_version 3): m and t are validated both here and when the pack is opened. */
uint32_t su_asset_writer_add_toon_material(SuAssetWriter *w, uint64_t id, const SuAssetMaterial *m, const SuAssetToon *t);
uint32_t su_asset_writer_add_model(SuAssetWriter *w, uint64_t id, const SuAssetModelNode *nodes, uint32_t node_count);
/* SU_E_INVALID_ARGUMENT when a parent does not come before its child, a rotation is not of unit length, a value is not
 * finite, a bind or the root names no joint, or a count is out of range. */
uint32_t su_asset_writer_add_skeleton(SuAssetWriter *w, uint64_t id, const SuAssetJoint *joints, uint32_t joint_count,
                                      const SuAssetBind *binds, uint32_t bind_count, uint32_t root);
typedef struct SuAssetClipDesc {
    uint64_t skeleton;                 /* id */
    const char *name;                  /* NULL: unnamed */
    float duration;                    /* seconds */
    uint32_t joint_count;
    uint32_t frame_count;              /* evenly spaced from 0 to duration, both included */
    const SuAssetJointPose *frames;    /* frames[frame * joint_count + joint] */
    const SuAssetClipEvent *events;    /* in rising order of time; NULL: none */
    uint32_t event_count;
} SuAssetClipDesc;
/* Joints that keep still take one key. */
uint32_t su_asset_writer_add_clip(SuAssetWriter *w, uint64_t id, const SuAssetClipDesc *d);
/* Copies a validated SUF1 font payload into the writer. */
uint32_t su_asset_writer_add_hud_font(SuAssetWriter *w, uint64_t id, const void *bytes, size_t size);
/* Builds the pack (entries sorted by id) into a malloc'd buffer the caller frees with free(). The writer is left
 * empty and reusable. */
uint32_t su_asset_writer_finish(SuAssetWriter *w, uint8_t **bytes, size_t *len);

/* ---- importing glTF 2.0 (library su_asset_import; needs the bootstrap dependencies) ---- */

typedef struct SuAssetCookOptions {
    uint32_t struct_size;      /* sizeof(SuAssetCookOptions) */
    const char *name;          /* resource name prefix; NULL = the file name without extension */
    uint32_t max_texture_size; /* larger RGBA8 images are halved until they fit; 0 = 4096 */
    uint32_t flags;            /* SU_ASSET_COOK_* */
    float lod_screen[SU_ASSET_MAX_LODS]; /* thresholds for name-grouped LODs; zeros = 1, 0.25, 0.08, 0.02 */
} SuAssetCookOptions;
#define SU_ASSET_COOK_NO_MIPS 0x1u        /* keep only level 0 of decoded images */
#define SU_ASSET_COOK_BC 0x2u             /* block-compress decoded images: BC1 (BC3 with alpha) for colour, BC1 for
                                           * metallic-roughness and occlusion, BC5 for normal maps (the shader
                                           * rebuilds z); KTX2 data is kept as stored */
#define SU_ASSET_COOK_ASTC 0x4u           /* the same for phones: ASTC 6x6, and ASTC_4X4_NORMAL for normal maps */
#define SU_ASSET_COOK_ASTC_4X4 0x8u       /* ASTC 4x4 instead of 6x6: finer, 2.25 times the size. At most one of the
                                           * three may be set (SU_E_INVALID_ARGUMENT) */

typedef struct SuAssetCookReport {
    uint32_t meshes;           /* mesh resources written (mirrored variants included) */
    uint32_t submeshes;
    uint32_t textures;
    uint32_t materials;
    uint32_t model_nodes;
    uint32_t lod_groups;       /* model nodes with more than one LOD */
    uint64_t vertices;
    uint64_t triangles;
    uint64_t texture_bytes;
    uint32_t warnings;         /* skipped features (morph targets, non-triangle primitives...) */
    char first_warning[160];
    uint32_t joints;           /* of the skeleton, 0 when there is none */
    uint32_t clips;
} SuAssetCookReport;

/* Imports a .gltf (external or data-URI buffers and images) or .glb file and cooks it into a pack (malloc'd; free
 * with free()). Every node of the default scene (or of scene 0, or every root node when there is no scene) that
 * has a mesh becomes a model node with its flattened world transform; nodes named "<base>_LOD<n>" are grouped as
 * LODs of "<base>" (or "<base>_LOD0"); nodes with a mirroring transform use a winding-flipped copy of their mesh.
 * Skins and animated nodes become one skeleton, "<asset>/skeleton", and every animation a clip on it, from its first key
 * to its last, evenly resampled at the file's own key rate (30 a second when keys are sparse, 60 at most). A mesh
 * without a skin that hangs from a joint or an animated node moves with it, as if skinned to it alone. A text property
 * "events" in an animation's extras (in Blender: a custom property of the action), such as "hit 0.32, step 0.5", gives
 * the clip its named moments, in seconds from its start.
 * Missing normals are computed flat (the glTF rule), missing tangents from UVs. Images: PNG and JPEG (decoded to
 * RGBA8, mips generated with an sRGB-correct box filter for colour slots), KTX2 with RGBA8, BCn or ASTC data and no
 * supercompression. Status: SU_E_UNSUPPORTED_METHOD when built without the importer, SU_E_IO, SU_E_PARSE (with the
 * reason), SU_E_RESOURCE_LIMIT. */
uint32_t su_asset_cook_gltf(const char *path, const SuAssetCookOptions *options, uint8_t **pak, size_t *pak_len,
                            SuAssetCookReport *report, char message[256]);
/* Cooks one PNG or JPEG into a texture-only pack (free with free()). Supply a nonzero texture_id, for
 * example su_asset_id("textures/ground"), and SU_TEX_RGBA8_SRGB or SU_TEX_RGBA8_UNORM as the source format.
 * NO_MIPS keeps level 0; BC selects BC1 for opaque pixels or BC3 for alpha, ASTC and ASTC_4X4 their formats, in the
 * requested color space.
 * max_texture_size is a refusal threshold (default 4096, hard limit 16384 per axis); name and lod_screen
 * are unused. Encoded input is limited to 128 MiB and decoded RGBA8 to 64 MiB, checked before decoding.
 * Returns SU_E_IO for file errors, SU_E_PARSE for bad images, SU_E_RESOURCE_LIMIT for oversized input or
 * allocation failure, or SU_E_UNSUPPORTED_METHOD without importer dependencies. */
uint32_t su_asset_cook_image(const char *path, uint64_t texture_id, uint32_t format, const SuAssetCookOptions *options,
                             uint8_t **pak, size_t *pak_len, char message[256]);
/* 1 when the library was built with the glTF importer. */
int su_asset_import_available(void);

/* ---- background loading ---- */

/* Loads packs on one worker thread: reads the file, validates it (su_asset_pak_open), and hands the opened pack
 * back through su_asset_loader_poll. A file whose name ends in .gltf or .glb is cooked first when a cook function
 * is installed (pass su_asset_cook_gltf when the importer is linked). Nothing here touches a renderer; uploads are
 * the renderer's business. */
typedef uint32_t (*SuAssetCookFn)(const char *path, const SuAssetCookOptions *options, uint8_t **pak, size_t *pak_len,
                                  SuAssetCookReport *report, char message[256]);

typedef struct SuAssetLoader SuAssetLoader;

typedef struct SuAssetLoadResult {
    uint64_t user;             /* as passed to su_asset_loader_request */
    uint32_t status;           /* SU_OK, or why it failed */
    SuAssetPak *pak;           /* owned by the caller on SU_OK */
    double load_ms;            /* worker time: read, cook (if any), validate */
    char message[256];
} SuAssetLoadResult;

uint32_t su_asset_loader_create(SuAssetCookFn cook, SuAssetLoader **out);
/* Waits for the worker to finish its current item, then frees every completed but unpolled pack. */
void su_asset_loader_destroy(SuAssetLoader *l);
/* Queues a file (the path is copied). SU_E_RESOURCE_LIMIT when 64 requests are pending. */
uint32_t su_asset_loader_request(SuAssetLoader *l, const char *path, uint64_t user);
/* 1 with one finished request written to out, 0 when none is ready. Never blocks. */
int su_asset_loader_poll(SuAssetLoader *l, SuAssetLoadResult *out);
/* Requests queued or in progress. */
uint32_t su_asset_loader_pending(SuAssetLoader *l);

#ifdef __cplusplus
}
#endif

#endif
