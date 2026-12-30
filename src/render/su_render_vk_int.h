/* Internal state of the Vulkan backend of sutekh/render.h, shared by su_render_vk.c (device, targets, passes,
 * pipelines, frame orchestration), su_render_res.c (resources, uploads, retirement) and su_render_scene.c
 * (camera-relative scene building). Not a public header. */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#ifndef SU_RENDER_VK_INT_H
#define SU_RENDER_VK_INT_H

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#define VK_USE_PLATFORM_WIN32_KHR 1
#else
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L /* clock_gettime under -std=c17 */
#endif
#include <dlfcn.h>
#include <time.h>
#endif
#define VK_NO_PROTOTYPES 1
#include <vulkan/vulkan.h>

#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sutekh/render.h"
#include "render/su_render_lights.h"

#define FRAMES_IN_FLIGHT 2u
#define MAX_SWAP_IMAGES 8u
#define DEFAULT_INSTANCES 16384u
#define DEFAULT_LINE_VERTICES 131072u
#define DEFAULT_UPLOAD_BUDGET (16u << 20)
#define DEFAULT_RESOURCES 16384u
#define DEFAULT_DRAW_INSTANCES 65536u
#define DEFAULT_FX_VERTICES 196608u
#define DEFAULT_HUD_VERTICES 49152u
#define DEFAULT_FX_TEX_VERTICES 98304u
#define DEFAULT_FX_BATCHES 256u
#define MAX_HUD_BATCHES 512u
#define MAX_DEVICES 16u
#define HDR_FORMAT VK_FORMAT_R16G16B16A16_SFLOAT
#define SU_RVK_DEFAULT_ACQUIRE_TIMEOUT_US 50000u /* SuRenderDesc.acquire_timeout_us 0: 50 ms (see render.h) */

/* ---------- entry points ---------- */

#define VK_GLOBAL_FNS(X) \
    X(vkCreateInstance)  \
    X(vkEnumerateInstanceExtensionProperties) X(vkEnumerateInstanceLayerProperties)

#define VK_INSTANCE_FNS(X)                          \
    X(vkDestroyInstance)                            \
    X(vkEnumeratePhysicalDevices)                   \
    X(vkGetPhysicalDeviceProperties)                \
    X(vkGetPhysicalDeviceProperties2)               \
    X(vkGetPhysicalDeviceFeatures)                  \
    X(vkGetPhysicalDeviceFeatures2)                 \
    X(vkGetPhysicalDeviceQueueFamilyProperties)     \
    X(vkGetPhysicalDeviceMemoryProperties)          \
    X(vkGetPhysicalDeviceFormatProperties)          \
    X(vkCreateDevice)                               \
    X(vkGetDeviceProcAddr)                          \
    X(vkEnumerateDeviceExtensionProperties)         \
    X(vkDestroySurfaceKHR)                          \
    X(vkGetPhysicalDeviceSurfaceSupportKHR)         \
    X(vkGetPhysicalDeviceSurfaceCapabilitiesKHR)    \
    X(vkGetPhysicalDeviceSurfaceFormatsKHR)         \
    X(vkGetPhysicalDeviceSurfacePresentModesKHR)    \
    X(vkCreateDebugUtilsMessengerEXT)               \
    X(vkDestroyDebugUtilsMessengerEXT)

#define VK_DEVICE_FNS(X)               \
    X(vkDestroyDevice)                 \
    X(vkGetDeviceQueue)                \
    X(vkDeviceWaitIdle)                \
    X(vkCreateSwapchainKHR)            \
    X(vkDestroySwapchainKHR)           \
    X(vkGetSwapchainImagesKHR)         \
    X(vkAcquireNextImageKHR)           \
    X(vkQueuePresentKHR)               \
    X(vkCreateImageView)               \
    X(vkDestroyImageView)              \
    X(vkCreateImage)                   \
    X(vkDestroyImage)                  \
    X(vkGetImageMemoryRequirements)    \
    X(vkBindImageMemory)               \
    X(vkCreateBuffer)                  \
    X(vkDestroyBuffer)                 \
    X(vkGetBufferMemoryRequirements)   \
    X(vkBindBufferMemory)              \
    X(vkAllocateMemory)                \
    X(vkFreeMemory)                    \
    X(vkMapMemory)                     \
    X(vkUnmapMemory)                   \
    X(vkCreateRenderPass)              \
    X(vkDestroyRenderPass)             \
    X(vkCreateFramebuffer)             \
    X(vkDestroyFramebuffer)            \
    X(vkCreateShaderModule)            \
    X(vkDestroyShaderModule)           \
    X(vkCreatePipelineLayout)          \
    X(vkDestroyPipelineLayout)         \
    X(vkCreateGraphicsPipelines)       \
    X(vkCreateComputePipelines)        \
    X(vkCmdDispatch)                  \
    X(vkCmdDrawIndirect)               \
    X(vkCmdDrawIndexedIndirect)        \
    X(vkCreateRenderPass2)             \
    X(vkDestroyPipeline)               \
    X(vkCreatePipelineCache)           \
    X(vkDestroyPipelineCache)          \
    X(vkGetPipelineCacheData)          \
    X(vkCreateDescriptorSetLayout)     \
    X(vkDestroyDescriptorSetLayout)    \
    X(vkCreateDescriptorPool)          \
    X(vkDestroyDescriptorPool)         \
    X(vkAllocateDescriptorSets)        \
    X(vkFreeDescriptorSets)            \
    X(vkResetDescriptorPool)           \
    X(vkUpdateDescriptorSets)          \
    X(vkCreateSampler)                 \
    X(vkDestroySampler)                \
    X(vkCreateCommandPool)             \
    X(vkDestroyCommandPool)            \
    X(vkAllocateCommandBuffers)        \
    X(vkResetCommandBuffer)            \
    X(vkBeginCommandBuffer)            \
    X(vkEndCommandBuffer)              \
    X(vkCmdBeginRenderPass)            \
    X(vkCmdEndRenderPass)              \
    X(vkCmdNextSubpass)                \
    X(vkCmdBindPipeline)               \
    X(vkCmdBindVertexBuffers)          \
    X(vkCmdBindIndexBuffer)            \
    X(vkCmdBindDescriptorSets)         \
    X(vkCmdDrawIndexed)                \
    X(vkCmdDraw)                       \
    X(vkCmdPushConstants)              \
    X(vkCmdSetViewport)                \
    X(vkCmdSetScissor)                 \
    X(vkCmdCopyImageToBuffer)          \
    X(vkCmdCopyBuffer)                 \
    X(vkCmdCopyBufferToImage)          \
    X(vkCmdBlitImage)                  \
    X(vkCmdCopyImage)                  \
    X(vkFreeCommandBuffers)            \
    X(vkCmdPipelineBarrier)            \
    X(vkCmdResetQueryPool)             \
    X(vkCmdWriteTimestamp)             \
    X(vkCreateQueryPool)               \
    X(vkDestroyQueryPool)              \
    X(vkGetQueryPoolResults)           \
    X(vkCreateFence)                   \
    X(vkDestroyFence)                  \
    X(vkWaitForFences)                 \
    X(vkResetFences)                   \
    X(vkCreateSemaphore)               \
    X(vkDestroySemaphore)              \
    X(vkQueueSubmit)                   \
    X(vkQueueWaitIdle)

typedef struct VkFns {
    void *lib;
    uint32_t instance_version;          /* of the loader */
    PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr;
    PFN_vkEnumerateInstanceVersion vkEnumerateInstanceVersion;
#define X(name) PFN_##name name;
    VK_GLOBAL_FNS(X)
    VK_INSTANCE_FNS(X)
    VK_DEVICE_FNS(X)
#if defined(_WIN32)
    X(vkCreateWin32SurfaceKHR)
#endif
#undef X
#if !defined(_WIN32)
    /* PFN_vkCreateWaylandSurfaceKHR / PFN_vkCreateXlibSurfaceKHR: their headers are included by su_render_vk.c
     * only (with local Xlib typedefs), so the other translation units never see window-system names. */
    PFN_vkVoidFunction vkCreateWaylandSurfaceKHR;
    PFN_vkVoidFunction vkCreateXlibSurfaceKHR;
    PFN_vkVoidFunction vkCreateAndroidSurfaceKHR;
#endif
} VkFns;

typedef struct Validation {
    uint32_t enabled;
    uint32_t errors;
    uint32_t warnings;
    uint32_t printed;
} Validation;

typedef struct Buffer {
    VkBuffer buf;
    VkDeviceMemory mem;
    void *map;
    VkDeviceSize size;
} Buffer;

typedef struct SpriteInstance {
    float center_mode[4];
    float axes[4];
    float uv_rect[4];
    float tint[4];
} SpriteInstance;

typedef struct SpriteOrder {
    int32_t layer;
    uint32_t index;
    uint32_t batch;
} SpriteOrder;

_Static_assert(sizeof(SpriteInstance) == 64u, "sprite vertex input layout");
_Static_assert(sizeof(SuRender2dSprite) == 88u && sizeof(SuRender2dBatch) == 32u, "sprite input ABI");

typedef struct Frame {
    VkCommandBuffer cmd;
    VkFence fence;
    VkSemaphore acquired;
    VkQueryPool queries;
    Buffer instances;     /* debug instances */
    Buffer lines;
    Buffer draw_inst;     /* object draw instances (DrawInstance) */
    Buffer fx;
    Buffer fx_tex;        /* textured effects */
    Buffer flames;
    Buffer particle_params, particle_states, particle_vertices, particle_keys, particle_readback;
    VkDescriptorPool particle_pool;
    VkDescriptorSet particle_set;
    uint32_t particle_offsets[SU_PARTICLE_EMITTER_MAX], particle_counts[SU_PARTICLE_EMITTER_MAX];
    uint32_t particle_emitter_count;
    Buffer shadow_inst;   /* shadow caster instances (DrawInstance) */
    VkDescriptorPool fx_pool; /* one sampler set per textured batch, reset every frame */
    Buffer hud;
    VkDescriptorPool hud_pool; /* one sampler set per textured HUD batch, reset every frame */
    Buffer sprites;
    VkDescriptorPool sprite_pool;
    Buffer ubo;           /* FrameUbo */
    Buffer skin_ssbo;     /* per-frame joint palette (SuMat4f[]) */
    uint32_t skin_cap;    /* capacity of skin_ssbo in SuMat4f matrices */
    Buffer staging;       /* upload_budget bytes */
    VkDescriptorSet frame_set;
    uint64_t serial;      /* serial of the submission that used this slot last */
    int submitted;
    int timed;
} Frame;

/* ---------- resources ---------- */

#define RES_NONE 0u
#define RES_MESH 1u
#define RES_TEXTURE 2u
#define RES_MATERIAL 3u
#define RES_MODEL 4u

/* Internal texture format of environment cubes: RGBA16F, 8 bytes per texel, six array layers. */
#define TEXFMT_ENV 0x100u

typedef struct SubGpu {
    uint32_t first_index;
    uint32_t index_count;
    SuRenderHandle material;
    float center[3];
    float radius;
} SubGpu;

typedef struct MeshRes {
    Buffer vb;
    Buffer ib;
    Buffer cb;                /* optional per-vertex color buffer (SU_ASSET_MESH_COLOR_VERSION) */
    Buffer skin_vb;
    uint32_t vertex_count;
    uint32_t index_count;
    uint32_t sub_count;
    int has_color;
    uint32_t is_skinned;
    uint32_t joint_count;
    SubGpu *subs;
    float center[3];
    float radius;
    const uint8_t *src_v;
    const uint8_t *src_i;
    const uint8_t *src_c;
    const uint8_t *src_skin;
    uint8_t *owned;           /* SU_RENDER_UPLOAD_COPY */
    uint64_t done;            /* bytes uploaded (vertices, indices, then colors or skin) */
} MeshRes;

typedef struct TexRes {
    VkImage img;
    VkDeviceMemory mem;
    VkImageView view;
    VkFormat vkfmt;
    uint32_t format;          /* SU_TEX_* */
    uint32_t width, height, mips, depth;
    const uint8_t *src[SU_ASSET_MAX_MIPS * 6u]; /* [mip * layers + layer] */
    uint8_t *owned;
    uint32_t layers;          /* array layers: 1, or 6 for an environment cube */
    uint32_t layer;           /* next layer of the current mip */
    uint32_t cube_mips;       /* environment: mips of the chain (for the sampling lod) */
    VkDescriptorSet env_set;  /* environment: set 2 of the paint layout */
    uint32_t mip;             /* next mip to upload */
    uint32_t row;             /* next block row of that mip */
    int transitioned;         /* UNDEFINED -> TRANSFER_DST recorded */
} TexRes;

/* The per-material uniform block of a paint material (std140; paint.frag, block Paint). */
typedef struct PaintUbo {
    float a[4];               /* specular, dirt amount, dirt darken, dirt roughen */
    uint32_t b[4];            /* layer count, order bytes, channels (rough | metal << 8 | specular << 16 | dirt << 24), ao */
    struct {
        float color_rough[4];
        float mop[4];         /* metallic, opacity, flags, glow strength */
        float glow[4];
    } layer[4];
    float specular_factor[4];
    float detail[4];
    float rotation[4];
    uint32_t extra[4];
} PaintUbo;

/* The per-material uniform block of a toon material (std140; toon.frag, block Toon; 112 bytes). */
typedef struct ToonUbo {
    float uv_xform[4];        /* scale.xy, offset.zw */
    float uv_rot[4];          /* cos(rot), sin(rot), shade_threshold, shade_softness */
    float shadow_color[4];    /* rgb, 0 */
    float spec_color[4];      /* rgb, specular_threshold */
    float spec_params[4];     /* specular_softness, specular_intensity, glossiness, rim_power */
    float rim_color[4];       /* rgb, rim_intensity */
    uint32_t params[4];       /* diffuse_bands, flags, 0, 0 */
} ToonUbo;

typedef struct MatRes {
    SuAssetMaterial f;
    uint32_t kind;            /* 0: PBR-lite, 1: layered paint, 2: unlit FX, 3: stylized toon */
    SuAssetPaint paint;       /* kind 1 */
    SuAssetToon toon;         /* kind 3 */
    SuRenderFxMaterialDesc fx;
    Buffer ubo;               /* kind 1: PaintUbo, kind 3: ToonUbo, host visible, written once */
    SuRenderHandle tex[SU_RENDER_PAINT_SLOT_COUNT];
    uint32_t paint_tex_info[SU_RENDER_PAINT_SLOT_COUNT];
    VkDescriptorSet set;
    uint32_t bound_ready;     /* slots whose real texture is in the current set */
    uint32_t pipeline;        /* PIPE_* of its draws */
} MatRes;

typedef struct ModelRes {
    SuRenderModelNode *nodes;
    uint32_t count;
    float center[3];
    float radius;
    float *node_center;       /* 4 floats per node: model-space sphere of LOD 0 */
} ModelRes;

typedef struct Res {
    uint32_t gen;             /* bumped on release; handles carry it */
    uint8_t type;             /* RES_* (RES_NONE: free slot) */
    uint8_t state;            /* SU_RENDER_STATE_* */
    uint8_t queued;           /* in the upload queue */
    uint8_t internal;         /* created by the renderer (defaults, font); not counted, never released by users */
    union {
        MeshRes mesh;
        TexRes tex;
        MatRes mat;
        ModelRes model;
    } u;
} Res;

/* GPU objects of a released resource, destroyed once the frames that could use them have completed. */
typedef struct Retired {
    uint64_t serial;
    Buffer a;
    Buffer b;
    Buffer c;
    VkImage img;
    VkDeviceMemory mem;
    VkImageView view;
    VkDescriptorSet set;
} Retired;

/* Pipelines of the HDR scene pass and the output pass. */
#define PIPE_OPAQUE 0u
#define PIPE_OPAQUE_2S 1u
#define PIPE_MASK 2u
#define PIPE_MASK_2S 3u
#define PIPE_OVERLAY 4u
#define PIPE_OVERLAY_2S 5u
#define PIPE_BLEND 6u
#define PIPE_BLEND_2S 7u
#define PIPE_PBR_COUNT 8u

typedef struct DrawInstance {
    float r0[4];
    float r1[4];
    float r2[4];
    float tint[4];
    float emission[4];        /* scalar intensity in x, RGB tint in yzw */
    uint32_t light_mask[4];
    float paint[4];           /* RGB colour and one-based layer index (0 = disabled) */
    uint32_t skin[4];         /* first joint matrix and joint count (0 = bind pose), then two zeros */
} DrawInstance;

_Static_assert(sizeof(DrawInstance) == 128u, "DrawInstance vertex stride");
_Static_assert(offsetof(DrawInstance, emission) == 64u, "DrawInstance emission offset");
_Static_assert(offsetof(DrawInstance, paint) == 96u, "DrawInstance paint offset");
_Static_assert(offsetof(DrawInstance, skin) == 112u, "DrawInstance skin offset");

typedef struct FrameUbo {
    float view_proj[16];
    float inv_view_proj[16];
    float sun_dir[4];
    float sun_color[4];
    float sky_zenith[4];
    float sky_horizon[4];
    float sky_nadir[4];
    float up[4];
    float params[4];
    float shadow_vp[64];      /* per cascade: camera-relative position -> shadow map clip space (x, y -1..1, depth 0..1) */
    float shadow_params[4];   /* x: strength (0 = no shadow), z: 1 / map size, w: cascade count */
    float shadow_split[4];    /* far view depth of each cascade */
    float shadow_bias[4];     /* depth bias of each cascade (depth units) */
    float shadow_noff[4];     /* normal offset of each cascade (units) */
    float shadow_fwd[4];      /* the camera's forward axis */
    SuPointLightGpu point_lights[SU_RENDER_MAX_POINT_LIGHTS];
} FrameUbo;

typedef struct MatPush {
    float base_color[4];
    float emissive[4];
    float mr[4];
    float misc[4];
    uint32_t uvset[4];
} MatPush;

typedef struct LegacyPush {
    float view_proj[16];
    float light_dir_ambient[4];
} LegacyPush;

/* Push constants of the cube sky (sky_cube.frag): rows of the world-to-cube rotation, then intensity and lod. */
typedef struct SkyPush {
    float r[3][4];
    float p[4];
} SkyPush;

typedef struct PostPush {
    float p[4];
    float unused[4];
    float rot[4];             /* cos and sin of the display rotation (output.vert, hud.vert) */
} PostPush;

/* Bloom passes and the bloom output pass (see shaders/bloom_*.frag, post_bloom.frag). */
typedef struct BloomPush {
    float a[4];
    float b[4];
    float rot[4];             /* as in PostPush; only the output pass reads it */
} BloomPush;

#define BLOOM_MAX_LEVELS 12u

typedef struct FxPush {
    float uv[3][4];
    float atlas[4];
    float soft;
    float near_z;
    float angular;
    uint32_t layers;
    float distortion[4];
    float ring[4];
} FxPush;

/* A textured-effects batch prepared for drawing. */
typedef struct FxBatchDraw {
    VkDescriptorSet set;
    uint32_t first, count;
    uint32_t pipe;            /* index into fxtex_pipe */
    FxPush push;
} FxBatchDraw;

/* A quad of a sorted textured-effects batch. */
typedef struct FxQuad {
    float d2;                 /* squared distance of its centre from the camera */
    uint32_t src;             /* index into the sorted batches' templates */
    uint32_t first;           /* first vertex in SuRenderFrameDesc.fx_tex */
    uint32_t seq;             /* submission order, for stable ties */
} FxQuad;

/* One caster of the shadow pass: an instance of a submesh. */
typedef struct ShadowItem {
    uint64_t key;             /* cascade << 56 | skinned << 55 | mesh << 16 | submesh */
    uint32_t mesh;
    uint32_t sub;
    uint32_t skinned;
    DrawInstance inst;
} ShadowItem;

/* One draw item of the scene: an instance of a submesh with a material. */
typedef struct DrawItem {
    uint64_t key;
    uint32_t mesh;            /* resource index */
    uint32_t sub;
    uint32_t mat;             /* resource index, or UINT32_MAX for the default material */
    uint32_t pipe;
    uint32_t kind;            /* 0: PBR-lite, 1: layered paint, 2: unlit FX, 3: stylized toon */
    uint32_t skinned;         /* 1: vertex buffers include skin_vb */
    float dist2;              /* blend sorting */
    uint32_t forced;          /* 1: opaque or masked material drawn in the blend pass because the instance tint is translucent */
    uint8_t colored;          /* 1: mesh has per-vertex color buffer (binding 2) */
    DrawInstance inst;
} DrawItem;

/* Test seam: an offscreen renderer stores its output turned by this many clockwise quarter turns, as a swapchain on a
 * turned display is. su_render_readback then returns the stored image (phys_w x phys_h). */
void su_rvk_test_turns(SuRenderer *r, uint32_t turns);

struct SuRenderer {
    VkFns f;
    Validation validation;
    VkInstance inst;
    VkDebugUtilsMessengerEXT messenger;
    VkSurfaceKHR surface;
    VkPhysicalDevice pd;
    SuRenderDeviceInfo info;
    VkPhysicalDeviceMemoryProperties memprops;
    VkPhysicalDeviceProperties props;
    int anisotropy;
    int bc;
    int astc;
    char outdoor_missing[96];           /* why su_outdoor_create cannot work on this device; empty = it can */
    uint32_t family;
    VkDevice dev;
    VkQueue queue;
    VkFormat color_format;
    VkFormat depth_format;
    VkRenderPass scene_pass;
    VkRenderPass post_pass;
    VkPipelineCache cache;
    VkDescriptorSetLayout frame_dsl;
    VkDescriptorSetLayout mat_dsl;
    VkDescriptorSetLayout tex_dsl;      /* one sampler: post input, HUD font */
    VkDescriptorPool pool_frame;
    VkDescriptorPool pool_mat;
    VkPipelineLayout scene_layout;
    VkPipelineLayout post_layout;
    VkPipeline mesh_pipe;
    VkPipeline line_pipe;
    VkPipeline sky_pipe;
    VkPipeline fx_pipe;
    VkPipeline flame_pipe;
    VkPipeline particle_pipe;
    VkPipelineLayout particle_layout;
    VkDescriptorSetLayout particle_dsl;
    VkPipelineLayout flame_layout;
    VkPipeline fxtex_pipe[2];           /* textured effects: additive, premultiplied alpha */
    VkPipeline fxmesh_pipe[4];
    VkPipeline distortion_quad_pipe;
    VkPipeline distortion_mesh_pipe[2];
    VkPipeline distortion_resolve_pipe;
    VkPipelineLayout distortion_resolve_layout;
    VkDescriptorSet distortion_resolve_set;
    VkDescriptorSetLayout fx_dsl;
    VkPipeline skycube_pipe;
    VkPipeline haze_pipe[2];
    VkPipelineLayout haze_layout;
    VkPipelineLayout fxtex_layout;      /* frame, three samplers, scene depth (input attachment), FxPush */
    VkDescriptorSetLayout depth_in_dsl; /* the scene depth as an input attachment (textured effects subpass) */
    VkDescriptorSet depth_in_set;
    VkPipelineLayout skycube_layout;    /* frame, one cube sampler, SkyPush */
    VkPipeline pbr_pipe[PIPE_PBR_COUNT];
    VkPipeline pbr_color_pipe[PIPE_PBR_COUNT];
    VkPipeline pbr_skinned_pipe[PIPE_PBR_COUNT];
    VkPipeline paint_pipe[PIPE_PBR_COUNT];
    VkPipeline toon_pipe[PIPE_PBR_COUNT];
    VkPipeline toon_color_pipe[PIPE_PBR_COUNT];
    VkPipeline paint_skinned_pipe[PIPE_PBR_COUNT];
    VkPipeline toon_skinned_pipe[PIPE_PBR_COUNT];
    VkDescriptorSetLayout paint_dsl;    /* paint samplers and the PaintUbo */
    VkDescriptorSetLayout toon_dsl;     /* 5 samplers and the ToonUbo */
    VkDescriptorSetLayout env_dsl;      /* one cube sampler */
    VkPipelineLayout paint_layout;      /* frame, paint material, environment */
    VkPipelineLayout toon_layout;       /* frame, toon material */
    VkDescriptorSet frame_env_set;      /* the environment bound for this frame (built-in black cube when none) */
    SuRenderHandle black_tex;
    SuRenderHandle default_env;
    VkPipeline post_pipe;
    VkPipeline hud_pipe;
    VkPipeline hud_tex_pipe;
    VkPipelineLayout sprite_layout;
    VkPipeline sprite_pipe[3][2];
    SpriteOrder *sprite_order;
    VkSampler samplers[9];              /* linear, mipmapped, by wrap S * 3 + wrap T */
    VkSampler nearest;
    VkDescriptorSet post_set;
    VkDescriptorSet font_set;
    VkCommandPool pool;
    Buffer mesh_vb;
    Buffer mesh_ib;
    uint32_t mesh_first_index[SU_MESH_COUNT];
    uint32_t mesh_index_count[SU_MESH_COUNT];
    int32_t mesh_vertex_offset[SU_MESH_COUNT];
    Frame frames[FRAMES_IN_FLIGHT];
    uint32_t frame_slot;
    uint64_t serial;                    /* frames submitted */
    uint64_t completed;                 /* highest serial known complete */
    /* targets */
    int offscreen;
    void *hwnd;
    uint32_t window_system;             /* SU_RENDER_WINDOW_* (NONE for an HWND or offscreen) */
    uint32_t width, height;             /* output size as the player sees it (HUD pixels) */
    uint32_t scene_w, scene_h;          /* the scene targets: output size times scale */
    int needs_scene;                    /* the scale changed: rebuild the scene targets */
    int surface_lost;                   /* the platform took the surface away */
    uint32_t phys_w, phys_h;            /* the output images: width x height, swapped when stored turned by 90 or 270 */
    uint32_t turns;                     /* quarter turns (clockwise) from the picture to the stored image */
    float scale;
    int no_turn;                        /* an outdoor scene draws the output itself: let the compositor turn it */
    int tile_pass;                      /* SU_RENDER_FLAG_TILE_PASS */
    VkFormat hdr_format;                /* the scene colour target */
    uint32_t want_width, want_height;
    int needs_rebuild;
    int paused;                         /* su_render_resize(0 x 0): no frame touches the swapchain */
    int paused_auto;                    /* the surface itself reported 0 x 0 at the pause: a real extent resumes */
    uint64_t acquire_timeout_ns;        /* longest wait in vkAcquireNextImageKHR */
    uint32_t flags;
    VkSwapchainKHR swapchain;
    VkPresentModeKHR present_mode;
    uint32_t image_count;
    VkImage images[MAX_SWAP_IMAGES];
    VkImageView views[MAX_SWAP_IMAGES];
    VkFramebuffer fbs[MAX_SWAP_IMAGES];
    VkSemaphore rendered[MAX_SWAP_IMAGES];
    VkImage color_img;                  /* offscreen output */
    VkDeviceMemory color_mem;
    VkImageView color_view;
    VkImage hdr_img;
    VkDeviceMemory hdr_mem;
    VkImageView hdr_view;
    VkFramebuffer hdr_fb;
    VkImage scene_img, distortion_img;
    VkDeviceMemory scene_mem, distortion_mem;
    VkImageView scene_view, distortion_view;
    /* bloom (half resolution): chain A = downsampled levels (alpha: log2 luma), chain B = upsampled levels */
    VkRenderPass bloom_pass;
    VkDescriptorSetLayout tex3_dsl;     /* three samplers: upsample and bloom output */
    VkPipelineLayout bloom_layout;      /* tex_dsl + BloomPush */
    VkPipelineLayout bloom3_layout;     /* tex3_dsl + BloomPush */
    VkPipeline bloom_down_pipe;
    VkPipeline env_pf_pipe;             /* GPU environment prefilter (bloom pass and layout); NULL: CPU only */
    int env_gpu;                        /* RGBA16F can be blitted, rendered and filtered: prefilter on the GPU */
    VkPipeline bloom_up_pipe;
    VkPipeline post_bloom_pipe;
    VkDescriptorPool pool_bloom;
    VkSampler bloom_sampler;            /* linear, clamp, no mips */
    int bloom_ok;                       /* device supports it and the targets exist */
    uint32_t bloom_count;               /* levels of chain A for the current size */
    VkImage bl_img[2];
    VkDeviceMemory bl_mem[2];
    VkImageView bl_view[2][BLOOM_MAX_LEVELS];
    VkFramebuffer bl_fb[2][BLOOM_MAX_LEVELS];
    VkDescriptorSet bl_down_set[BLOOM_MAX_LEVELS];
    VkDescriptorSet bl_up_a[BLOOM_MAX_LEVELS];  /* low = A[i + 1], hi = A[i] */
    VkDescriptorSet bl_up_b[BLOOM_MAX_LEVELS];  /* low = B[i + 1], hi = A[i] */
    VkDescriptorSet bl_final_set;
    VkImage depth_img;
    VkDeviceMemory depth_mem;
    VkImageView depth_view;
    /* sun shadows: a depth map sampled by the lit materials through the frame set (binding 1) */
    VkFormat shadow_format;
    VkRenderPass shadow_pass;
    VkPipeline shadow_pipe;
    VkPipeline shadow_skinned_pipe;
    VkSampler shadow_sampler;           /* compare LESS_OR_EQUAL, clamp to border (lit) */
    VkImage shadow_img;
    VkDeviceMemory shadow_mem;
    VkImageView shadow_view;
    VkFramebuffer shadow_fbs[4];        /* one per cascade layer */
    VkImageView shadow_layer_views[4];
    uint32_t shadow_layers;             /* cascades the map has layers for */
    uint32_t shadow_first[4];           /* caster instance range of each cascade in the last build */
    uint32_t shadow_count[4];
    uint32_t shadow_size;               /* texels per side (1 until shadows are first used) */
    int shadow_fresh;                   /* the image has never been through the shadow pass (layout undefined) */
    ShadowItem *sitems;                 /* max_draw */
    uint32_t *sorder;
    Buffer readback;
    /* capacities */
    uint32_t max_instances;
    uint32_t max_lines;
    uint32_t max_draw;
    uint32_t max_fx;
    uint32_t max_hud;
    uint32_t max_fx_tex;
    uint32_t max_fx_batches;
    FxBatchDraw *fxb;                   /* fxb_cap: batches plus the runs of sorted quads */
    uint32_t fxb_cap;
    FxBatchDraw *fxs;                   /* templates of the sorted batches (max_fx_batches) */
    FxQuad *fxq;                        /* sorted quads (max_fx_tex / 6) */
    uint32_t budget;
    SuRenderInstance *sorted;
    DrawItem *items;
    uint32_t *order;
    /* resources */
    Res *res;
    uint32_t res_cap;
    uint32_t *free_list;
    uint32_t free_count;
    void *upload_q;                     /* ring of (resource index, generation) */
    uint32_t q_head;
    uint32_t q_count;
    Retired *retired;
    uint32_t retired_count;
    uint32_t retired_cap;
    uint32_t tex_ready_this_frame;      /* a texture became READY: re-check materials */
    SuRenderHandle white_tex;
    SuRenderHandle normal_tex;
    SuRenderHandle font_tex;
    uint8_t *font_pixels;
    VkDescriptorSet default_mat_set;
    char cache_path[1024];
    SuRenderStats stats;
    char last_error[256];
};

/* su_render_vk.c */
#define SU_FLAME_MAX 4096u
int su_rvk_particles_valid(const SuRenderFrameDesc *frame);
int su_rvk_particles_init(SuRenderer *renderer);
int su_rvk_particles_prepare(SuRenderer *renderer, Frame *slot, const SuRenderFrameDesc *frame);
void su_rvk_particles_compute(SuRenderer *renderer, Frame *slot, VkCommandBuffer cmd, const SuRenderFrameDesc *frame);
void su_rvk_particles_draw(SuRenderer *renderer, Frame *slot, VkCommandBuffer cmd, const SuRenderFrameDesc *frame);
int su_rvk_flames_valid(const SuRenderFrameDesc *frame);
void su_rvk_flames(SuRenderer *r, Frame *fr, VkCommandBuffer cmd, const SuRenderFrameDesc *frame);
uint32_t su_rvk_fail(SuRenderer *r, uint32_t code, const char *fmt, ...);
int su_rvk_find_memory(SuRenderer *r, uint32_t bits, VkMemoryPropertyFlags want, uint32_t *type);
/* Pack picture formats (SU_TEX_*): the Vulkan format, whether this device samples it, and the channels of its view. */
VkFormat su_rvk_texture_format(uint32_t format);
int su_rvk_can_sample(SuRenderer *r, uint32_t format);
void su_rvk_view_swizzle(uint32_t format, VkComponentMapping *m);
int su_rvk_make_buffer(SuRenderer *r, VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags props, Buffer *b);
void su_rvk_free_buffer(SuRenderer *r, Buffer *b);
double su_rvk_now_ms(void);

/* su_render_res.c */
uint32_t su_rvk_res_init(SuRenderer *r, uint32_t cap);
void su_rvk_res_shutdown(SuRenderer *r);
/* Records queued uploads into cmd (before any render pass) within the budget of the slot's staging buffer. */
void su_rvk_record_uploads(SuRenderer *r, Frame *fr, VkCommandBuffer cmd);
/* Destroys retired objects whose serial is complete. */
void su_rvk_collect_retired(SuRenderer *r);
/* Refreshes material descriptor sets whose textures became ready. */
void su_rvk_refresh_materials(SuRenderer *r);
Res *su_rvk_get(const SuRenderer *r, SuRenderHandle h, uint32_t type, uint32_t *index);
VkDescriptorSet su_rvk_material_set(SuRenderer *r, uint32_t mat_index);
/* The environment cube set for a frame: the READY env handle (intensity_out = intensity, 1 when 0), else the built-in
 * black cube with intensity_out 0. lod_out = the last mip of the chain. */
VkDescriptorSet su_rvk_env_set(SuRenderer *r, SuRenderHandle env, float intensity, float *lod_out, float *intensity_out);
uint32_t su_rvk_internal_textures(SuRenderer *r);

/* su_render_scene.c */
/* Culls, selects LODs and batches objects into fr->draw_inst; records the PBR draws (pass: 0 opaque and mask,
 * 1 blend) into cmd inside the scene pass. */
void su_rvk_scene_build(SuRenderer *r, Frame *fr, const SuRenderFrameDesc *f, const SuMat4f *view_proj, float proj_y,
                        uint32_t *item_count);
void su_rvk_scene_draw(SuRenderer *r, Frame *fr, VkCommandBuffer cmd, uint32_t item_count, int blend_pass,
                       const SuRenderFrameDesc *frame);
int su_rvk_fx_layers_valid(const SuFxLayers *layers);
int su_rvk_distortion_valid(const SuFxDistortion *distortion);
void su_rvk_distortion_push(FxPush *push, const SuFxDistortion *distortion);
VkDescriptorSet su_rvk_fx_set(SuRenderer *r, Frame *fr, const SuFxLayers *layers, SuRenderHandle first,
                             uint32_t wrap_u, uint32_t wrap_v);
void su_rvk_fx_push(FxPush *push, const SuFxLayers *layers, float time, float soft, float near_z,
                    uint32_t wrap_u, uint32_t wrap_v);
/* Fits the sun's shadow map to the frame (see SuRenderShadow), writes the shadow matrix and parameters into ubo and the
 * caster instances into fr->shadow_inst; returns the number of caster instances (0: no shadow this frame, the
 * parameters say so). cam_world: the camera position in world units (for texel snapping). */
uint32_t su_rvk_shadow_build(SuRenderer *r, Frame *fr, const SuRenderFrameDesc *f, const SuMat4f *view_proj, float proj_y,
                             FrameUbo *ubo);
/* Records the caster draws (inside the shadow pass). */
void su_rvk_shadow_draw(SuRenderer *r, Frame *fr, VkCommandBuffer cmd, uint32_t first, uint32_t count);

#endif
