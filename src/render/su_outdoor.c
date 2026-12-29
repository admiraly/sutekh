/* sutekh/outdoor.h: creation, pools, packs, ground and placed models. One frame is recorded by su_outdoor_frame.c. */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#include "render/su_outdoor_int.h"

#include "render/su_outdoor_shaders.h"

#define HOST (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)
#define LOCAL VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT
#define UP_SIZE ((VkDeviceSize)64u << 20)
#define BLOCK_SIZE ((VkDeviceSize)64u << 20)
#define VERTEX_POOL (VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT)
#define DRAW_STAGES (VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)
#define ALL_STAGES (DRAW_STAGES | VK_SHADER_STAGE_COMPUTE_BIT)

uint32_t od_fail(SuOutdoor *o, uint32_t code, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    (void)vsnprintf(o->error, sizeof o->error, fmt, ap);
    va_end(ap);
    return code;
}

/* ---------- images ---------- */

static int block_take(SuOutdoor *o, const VkMemoryRequirements *q, VkDeviceMemory *mem, VkDeviceSize *at) {
    SuRenderer *r = o->r;
    VkMemoryAllocateInfo ai;
    OdBlock *grown;
    OdBlock *b;
    uint32_t type = 0;
    uint32_t i;
    if (!su_rvk_find_memory(r, q->memoryTypeBits, LOCAL, &type)) {
        return 0;
    }
    for (i = 0; i < o->block_count; i++) {
        VkDeviceSize start = (o->blocks[i].used + q->alignment - 1u) / q->alignment * q->alignment;
        if (o->blocks[i].type == type && start + q->size <= o->blocks[i].size) {
            o->blocks[i].used = start + q->size;
            *mem = o->blocks[i].mem;
            *at = start;
            return 1;
        }
    }
    grown = realloc(o->blocks, (o->block_count + 1u) * sizeof *grown);
    if (grown == NULL) {
        return 0;
    }
    o->blocks = grown;
    b = &grown[o->block_count];
    memset(b, 0, sizeof *b);
    b->size = q->size > BLOCK_SIZE ? q->size : BLOCK_SIZE;
    b->type = type;
    memset(&ai, 0, sizeof ai);
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = b->size;
    ai.memoryTypeIndex = type;
    if (r->f.vkAllocateMemory(r->dev, &ai, NULL, &b->mem) != VK_SUCCESS) {
        return 0;
    }
    b->used = q->size;
    o->block_count++;
    *mem = b->mem;
    *at = 0;
    return 1;
}

typedef struct ImageSpec {
    uint32_t w, h, d, layers, levels;
    VkFormat format;
    VkImageUsageFlags usage;
    VkSampleCountFlagBits samples; /* 0 = 1 */
    int array;                     /* the view is an array even with one layer */
    int each_level;                /* also one view per level */
    int shared;                    /* takes its memory from the texture blocks: never freed on its own */
} ImageSpec;

static void image_free(SuOutdoor *o, OdImage *m) {
    SuRenderer *r = o->r;
    uint32_t i;
    for (i = 0; i < sizeof m->level / sizeof m->level[0]; i++) {
        if (m->level[i] != VK_NULL_HANDLE) {
            r->f.vkDestroyImageView(r->dev, m->level[i], NULL);
        }
    }
    if (m->view != VK_NULL_HANDLE) {
        r->f.vkDestroyImageView(r->dev, m->view, NULL);
    }
    if (m->img != VK_NULL_HANDLE) {
        r->f.vkDestroyImage(r->dev, m->img, NULL);
    }
    if (m->mem != VK_NULL_HANDLE) {
        r->f.vkFreeMemory(r->dev, m->mem, NULL);
    }
    memset(m, 0, sizeof *m);
}

static int image_make(SuOutdoor *o, const ImageSpec *s, OdImage *m) {
    SuRenderer *r = o->r;
    VkImageCreateInfo ii;
    VkImageViewCreateInfo vi;
    VkMemoryRequirements req;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    VkDeviceSize at = 0;
    uint32_t i;
    memset(m, 0, sizeof *m);
    m->w = s->w;
    m->h = s->h;
    m->d = s->d != 0u ? s->d : 1u;
    m->layers = s->layers != 0u ? s->layers : 1u;
    m->levels = s->levels != 0u ? s->levels : 1u;
    m->format = s->format;
    memset(&ii, 0, sizeof ii);
    ii.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ii.imageType = m->d > 1u ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
    ii.format = s->format;
    ii.extent.width = m->w;
    ii.extent.height = m->h;
    ii.extent.depth = m->d;
    ii.mipLevels = m->levels;
    ii.arrayLayers = m->layers;
    ii.samples = s->samples != 0 ? s->samples : VK_SAMPLE_COUNT_1_BIT;
    ii.usage = s->usage;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (r->f.vkCreateImage(r->dev, &ii, NULL, &m->img) != VK_SUCCESS) {
        return 0;
    }
    r->f.vkGetImageMemoryRequirements(r->dev, m->img, &req);
    if (s->shared) {
        if (!block_take(o, &req, &mem, &at)) {
            return 0;
        }
    } else {
        VkMemoryAllocateInfo ai;
        memset(&ai, 0, sizeof ai);
        ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        ai.allocationSize = req.size;
        if (!su_rvk_find_memory(r, req.memoryTypeBits, LOCAL, &ai.memoryTypeIndex) ||
            r->f.vkAllocateMemory(r->dev, &ai, NULL, &m->mem) != VK_SUCCESS) {
            return 0;
        }
        mem = m->mem;
    }
    if (r->f.vkBindImageMemory(r->dev, m->img, mem, at) != VK_SUCCESS) {
        return 0;
    }
    memset(&vi, 0, sizeof vi);
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = m->img;
    vi.format = s->format;
    vi.viewType = m->d > 1u ? VK_IMAGE_VIEW_TYPE_3D
                            : (m->layers > 1u || s->array ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D);
    vi.subresourceRange.aspectMask =
        (s->usage & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT) != 0u ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
    vi.subresourceRange.levelCount = m->levels;
    vi.subresourceRange.layerCount = m->layers;
    if (r->f.vkCreateImageView(r->dev, &vi, NULL, &m->view) != VK_SUCCESS) {
        return 0;
    }
    for (i = 0; s->each_level && i < m->levels; i++) {
        vi.subresourceRange.baseMipLevel = i;
        vi.subresourceRange.levelCount = 1;
        if (r->f.vkCreateImageView(r->dev, &vi, NULL, &m->level[i]) != VK_SUCCESS) {
            return 0;
        }
    }
    return 1;
}

static uint32_t level_count(uint32_t w, uint32_t h) {
    uint32_t m = w > h ? w : h;
    uint32_t n = 1;
    while (m > 1u) {
        m >>= 1;
        n++;
    }
    return n;
}

/* ---------- copies that are waited for ---------- */

typedef struct Up {
    SuOutdoor *o;
    Buffer stage;
    VkDeviceSize used;
    VkCommandBuffer cmd;
    int open;
    int ok;
} Up;

static void up_open(Up *u) {
    SuRenderer *r = u->o->r;
    VkCommandBufferBeginInfo bi;
    if (u->open || !u->ok) {
        return;
    }
    if (u->cmd == VK_NULL_HANDLE) {
        VkCommandBufferAllocateInfo ai;
        memset(&ai, 0, sizeof ai);
        ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        ai.commandPool = r->pool;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        if (r->f.vkAllocateCommandBuffers(r->dev, &ai, &u->cmd) != VK_SUCCESS) {
            u->ok = 0;
            return;
        }
    }
    memset(&bi, 0, sizeof bi);
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    (void)r->f.vkResetCommandBuffer(u->cmd, 0);
    (void)r->f.vkBeginCommandBuffer(u->cmd, &bi);
    u->used = 0;
    u->open = 1;
}

static void up_send(Up *u) {
    SuRenderer *r = u->o->r;
    VkSubmitInfo si;
    if (!u->open) {
        return;
    }
    (void)r->f.vkEndCommandBuffer(u->cmd);
    memset(&si, 0, sizeof si);
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &u->cmd;
    if (r->f.vkQueueSubmit(r->queue, 1, &si, VK_NULL_HANDLE) != VK_SUCCESS || r->f.vkQueueWaitIdle(r->queue) != VK_SUCCESS) {
        u->ok = 0;
    }
    u->open = 0;
}

static void up_begin(Up *u, SuOutdoor *o) {
    memset(u, 0, sizeof *u);
    u->o = o;
    u->ok = 1;
    (void)o->r->f.vkDeviceWaitIdle(o->r->dev); /* nothing in flight may read what is about to change */
    up_open(u);
}

static int up_end(Up *u) {
    SuRenderer *r = u->o->r;
    up_send(u);
    if (u->cmd != VK_NULL_HANDLE) {
        r->f.vkFreeCommandBuffers(r->dev, r->pool, 1, &u->cmd);
    }
    su_rvk_free_buffer(r, &u->stage);
    return u->ok;
}

/* Room in the staging buffer, submitting what is there when it is full. NULL on failure. */
static void *up_room(Up *u, VkDeviceSize size, VkDeviceSize *at) {
    SuRenderer *r = u->o->r;
    if (!u->ok) {
        return NULL;
    }
    u->used = (u->used + 15u) & ~(VkDeviceSize)15u;
    if (u->stage.buf == VK_NULL_HANDLE || u->used + size > u->stage.size) {
        up_send(u);
        if (u->stage.size < size || u->stage.buf == VK_NULL_HANDLE) {
            su_rvk_free_buffer(r, &u->stage);
            if (!su_rvk_make_buffer(r, size > UP_SIZE ? size : UP_SIZE, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, HOST, &u->stage)) {
                u->ok = 0;
                return NULL;
            }
        }
        up_open(u);
    }
    *at = u->used;
    u->used += size;
    return u->ok ? (uint8_t *)u->stage.map + *at : NULL;
}

static void *up_buffer(Up *u, const Buffer *dst, VkDeviceSize offset, VkDeviceSize size) {
    VkBufferCopy c;
    void *p;
    if (size == 0u) {
        return NULL;
    }
    p = up_room(u, size, &c.srcOffset);
    if (p != NULL) {
        c.dstOffset = offset;
        c.size = size;
        u->o->r->f.vkCmdCopyBuffer(u->cmd, u->stage.buf, dst->buf, 1, &c);
    }
    return p;
}

static void image_layout(SuOutdoor *o, VkCommandBuffer cmd, const OdImage *m, VkImageLayout from, VkImageLayout to) {
    VkImageMemoryBarrier b;
    memset(&b, 0, sizeof b);
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = m->img;
    b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    b.subresourceRange.levelCount = m->levels;
    b.subresourceRange.layerCount = m->layers;
    o->r->f.vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0,
                                 NULL, 1, &b);
}

static void up_level(Up *u, const OdImage *m, uint32_t layer, uint32_t level, const void *data, VkDeviceSize size) {
    VkBufferImageCopy c;
    void *p;
    memset(&c, 0, sizeof c);
    p = up_room(u, size, &c.bufferOffset);
    if (p == NULL) {
        return;
    }
    memcpy(p, data, (size_t)size);
    c.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    c.imageSubresource.mipLevel = level;
    c.imageSubresource.baseArrayLayer = layer;
    c.imageSubresource.layerCount = 1;
    c.imageExtent.width = m->w >> level > 0u ? m->w >> level : 1u;
    c.imageExtent.height = m->h >> level > 0u ? m->h >> level : 1u;
    c.imageExtent.depth = 1;
    u->o->r->f.vkCmdCopyBufferToImage(u->cmd, u->stage.buf, m->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
}

static VkFormat texture_format(uint32_t f) {
    switch (f) {
    case SU_TEX_RGBA8_UNORM: return VK_FORMAT_R8G8B8A8_UNORM;
    case SU_TEX_RGBA8_SRGB: return VK_FORMAT_R8G8B8A8_SRGB;
    case SU_TEX_BC1_UNORM: return VK_FORMAT_BC1_RGBA_UNORM_BLOCK;
    case SU_TEX_BC1_SRGB: return VK_FORMAT_BC1_RGBA_SRGB_BLOCK;
    case SU_TEX_BC3_UNORM: return VK_FORMAT_BC3_UNORM_BLOCK;
    case SU_TEX_BC3_SRGB: return VK_FORMAT_BC3_SRGB_BLOCK;
    case SU_TEX_BC4_UNORM: return VK_FORMAT_BC4_UNORM_BLOCK;
    case SU_TEX_BC5_UNORM: return VK_FORMAT_BC5_UNORM_BLOCK;
    case SU_TEX_BC7_UNORM: return VK_FORMAT_BC7_UNORM_BLOCK;
    case SU_TEX_BC7_SRGB: return VK_FORMAT_BC7_SRGB_BLOCK;
    default: return VK_FORMAT_UNDEFINED;
    }
}

/* ---------- descriptors ---------- */

typedef struct Writes {
    VkWriteDescriptorSet w[64];
    VkDescriptorBufferInfo b[64];
    VkDescriptorImageInfo i[64];
    uint32_t n;
} Writes;

static void put_buffer(Writes *w, VkDescriptorSet set, uint32_t binding, VkDescriptorType type, const Buffer *b) {
    VkWriteDescriptorSet *d = &w->w[w->n];
    memset(d, 0, sizeof *d);
    d->sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    d->dstSet = set;
    d->dstBinding = binding;
    d->descriptorCount = 1;
    d->descriptorType = type;
    d->pBufferInfo = &w->b[w->n];
    w->b[w->n].buffer = b->buf;
    w->b[w->n].offset = 0;
    w->b[w->n].range = VK_WHOLE_SIZE;
    w->n++;
}

static void put_store(Writes *w, VkDescriptorSet set, uint32_t binding, const Buffer *b) {
    put_buffer(w, set, binding, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, b);
}

static void put_image(Writes *w, VkDescriptorSet set, uint32_t binding, uint32_t element, VkImageView view, VkSampler sampler,
                      VkImageLayout layout) {
    VkWriteDescriptorSet *d = &w->w[w->n];
    if (view == VK_NULL_HANDLE) {
        return;
    }
    memset(d, 0, sizeof *d);
    d->sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    d->dstSet = set;
    d->dstBinding = binding;
    d->dstArrayElement = element;
    d->descriptorCount = 1;
    d->descriptorType = sampler != VK_NULL_HANDLE ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    d->pImageInfo = &w->i[w->n];
    w->i[w->n].sampler = sampler;
    w->i[w->n].imageView = view;
    w->i[w->n].imageLayout = layout;
    w->n++;
}

static void put_all(SuOutdoor *o, Writes *w) {
    if (w->n > 0u) {
        o->r->f.vkUpdateDescriptorSets(o->r->dev, w->n, w->w, 0, NULL);
    }
    w->n = 0;
}

static const VkImageLayout READ = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
static const VkImageLayout GENERAL = VK_IMAGE_LAYOUT_GENERAL;
static const VkImageLayout DEPTH_READ = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;

/* Everything of the global set that does not belong to one frame. */
static void write_global(SuOutdoor *o) {
    static Writes w;
    uint32_t k;
    w.n = 0;
    for (k = 0; k < FRAMES_IN_FLIGHT; k++) {
        VkDescriptorSet s = o->spare[k].global;
        put_buffer(&w, s, 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, &o->spare[k].ubo);
        put_store(&w, s, 1, &o->light_state);
        put_store(&w, s, 2, &o->insts);
        put_store(&w, s, 3, &o->draws);
        put_store(&w, s, 4, &o->visible);
        put_store(&w, s, 5, &o->materials);
        put_image(&w, s, 6, 0, o->shadow.view, o->compare, DEPTH_READ);
        put_image(&w, s, 8, 0, o->img_height.view, o->clamp, READ);
        put_image(&w, s, 9, 0, o->img_shares0.view, o->clamp, READ);
        put_image(&w, s, 10, 0, o->img_shares1.view, o->clamp, READ);
        put_image(&w, s, 11, 0, o->img_albedo.view, o->repeat, READ);
        put_image(&w, s, 12, 0, o->img_detail.view, o->repeat, READ);
        put_image(&w, s, 13, 0, o->wave_d.view, o->repeat, GENERAL);
        put_image(&w, s, 14, 0, o->wave_n.view, o->repeat, GENERAL);
        put_image(&w, s, 15, 0, o->noise.view, o->repeat, GENERAL);
        put_image(&w, s, 16, 0, o->img_shade.view, o->clamp, READ);
        put_image(&w, s, 17, 0, o->trans.view, o->clamp, GENERAL);
        put_store(&w, s, 18, &o->blades);
        put_all(o, &w);
    }
}

static int make_layouts(SuOutdoor *o) {
    SuRenderer *r = o->r;
    VkDescriptorSetLayoutBinding b[24];
    VkDescriptorBindingFlags flags[24];
    VkDescriptorSetLayoutBindingFlagsCreateInfo fi;
    VkDescriptorSetLayoutCreateInfo li;
    VkPipelineLayoutCreateInfo pi;
    VkPushConstantRange range;
    VkDescriptorPoolCreateInfo di;
    VkDescriptorPoolSize sizes[4];
    VkDescriptorSetAllocateInfo ai;
    VkDescriptorSetLayout two[2];
    VkDescriptorSetLayout many[OD_SET_COUNT];
    uint32_t n = 0;
    uint32_t i;
    memset(b, 0, sizeof b);
    memset(flags, 0, sizeof flags);
    for (i = 0; i <= 20u; i++) {
        if (i == 19u) {
            continue;
        }
        b[n].binding = i;
        b[n].descriptorCount = i == 7u ? 2u : (i == 20u ? o->desc.max_textures : 1u);
        b[n].descriptorType = i == 0u ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER
                                      : ((i >= 1u && i <= 5u) || i == 18u ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER
                                                                         : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
        b[n].stageFlags = ALL_STAGES;
        flags[n] = VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT |
                   (i == 20u ? (VkDescriptorBindingFlags)VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT : 0u);
        n++;
    }
    memset(&fi, 0, sizeof fi);
    fi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO;
    fi.bindingCount = n;
    fi.pBindingFlags = flags;
    memset(&li, 0, sizeof li);
    li.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    li.pNext = &fi;
    li.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
    li.bindingCount = n;
    li.pBindings = b;
    if (r->f.vkCreateDescriptorSetLayout(r->dev, &li, NULL, &o->global_dsl) != VK_SUCCESS) {
        return 0;
    }
    /* set 1 of the compute steps: buffers, images to write, images to read */
    memset(b, 0, sizeof b);
    for (i = 0; i < OD_PASS_BUFFERS + OD_PASS_IMAGES + OD_PASS_TEXTURES; i++) {
        b[i].binding = i;
        b[i].descriptorCount = 1;
        b[i].descriptorType = i < OD_PASS_BUFFERS ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER
                                                  : (i < OD_PASS_BUFFERS + OD_PASS_IMAGES ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE
                                                                                          : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
        b[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    }
    li.pNext = NULL;
    li.flags = 0;
    li.bindingCount = i;
    if (r->f.vkCreateDescriptorSetLayout(r->dev, &li, NULL, &o->pass_dsl) != VK_SUCCESS) {
        return 0;
    }
    /* set 1 of the drawing steps */
    for (i = 0; i < 4u; i++) {
        b[i].descriptorType = i == 3u ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        b[i].stageFlags = DRAW_STAGES;
    }
    li.bindingCount = 4;
    if (r->f.vkCreateDescriptorSetLayout(r->dev, &li, NULL, &o->input_dsl) != VK_SUCCESS) {
        return 0;
    }
    memset(&pi, 0, sizeof pi);
    pi.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pi.setLayoutCount = 2;
    pi.pSetLayouts = two;
    pi.pushConstantRangeCount = 1;
    pi.pPushConstantRanges = &range;
    range.offset = 0;
    range.size = 32;
    range.stageFlags = DRAW_STAGES;
    two[0] = o->global_dsl;
    two[1] = o->input_dsl;
    if (r->f.vkCreatePipelineLayout(r->dev, &pi, NULL, &o->draw_layout) != VK_SUCCESS) {
        return 0;
    }
    range.size = 128;
    range.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    two[1] = o->pass_dsl;
    if (r->f.vkCreatePipelineLayout(r->dev, &pi, NULL, &o->compute_layout) != VK_SUCCESS) {
        return 0;
    }
    memset(&di, 0, sizeof di);
    di.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    di.pPoolSizes = sizes;
    di.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
    di.maxSets = FRAMES_IN_FLIGHT;
    di.poolSizeCount = 3;
    sizes[0].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    sizes[0].descriptorCount = FRAMES_IN_FLIGHT;
    sizes[1].type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    sizes[1].descriptorCount = FRAMES_IN_FLIGHT * 6u;
    sizes[2].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sizes[2].descriptorCount = FRAMES_IN_FLIGHT * (16u + o->desc.max_textures);
    if (r->f.vkCreateDescriptorPool(r->dev, &di, NULL, &o->bind_pool) != VK_SUCCESS) {
        return 0;
    }
    di.flags = 0;
    di.maxSets = OD_SET_COUNT + FRAMES_IN_FLIGHT + 1u;
    sizes[0].type = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    sizes[0].descriptorCount = OD_SET_COUNT * OD_PASS_IMAGES;
    sizes[1].descriptorCount = OD_SET_COUNT * OD_PASS_BUFFERS + 3u;
    sizes[2].descriptorCount = OD_SET_COUNT * OD_PASS_TEXTURES + 9u;
    if (r->f.vkCreateDescriptorPool(r->dev, &di, NULL, &o->pool) != VK_SUCCESS) {
        return 0;
    }
    memset(&ai, 0, sizeof ai);
    ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    ai.descriptorPool = o->bind_pool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &o->global_dsl;
    for (i = 0; i < FRAMES_IN_FLIGHT; i++) {
        if (r->f.vkAllocateDescriptorSets(r->dev, &ai, &o->spare[i].global) != VK_SUCCESS) {
            return 0;
        }
    }
    for (i = 0; i < OD_SET_COUNT; i++) {
        many[i] = o->pass_dsl;
    }
    ai.descriptorPool = o->pool;
    ai.descriptorSetCount = OD_SET_COUNT;
    ai.pSetLayouts = many;
    if (r->f.vkAllocateDescriptorSets(r->dev, &ai, o->pass_set) != VK_SUCCESS) {
        return 0;
    }
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &o->input_dsl;
    for (i = 0; i < FRAMES_IN_FLIGHT; i++) {
        if (r->f.vkAllocateDescriptorSets(r->dev, &ai, &o->spare[i].over) != VK_SUCCESS) {
            return 0;
        }
    }
    return r->f.vkAllocateDescriptorSets(r->dev, &ai, &o->final_set) == VK_SUCCESS;
}

static int make_samplers(SuOutdoor *o) {
    SuRenderer *r = o->r;
    VkSamplerCreateInfo si;
    float most = r->props.limits.maxSamplerAnisotropy;
    memset(&si, 0, sizeof si);
    si.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    si.maxLod = VK_LOD_CLAMP_NONE;
    si.anisotropyEnable = r->anisotropy ? VK_TRUE : VK_FALSE;
    si.maxAnisotropy = o->low ? 2.0f : 8.0f;
    if (si.maxAnisotropy > most) {
        si.maxAnisotropy = most;
    }
    if (r->f.vkCreateSampler(r->dev, &si, NULL, &o->repeat) != VK_SUCCESS) {
        return 0;
    }
    si.anisotropyEnable = VK_FALSE;
    si.maxAnisotropy = 1.0f;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (r->f.vkCreateSampler(r->dev, &si, NULL, &o->clamp) != VK_SUCCESS) {
        return 0;
    }
    si.magFilter = si.minFilter = VK_FILTER_NEAREST;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    if (r->f.vkCreateSampler(r->dev, &si, NULL, &o->nearest) != VK_SUCCESS) {
        return 0;
    }
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    si.compareEnable = VK_TRUE;
    si.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    return r->f.vkCreateSampler(r->dev, &si, NULL, &o->compare) == VK_SUCCESS;
}

/* ---------- render passes ---------- */

static void attachment(VkAttachmentDescription2 *a, VkFormat f, VkSampleCountFlagBits s, VkAttachmentLoadOp load,
                       VkAttachmentStoreOp store, VkImageLayout last) {
    memset(a, 0, sizeof *a);
    a->sType = VK_STRUCTURE_TYPE_ATTACHMENT_DESCRIPTION_2;
    a->format = f;
    a->samples = s;
    a->loadOp = load;
    a->storeOp = store;
    a->stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    a->stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    a->initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    a->finalLayout = last;
}

static void reference(VkAttachmentReference2 *a, uint32_t index, VkImageLayout layout, VkImageAspectFlags aspect) {
    memset(a, 0, sizeof *a);
    a->sType = VK_STRUCTURE_TYPE_ATTACHMENT_REFERENCE_2;
    a->attachment = index;
    a->layout = layout;
    a->aspectMask = aspect;
}

/* which: 0 solid scene (several samples, resolved at the end), 1 sea and effects, 2 one shadow map */
static int make_pass(SuOutdoor *o, int which, VkRenderPass *out) {
    SuRenderer *r = o->r;
    VkAttachmentDescription2 at[4];
    VkAttachmentReference2 color, depth, color_to, depth_to;
    VkSubpassDescriptionDepthStencilResolve resolve;
    VkSubpassDescription2 sub;
    VkSubpassDependency2 dep[2];
    VkRenderPassCreateInfo2 pi;
    const VkImageLayout color_layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    const VkImageLayout depth_layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    uint32_t n = 0;
    int several = which == 0 && o->samples != VK_SAMPLE_COUNT_1_BIT;
    memset(&sub, 0, sizeof sub);
    sub.sType = VK_STRUCTURE_TYPE_SUBPASS_DESCRIPTION_2;
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    if (which != 2) {
        VkSampleCountFlagBits s = several ? o->samples : VK_SAMPLE_COUNT_1_BIT;
        attachment(&at[0], o->hdr_format, s, VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                   several ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE, several ? color_layout : READ);
        attachment(&at[1], o->depth_format, s, which == 0 ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                   several || which == 1 ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE,
                   several || which == 1 ? depth_layout : DEPTH_READ);
        reference(&color, 0, color_layout, VK_IMAGE_ASPECT_COLOR_BIT);
        reference(&depth, 1, depth_layout, VK_IMAGE_ASPECT_DEPTH_BIT);
        sub.colorAttachmentCount = 1;
        sub.pColorAttachments = &color;
        n = 2;
        if (several) {
            attachment(&at[2], o->hdr_format, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_STORE,
                       READ);
            attachment(&at[3], o->depth_format, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                       VK_ATTACHMENT_STORE_OP_STORE, DEPTH_READ);
            reference(&color_to, 2, color_layout, VK_IMAGE_ASPECT_COLOR_BIT);
            reference(&depth_to, 3, depth_layout, VK_IMAGE_ASPECT_DEPTH_BIT);
            sub.pResolveAttachments = &color_to;
            memset(&resolve, 0, sizeof resolve);
            resolve.sType = VK_STRUCTURE_TYPE_SUBPASS_DESCRIPTION_DEPTH_STENCIL_RESOLVE;
            resolve.depthResolveMode = VK_RESOLVE_MODE_SAMPLE_ZERO_BIT;
            resolve.stencilResolveMode = VK_RESOLVE_MODE_NONE;
            resolve.pDepthStencilResolveAttachment = &depth_to;
            sub.pNext = &resolve;
            n = 4;
        }
    } else {
        attachment(&at[0], r->shadow_format, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE,
                   DEPTH_READ);
        reference(&depth, 0, depth_layout, VK_IMAGE_ASPECT_DEPTH_BIT);
        n = 1;
    }
    sub.pDepthStencilAttachment = &depth;
    /* everything recorded earlier first, everything recorded later afterwards */
    memset(dep, 0, sizeof dep);
    dep[0].sType = dep[1].sType = VK_STRUCTURE_TYPE_SUBPASS_DEPENDENCY_2;
    dep[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    dep[0].srcStageMask = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    dep[0].dstStageMask = VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT;
    dep[0].srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    dep[0].dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    dep[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    dep[1].srcStageMask = VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT;
    dep[1].dstStageMask = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    dep[1].srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    dep[1].dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    memset(&pi, 0, sizeof pi);
    pi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO_2;
    pi.attachmentCount = n;
    pi.pAttachments = at;
    pi.subpassCount = 1;
    pi.pSubpasses = &sub;
    pi.dependencyCount = 2;
    pi.pDependencies = dep;
    return r->f.vkCreateRenderPass2(r->dev, &pi, NULL, out) == VK_SUCCESS;
}

/* ---------- pipelines ---------- */

typedef struct Code {
    const uint32_t *words;
    size_t bytes;
} Code;
#define CODE(name) {su_outdoor_##name, sizeof su_outdoor_##name}

static VkShaderModule module_of(SuOutdoor *o, Code c) {
    VkShaderModuleCreateInfo si;
    VkShaderModule m = VK_NULL_HANDLE;
    memset(&si, 0, sizeof si);
    si.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    si.codeSize = c.bytes;
    si.pCode = c.words;
    (void)o->r->f.vkCreateShaderModule(o->r->dev, &si, NULL, &m);
    return m;
}

enum { IN_NONE, IN_MESH, IN_NODE };
enum { DEPTH_NONE, DEPTH_TEST, DEPTH_WRITE, DEPTH_ALWAYS, DEPTH_SAME };
enum { MIX_NONE, MIX_ALPHA, MIX_PREMUL, MIX_KEEP };

typedef struct PipeDef {
    Code vs, fs;
    int pass;                      /* 0 solid, 1 over, 2 shadow, 3 output */
    int input, strip, cull, depth, mix, coverage;
    int cutout;
} PipeDef;

static int make_pipe(SuOutdoor *o, const PipeDef *d, VkPipeline *out) {
    SuRenderer *r = o->r;
    VkPipelineShaderStageCreateInfo st[2];
    VkSpecializationMapEntry me[2];
    VkSpecializationInfo sv, sf;
    VkVertexInputBindingDescription vb;
    VkVertexInputAttributeDescription va[5];
    VkPipelineVertexInputStateCreateInfo vi;
    VkPipelineInputAssemblyStateCreateInfo ia;
    VkPipelineViewportStateCreateInfo vp;
    VkPipelineRasterizationStateCreateInfo rs;
    VkPipelineMultisampleStateCreateInfo ms;
    VkPipelineDepthStencilStateCreateInfo ds;
    VkPipelineColorBlendAttachmentState ba;
    VkPipelineColorBlendStateCreateInfo cb;
    VkPipelineDynamicStateCreateInfo dy;
    VkGraphicsPipelineCreateInfo gi;
    const VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    uint32_t fs_const[2];
    int32_t vs_const = (int32_t)o->sea_cells;
    VkResult vr = VK_ERROR_UNKNOWN;
    memset(st, 0, sizeof st);
    st[0].sType = st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    st[0].module = module_of(o, d->vs);
    st[0].pName = st[1].pName = "main";
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    st[1].module = d->fs.words != NULL ? module_of(o, d->fs) : VK_NULL_HANDLE;
    me[0].constantID = 0;
    me[0].offset = 0;
    me[0].size = 4;
    me[1].constantID = 1;
    me[1].offset = 4;
    me[1].size = 4;
    fs_const[0] = (uint32_t)d->cutout;
    fs_const[1] = d->coverage || ((uint32_t)o->samples > 1u && d->fs.words == su_outdoor_mesh_frag && !d->cutout);
    sf.mapEntryCount = 2;
    sf.pMapEntries = me;
    sf.dataSize = sizeof fs_const;
    sf.pData = fs_const;
    sv.mapEntryCount = 1;
    sv.pMapEntries = me;
    sv.dataSize = sizeof vs_const;
    sv.pData = &vs_const;
    if (d->fs.words == su_outdoor_mesh_frag || d->fs.words == su_outdoor_mesh_depth_frag) {
        st[1].pSpecializationInfo = &sf;
    }
    if (d->vs.words == su_outdoor_water_vert) {
        st[0].pSpecializationInfo = &sv;
    }
    memset(&vb, 0, sizeof vb);
    memset(va, 0, sizeof va);
    memset(&vi, 0, sizeof vi);
    vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vi.pVertexBindingDescriptions = &vb;
    vi.pVertexAttributeDescriptions = va;
    if (d->input == IN_MESH) {
        vb.stride = sizeof(OdVertex);
        va[0].format = VK_FORMAT_R32G32B32_SFLOAT;
        va[1].location = 1;
        va[1].format = VK_FORMAT_A2B10G10R10_SNORM_PACK32;
        va[1].offset = offsetof(OdVertex, normal);
        va[2].location = 2;
        va[2].format = VK_FORMAT_A2B10G10R10_SNORM_PACK32;
        va[2].offset = offsetof(OdVertex, tangent);
        va[3].location = 3;
        va[3].format = VK_FORMAT_R32G32_SFLOAT;
        va[3].offset = offsetof(OdVertex, uv);
        va[4].location = 4;
        va[4].format = VK_FORMAT_R8G8B8A8_UNORM;
        va[4].offset = offsetof(OdVertex, color);
        vi.vertexBindingDescriptionCount = 1;
        vi.vertexAttributeDescriptionCount = 5;
    } else if (d->input == IN_NODE) {
        vb.stride = 16;
        vb.inputRate = VK_VERTEX_INPUT_RATE_INSTANCE;
        va[0].format = VK_FORMAT_R32G32B32A32_SFLOAT;
        vi.vertexBindingDescriptionCount = 1;
        vi.vertexAttributeDescriptionCount = 1;
    }
    memset(&ia, 0, sizeof ia);
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = d->strip ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    memset(&vp, 0, sizeof vp);
    vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount = 1;
    vp.scissorCount = 1;
    memset(&rs, 0, sizeof rs);
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.cullMode = d->cull ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;
    if (d->pass == 2) {
        rs.depthClampEnable = VK_TRUE; /* things between the light and the map's box still cast */
        rs.depthBiasEnable = VK_TRUE;
        rs.depthBiasConstantFactor = 1.5f;
        rs.depthBiasSlopeFactor = 2.0f;
    }
    memset(&ms, 0, sizeof ms);
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = d->pass == 0 ? o->samples : VK_SAMPLE_COUNT_1_BIT;
    ms.alphaToCoverageEnable = d->coverage ? VK_TRUE : VK_FALSE;
    memset(&ds, 0, sizeof ds);
    ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    ds.depthTestEnable = d->depth != DEPTH_NONE;
    ds.depthWriteEnable = d->depth == DEPTH_WRITE || d->depth == DEPTH_ALWAYS;
    ds.depthCompareOp = d->depth == DEPTH_ALWAYS ? VK_COMPARE_OP_ALWAYS
                        : d->depth == DEPTH_SAME ? VK_COMPARE_OP_EQUAL
                        : d->pass == 2           ? VK_COMPARE_OP_LESS_OR_EQUAL
                                                 : VK_COMPARE_OP_GREATER_OR_EQUAL;
    memset(&ba, 0, sizeof ba);
    ba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    if (d->mix == MIX_KEEP) {
        ba.colorWriteMask = 0;
    } else if (d->mix != MIX_NONE) {
        ba.blendEnable = VK_TRUE;
        ba.srcColorBlendFactor = d->mix == MIX_ALPHA ? VK_BLEND_FACTOR_SRC_ALPHA : VK_BLEND_FACTOR_ONE;
        ba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    }
    memset(&cb, 0, sizeof cb);
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = d->pass == 2 ? 0u : 1u;
    cb.pAttachments = &ba;
    memset(&dy, 0, sizeof dy);
    dy.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dy.dynamicStateCount = 2;
    dy.pDynamicStates = dyn;
    memset(&gi, 0, sizeof gi);
    gi.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    gi.stageCount = d->fs.words != NULL ? 2u : 1u;
    gi.pStages = st;
    gi.pVertexInputState = &vi;
    gi.pInputAssemblyState = &ia;
    gi.pViewportState = &vp;
    gi.pRasterizationState = &rs;
    gi.pMultisampleState = &ms;
    gi.pDepthStencilState = &ds;
    gi.pColorBlendState = &cb;
    gi.pDynamicState = &dy;
    gi.layout = o->draw_layout;
    gi.renderPass = d->pass == 0 ? o->solid_pass : (d->pass == 1 ? o->over_pass : (d->pass == 2 ? o->shadow_pass : r->post_pass));
    if (st[0].module != VK_NULL_HANDLE && (d->fs.words == NULL || st[1].module != VK_NULL_HANDLE)) {
        vr = r->f.vkCreateGraphicsPipelines(r->dev, r->cache, 1, &gi, NULL, out);
    }
    if (st[0].module != VK_NULL_HANDLE) {
        r->f.vkDestroyShaderModule(r->dev, st[0].module, NULL);
    }
    if (st[1].module != VK_NULL_HANDLE) {
        r->f.vkDestroyShaderModule(r->dev, st[1].module, NULL);
    }
    return vr == VK_SUCCESS;
}

static int make_pipes(SuOutdoor *o) {
    SuRenderer *r = o->r;
    const int cover = o->samples != VK_SAMPLE_COUNT_1_BIT;
    const PipeDef defs[OD_PIPE_COUNT] = {
        [OD_PIPE_MESH] = {CODE(mesh_vert), CODE(mesh_frag), 0, IN_MESH, 0, 1, DEPTH_WRITE, MIX_NONE, 0, 0},
        [OD_PIPE_MESH_2S] = {CODE(mesh_vert), CODE(mesh_frag), 0, IN_MESH, 0, 0, DEPTH_WRITE, MIX_NONE, 0, 0},
        [OD_PIPE_CUTOUT] = {CODE(mesh_vert), CODE(mesh_frag), 0, IN_MESH, 0, 0, DEPTH_SAME, MIX_NONE, 0, 1},
        [OD_PIPE_CUTOUT_DEPTH] = {CODE(mesh_vert), CODE(mesh_depth_frag), 0, IN_MESH, 0, 0, DEPTH_WRITE, MIX_KEEP, cover, 1},
        [OD_PIPE_GROUND] = {CODE(terrain_vert), CODE(terrain_frag), 0, IN_NODE, 0, 1, DEPTH_WRITE, MIX_NONE, 0, 0},
        [OD_PIPE_GRASS] = {CODE(grass_vert), CODE(grass_frag), 0, IN_NONE, 1, 0, DEPTH_WRITE, MIX_NONE, 0, 0},
        [OD_PIPE_SKY] = {CODE(full_vert), CODE(sky_frag), 0, IN_NONE, 0, 0, DEPTH_TEST, MIX_NONE, 0, 0},
        [OD_PIPE_UNDER] = {CODE(full_vert), CODE(under_frag), 1, IN_NONE, 0, 0, DEPTH_ALWAYS, MIX_NONE, 0, 0},
        [OD_PIPE_SEA] = {CODE(water_vert), CODE(water_frag), 1, IN_NODE, 0, 0, DEPTH_WRITE, MIX_ALPHA, 0, 0},
        [OD_PIPE_FX] = {CODE(fx_vert), CODE(fx_frag), 1, IN_NONE, 1, 0, DEPTH_TEST, MIX_PREMUL, 0, 0},
        [OD_PIPE_SHADOW] = {CODE(mesh_shadow_vert), {NULL, 0}, 2, IN_MESH, 0, 1, DEPTH_WRITE, MIX_NONE, 0, 0},
        [OD_PIPE_SHADOW_2S] = {CODE(mesh_shadow_vert), {NULL, 0}, 2, IN_MESH, 0, 0, DEPTH_WRITE, MIX_NONE, 0, 0},
        [OD_PIPE_SHADOW_CUT] = {CODE(mesh_shadow_vert), CODE(mesh_shadow_frag), 2, IN_MESH, 0, 0, DEPTH_WRITE, MIX_NONE, 0, 0},
        [OD_PIPE_SHADOW_GROUND] = {CODE(terrain_shadow_vert), {NULL, 0}, 2, IN_NODE, 0, 0, DEPTH_WRITE, MIX_NONE, 0, 0},
        [OD_PIPE_FINAL] = {CODE(full_vert), CODE(final_frag), 3, IN_NONE, 0, 0, DEPTH_NONE, MIX_NONE, 0, 0},
    };
    static const Code steps[OD_CS_COUNT] = {
        [OD_CS_CULL] = CODE(cull_comp),       [OD_CS_SKIN] = CODE(skin_comp),   [OD_CS_GRASS] = CODE(grass_comp),
        [OD_CS_WAVES] = CODE(waves_comp),     [OD_CS_NOISE] = CODE(noise_comp), [OD_CS_TRANS] = CODE(sky_lut_comp),
        [OD_CS_SKY] = CODE(sky_map_comp),     [OD_CS_LIGHT] = CODE(light_comp), [OD_CS_AO] = CODE(ao_comp),
        [OD_CS_BLOOM] = CODE(bloom_comp),     [OD_CS_EXPOSE] = CODE(expose_comp),
    };
    uint32_t i;
    for (i = 0; i < OD_CS_COUNT; i++) {
        VkComputePipelineCreateInfo ci;
        VkResult vr;
        memset(&ci, 0, sizeof ci);
        ci.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
        ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        ci.stage.module = module_of(o, steps[i]);
        ci.stage.pName = "main";
        ci.layout = o->compute_layout;
        if (ci.stage.module == VK_NULL_HANDLE) {
            return 0;
        }
        vr = r->f.vkCreateComputePipelines(r->dev, r->cache, 1, &ci, NULL, &o->cs[i]);
        r->f.vkDestroyShaderModule(r->dev, ci.stage.module, NULL);
        if (vr != VK_SUCCESS) {
            return 0;
        }
    }
    for (i = 0; i < OD_PIPE_COUNT; i++) {
        if (!make_pipe(o, &defs[i], &o->pipe[i])) {
            return 0;
        }
    }
    return 1;
}

/* ---------- fixed images and buffers ---------- */

static float random01(uint32_t *s) {
    *s = *s * 1664525u + 1013904223u;
    return (float)(*s >> 8) / 16777216.0f;
}

/* The sea is a fixed list of waves whose lengths divide the side of a square patch, so the patch tiles. */
static void make_waves(SuOutdoor *o, float dx, float dz) {
    static const float side[OD_WAVE_LAYERS] = {181.0f, 37.0f, 6.1f};
    static const float shortest[OD_WAVE_LAYERS] = {14.0f, 2.6f, 0.34f};
    static const float longest[OD_WAVE_LAYERS] = {62.0f, 11.0f, 2.1f};
    static const float height[OD_WAVE_LAYERS] = {0.150f, 0.052f, 0.0085f}; /* root mean square, m */
    static const float spread[OD_WAVE_LAYERS] = {0.55f, 0.95f, 1.45f};     /* around the swell's direction, radians */
    uint32_t seed = 20261u;
    uint32_t l, i;
    float base = atan2f(dz, dx);
    for (l = 0; l < OD_WAVE_LAYERS; l++) {
        float power = 0.0f;
        o->wave_len[l] = side[l];
        for (i = 0; i < OD_WAVES; i++) {
            float *w = o->wave_list[(l * OD_WAVES + i) * 2u];
            float f = ((float)i + random01(&seed)) / (float)OD_WAVES;
            float len = shortest[l] * powf(longest[l] / shortest[l], f);
            float a = base + (random01(&seed) + random01(&seed) - 1.0f) * spread[l] * 1.4f;
            float unit = 6.2831853f / side[l];
            float kx = roundf(cosf(a) * side[l] / len) * unit;
            float kz = roundf(sinf(a) * side[l] / len) * unit;
            float k = sqrtf(kx * kx + kz * kz);
            if (k < unit * 0.5f) {
                kx = unit;
                k = unit;
            }
            w[0] = kx;
            w[1] = kz;
            w[2] = powf(6.2831853f / k, 1.12f) * (0.6f + 0.8f * random01(&seed)); /* longer waves are higher */
            w[3] = sqrtf(9.81f * k);
            w[4] = random01(&seed) * 6.2831853f;
            w[5] = w[6] = w[7] = 0.0f;
            power += 0.5f * w[2] * w[2];
        }
        for (i = 0; i < OD_WAVES; i++) {
            o->wave_list[(l * OD_WAVES + i) * 2u][2] *= height[l] / sqrtf(power);
        }
    }
    o->wave_len[3] = 0.0f;
}

static void grid_indices(uint16_t *dst, uint32_t cells) {
    uint32_t x, z;
    for (z = 0; z < cells; z++) {
        for (x = 0; x < cells; x++) {
            uint16_t a = (uint16_t)(z * (cells + 1u) + x);
            uint16_t b = (uint16_t)(a + 1u);
            uint16_t c = (uint16_t)(a + cells + 1u);
            uint16_t d = (uint16_t)(c + 1u);
            *dst++ = a; /* seen from above, counter-clockwise */
            *dst++ = c;
            *dst++ = b;
            *dst++ = b;
            *dst++ = c;
            *dst++ = d;
        }
    }
}

static int make_fixed(SuOutdoor *o) {
    SuRenderer *r = o->r;
    const VkBufferUsageFlags store = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    const VkBufferUsageFlags indirect = store | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
    const VkImageUsageFlags made = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                                   VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    const SuOutdoorDesc *d = &o->desc;
    const uint32_t ground_indices = 32u * 32u * 6u;
    VkDeviceSize stage;
    ImageSpec s;
    Up u;
    static Writes w;
    uint32_t i;
    float *f;
    uint16_t *ix;
    o->blade_cap = d->max_blades / 2u;
    o->visible_room = d->max_visible;
    if (!su_rvk_make_buffer(r, ((VkDeviceSize)d->max_vertices + d->max_figure_vertices) * sizeof(OdVertex), VERTEX_POOL, LOCAL, &o->vb) ||
        !su_rvk_make_buffer(r, (VkDeviceSize)d->max_indices * 4u, VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                            LOCAL, &o->ib) ||
        !su_rvk_make_buffer(r, (VkDeviceSize)d->max_figure_vertices * sizeof(SuOutdoorWeights), store, LOCAL, &o->weights) ||
        !su_rvk_make_buffer(r, (VkDeviceSize)d->max_instances * sizeof(OdInst), store, LOCAL, &o->insts) ||
        !su_rvk_make_buffer(r, OD_MAX_DRAWS * sizeof(OdDraw), store, LOCAL, &o->draws) ||
        !su_rvk_make_buffer(r, ((VkDeviceSize)d->max_visible + OD_MAX_FIGURE_DRAWS) * 4u, store, LOCAL, &o->visible) ||
        !su_rvk_make_buffer(r, OD_MAX_MATERIALS * sizeof(OdMaterial), store, LOCAL, &o->materials) ||
        !su_rvk_make_buffer(r, OD_MAX_MESHES * sizeof(OdMeshGpu), store, LOCAL, &o->meshes_gpu) ||
        !su_rvk_make_buffer(r, (OD_VIEWS * OD_MAX_DRAWS + OD_MAX_FIGURE_DRAWS) * sizeof(VkDrawIndexedIndirectCommand), indirect, LOCAL,
                            &o->cmds) ||
        !su_rvk_make_buffer(r, 256, store, LOCAL, &o->light_state) ||
        !su_rvk_make_buffer(r, (VkDeviceSize)o->blade_cap * 2u * 16u, store, LOCAL, &o->blades) ||
        !su_rvk_make_buffer(r, 2u * sizeof(VkDrawIndirectCommand), indirect, LOCAL, &o->grass_cmd) ||
        !su_rvk_make_buffer(r, OD_MAX_BONES * 48u, store, LOCAL, &o->bones) ||
        !su_rvk_make_buffer(r, sizeof o->wave_list, store, LOCAL, &o->waves) ||
        !su_rvk_make_buffer(r, (VkDeviceSize)(ground_indices + o->sea_indices) * 2u,
                            VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, LOCAL, &o->grid_ib)) {
        return 0;
    }
    o->sea_first = ground_indices;
    o->off_cmds = (VkDeviceSize)(OD_MAX_MOVING + OD_MAX_FIGURES) * sizeof(OdInst);
    o->off_visible = o->off_cmds + (OD_VIEWS * OD_MAX_DRAWS + OD_MAX_FIGURE_DRAWS) * sizeof(VkDrawIndexedIndirectCommand);
    o->off_bones = (o->off_visible + OD_MAX_FIGURE_DRAWS * 4u + 15u) & ~(VkDeviceSize)15u;
    o->off_grass = o->off_bones + OD_MAX_BONES * 48u;
    stage = o->off_grass + 2u * sizeof(VkDrawIndirectCommand) + sizeof o->wave_list;
    for (i = 0; i < FRAMES_IN_FLIGHT; i++) {
        OdSpare *p = &o->spare[i];
        if (!su_rvk_make_buffer(r, sizeof(OdGlobals), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, HOST, &p->ubo) ||
            !su_rvk_make_buffer(r, stage, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, HOST, &p->stage) ||
            !su_rvk_make_buffer(r, OD_MAX_GROUND_NODES * 16u, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, HOST, &p->ground_nodes) ||
            !su_rvk_make_buffer(r, OD_MAX_SEA_NODES * 16u, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, HOST, &p->sea_nodes) ||
            !su_rvk_make_buffer(r, SU_OUTDOOR_MAX_PUFFS * sizeof(SuOutdoorPuff), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, HOST, &p->puffs)) {
            return 0;
        }
        if (r->info.timestamps) {
            VkQueryPoolCreateInfo qi;
            memset(&qi, 0, sizeof qi);
            qi.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
            qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
            qi.queryCount = OD_STAMPS;
            if (r->f.vkCreateQueryPool(r->dev, &qi, NULL, &p->stamps) != VK_SUCCESS) {
                p->stamps = VK_NULL_HANDLE;
            }
        }
    }
    memset(&s, 0, sizeof s);
    s.usage = made;
    s.w = s.h = 512;
    s.levels = level_count(512, 512);
    s.format = VK_FORMAT_R8G8B8A8_UNORM;
    s.each_level = 1;
    if (!image_make(o, &s, &o->noise)) return 0;
    s.w = s.h = s.d = o->low ? 64u : 96u;
    s.levels = 1;
    if (!image_make(o, &s, &o->block)) return 0;
    s.d = 1;
    s.w = 256;
    s.h = 64;
    s.format = VK_FORMAT_R16G16B16A16_SFLOAT;
    if (!image_make(o, &s, &o->trans)) return 0;
    s.w = s.h = OD_WAVE_SIZE;
    s.layers = OD_WAVE_LAYERS;
    s.array = 1;
    s.levels = level_count(OD_WAVE_SIZE, OD_WAVE_SIZE);
    if (!image_make(o, &s, &o->wave_d) || !image_make(o, &s, &o->wave_n)) return 0;
    s.layers = 1;
    s.array = 0;
    s.w = s.h = d->sky_size;
    s.levels = o->sky_levels = level_count(d->sky_size, d->sky_size);
    for (i = 0; i < OD_SKIES; i++) {
        if (!image_make(o, &s, &o->sky[i])) return 0;
    }
    memset(&s, 0, sizeof s);
    s.w = s.h = o->shadow_size;
    s.layers = o->cascades;
    s.array = 1;
    s.format = r->shadow_format;
    s.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    if (!image_make(o, &s, &o->shadow)) return 0;
    for (i = 0; i < o->cascades; i++) {
        VkImageViewCreateInfo vi;
        VkFramebufferCreateInfo fi;
        memset(&vi, 0, sizeof vi);
        vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        vi.image = o->shadow.img;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = r->shadow_format;
        vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        vi.subresourceRange.levelCount = 1;
        vi.subresourceRange.baseArrayLayer = i;
        vi.subresourceRange.layerCount = 1;
        if (r->f.vkCreateImageView(r->dev, &vi, NULL, &o->shadow_layer[i]) != VK_SUCCESS) return 0;
        memset(&fi, 0, sizeof fi);
        fi.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fi.renderPass = o->shadow_pass;
        fi.attachmentCount = 1;
        fi.pAttachments = &o->shadow_layer[i];
        fi.width = fi.height = o->shadow_size;
        fi.layers = 1;
        if (r->f.vkCreateFramebuffer(r->dev, &fi, NULL, &o->shadow_fb[i]) != VK_SUCCESS) return 0;
    }
    make_waves(o, 1.0f, 0.0f);
    up_begin(&u, o);
    f = up_buffer(&u, &o->waves, 0, sizeof o->wave_list);
    if (f != NULL) memcpy(f, o->wave_list, sizeof o->wave_list);
    f = up_buffer(&u, &o->light_state, 0, 256);
    if (f != NULL) {
        memset(f, 0, 256);
        f[9 * 4 + 3] = 0.1f; /* exposure until the first picture has been measured */
    }
    ix = up_buffer(&u, &o->grid_ib, 0, (VkDeviceSize)(ground_indices + o->sea_indices) * 2u);
    if (ix != NULL) {
        grid_indices(ix, 32);
        grid_indices(ix + ground_indices, o->sea_cells);
    }
    if (u.ok) {
        const OdImage *general[8];
        uint32_t n = 0;
        general[n++] = &o->noise;
        general[n++] = &o->block;
        general[n++] = &o->trans;
        general[n++] = &o->wave_d;
        general[n++] = &o->wave_n;
        for (i = 0; i < OD_SKIES; i++) general[n++] = &o->sky[i];
        for (i = 0; i < n; i++) image_layout(o, u.cmd, general[i], VK_IMAGE_LAYOUT_UNDEFINED, GENERAL);
    }
    if (!up_end(&u)) return 0;
    w.n = 0;
    put_store(&w, o->pass_set[OD_SET_CULL], 0, &o->meshes_gpu);
    put_store(&w, o->pass_set[OD_SET_CULL], 1, &o->cmds);
    put_store(&w, o->pass_set[OD_SET_CULL], 2, &o->visible);
    put_store(&w, o->pass_set[OD_SET_SKIN], 0, &o->vb);
    put_store(&w, o->pass_set[OD_SET_SKIN], 1, &o->weights);
    put_store(&w, o->pass_set[OD_SET_SKIN], 2, &o->bones);
    put_store(&w, o->pass_set[OD_SET_GRASS], 0, &o->blades);
    put_store(&w, o->pass_set[OD_SET_GRASS], 1, &o->grass_cmd);
    put_store(&w, o->pass_set[OD_SET_WAVES], 0, &o->waves);
    put_image(&w, o->pass_set[OD_SET_WAVES], 6, 0, o->wave_d.level[0], VK_NULL_HANDLE, GENERAL);
    put_image(&w, o->pass_set[OD_SET_WAVES], 7, 0, o->wave_n.level[0], VK_NULL_HANDLE, GENERAL);
    put_image(&w, o->pass_set[OD_SET_NOISE], 6, 0, o->noise.level[0], VK_NULL_HANDLE, GENERAL);
    put_image(&w, o->pass_set[OD_SET_NOISE], 7, 0, o->block.level[0], VK_NULL_HANDLE, GENERAL);
    put_image(&w, o->pass_set[OD_SET_TRANS], 6, 0, o->trans.level[0], VK_NULL_HANDLE, GENERAL);
    for (i = 0; i < OD_SKIES; i++) {
        put_image(&w, o->pass_set[OD_SET_SKY0 + i], 6, 0, o->sky[i].level[0], VK_NULL_HANDLE, GENERAL);
        put_image(&w, o->pass_set[OD_SET_SKY0 + i], 10, 0, o->block.view, o->repeat, GENERAL);
    }
    put_all(o, &w);
    write_global(o);
    return 1;
}

/* ---------- targets ---------- */

static void free_targets(SuOutdoor *o) {
    SuRenderer *r = o->r;
    uint32_t i;
    if (o->fb_solid != VK_NULL_HANDLE) r->f.vkDestroyFramebuffer(r->dev, o->fb_solid, NULL);
    if (o->fb_over != VK_NULL_HANDLE) r->f.vkDestroyFramebuffer(r->dev, o->fb_over, NULL);
    o->fb_solid = o->fb_over = VK_NULL_HANDLE;
    image_free(o, &o->ms_color);
    image_free(o, &o->ms_depth);
    image_free(o, &o->scene);
    image_free(o, &o->depth);
    image_free(o, &o->over_depth);
    image_free(o, &o->hdr);
    image_free(o, &o->ao);
    for (i = 0; i < OD_BLOOM; i++) image_free(o, &o->bloom[i]);
    o->out_w = o->out_h = 0;
}

uint32_t od_targets(SuOutdoor *o) {
    SuRenderer *r = o->r;
    const VkImageUsageFlags color = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    const VkImageUsageFlags depth = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    const int several = o->samples != VK_SAMPLE_COUNT_1_BIT;
    VkFramebufferCreateInfo fi;
    VkImageView at[4];
    ImageSpec s;
    Up u;
    static Writes w;
    uint32_t i;
    int ok = 1;
    if (o->out_w == r->width && o->out_h == r->height) {
        return SU_OK;
    }
    (void)r->f.vkDeviceWaitIdle(r->dev);
    free_targets(o);
    o->w = (uint32_t)((float)r->width * o->desc.render_scale + 0.5f);
    o->h = (uint32_t)((float)r->height * o->desc.render_scale + 0.5f);
    o->w = o->w > 16u ? o->w : 16u;
    o->h = o->h > 16u ? o->h : 16u;
    memset(&s, 0, sizeof s);
    s.w = o->w;
    s.h = o->h;
    if (several) {
        s.samples = o->samples;
        s.format = o->hdr_format;
        s.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT;
        ok = image_make(o, &s, &o->ms_color);
        s.format = o->depth_format;
        s.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT;
        ok = ok && image_make(o, &s, &o->ms_depth);
        s.samples = VK_SAMPLE_COUNT_1_BIT;
    }
    s.format = o->hdr_format;
    s.usage = color;
    ok = ok && image_make(o, &s, &o->scene) && image_make(o, &s, &o->hdr);
    s.format = o->depth_format;
    s.usage = depth;
    ok = ok && image_make(o, &s, &o->depth) && image_make(o, &s, &o->over_depth);
    s.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    s.each_level = 1;
    s.format = VK_FORMAT_R8_UNORM;
    s.w = (o->w + 1u) / 2u;
    s.h = (o->h + 1u) / 2u;
    ok = ok && image_make(o, &s, &o->ao);
    s.format = VK_FORMAT_R16G16B16A16_SFLOAT;
    for (i = 0; i < OD_BLOOM && ok; i++) {
        s.w = o->w >> (i + 1u) > 0u ? o->w >> (i + 1u) : 1u;
        s.h = o->h >> (i + 1u) > 0u ? o->h >> (i + 1u) : 1u;
        ok = image_make(o, &s, &o->bloom[i]);
    }
    if (ok) {
        memset(&fi, 0, sizeof fi);
        fi.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fi.pAttachments = at;
        fi.width = o->w;
        fi.height = o->h;
        fi.layers = 1;
        fi.renderPass = o->solid_pass;
        fi.attachmentCount = several ? 4u : 2u;
        at[0] = several ? o->ms_color.view : o->scene.view;
        at[1] = several ? o->ms_depth.view : o->depth.view;
        at[2] = o->scene.view;
        at[3] = o->depth.view;
        ok = r->f.vkCreateFramebuffer(r->dev, &fi, NULL, &o->fb_solid) == VK_SUCCESS;
        fi.renderPass = o->over_pass;
        fi.attachmentCount = 2;
        at[0] = o->hdr.view;
        at[1] = o->over_depth.view;
        ok = ok && r->f.vkCreateFramebuffer(r->dev, &fi, NULL, &o->fb_over) == VK_SUCCESS;
    }
    if (!ok) {
        free_targets(o);
        return od_fail(o, SU_E_RESOURCE_LIMIT, "device memory for a %u x %u picture", (unsigned)o->w, (unsigned)o->h);
    }
    up_begin(&u, o);
    if (u.ok) {
        image_layout(o, u.cmd, &o->ao, VK_IMAGE_LAYOUT_UNDEFINED, GENERAL);
        for (i = 0; i < OD_BLOOM; i++) image_layout(o, u.cmd, &o->bloom[i], VK_IMAGE_LAYOUT_UNDEFINED, GENERAL);
    }
    if (!up_end(&u)) {
        free_targets(o);
        return od_fail(o, SU_E_RESOURCE_LIMIT, "preparing the picture's images failed");
    }
    w.n = 0;
    for (i = 0; i < FRAMES_IN_FLIGHT; i++) {
        put_image(&w, o->spare[i].over, 0, 0, o->scene.view, o->clamp, READ);
        put_image(&w, o->spare[i].over, 1, 0, o->depth.view, o->nearest, DEPTH_READ);
        put_image(&w, o->spare[i].over, 2, 0, o->ao.view, o->clamp, GENERAL);
    }
    put_image(&w, o->final_set, 0, 0, o->hdr.view, o->clamp, READ);
    put_image(&w, o->final_set, 1, 0, o->bloom[0].view, o->clamp, GENERAL);
    put_image(&w, o->pass_set[OD_SET_AO], 6, 0, o->ao.level[0], VK_NULL_HANDLE, GENERAL);
    put_image(&w, o->pass_set[OD_SET_AO], 10, 0, o->depth.view, o->nearest, DEPTH_READ);
    put_image(&w, o->pass_set[OD_SET_EXPOSE], 10, 0, o->bloom[3].view, o->clamp, GENERAL);
    for (i = 0; i < OD_BLOOM; i++) {
        put_image(&w, o->pass_set[OD_SET_BLOOM_DOWN + i], 6, 0, o->bloom[i].level[0], VK_NULL_HANDLE, GENERAL);
        put_image(&w, o->pass_set[OD_SET_BLOOM_DOWN + i], 10, 0, i == 0u ? o->hdr.view : o->bloom[i - 1u].view, o->clamp,
                  i == 0u ? READ : GENERAL);
        put_image(&w, o->pass_set[OD_SET_BLOOM_DOWN + i], 11, 0, o->bloom[i].view, o->clamp, GENERAL);
        if (i + 1u < OD_BLOOM) {
            put_image(&w, o->pass_set[OD_SET_BLOOM_UP + i], 6, 0, o->bloom[i].level[0], VK_NULL_HANDLE, GENERAL);
            put_image(&w, o->pass_set[OD_SET_BLOOM_UP + i], 10, 0, o->bloom[i + 1u].view, o->clamp, GENERAL);
            put_image(&w, o->pass_set[OD_SET_BLOOM_UP + i], 11, 0, o->bloom[i].view, o->clamp, GENERAL);
        }
    }
    put_all(o, &w);
    o->out_w = r->width;
    o->out_h = r->height;
    return SU_OK;
}

/* ---------- creation ---------- */

uint32_t su_outdoor_create(SuRenderer *r, const SuOutdoorDesc *desc, SuOutdoor **out, char message[256]) {
    SuOutdoor *o;
    SuOutdoorDesc *d;
    VkSampleCountFlags can;
    const char *step = NULL;
    if (message != NULL) message[0] = '\0';
    if (r == NULL || desc == NULL || out == NULL || desc->struct_size != sizeof *desc) {
        return SU_E_INVALID_ARGUMENT;
    }
    *out = NULL;
    if (r->outdoor_missing[0] != '\0') {
        if (message != NULL) snprintf(message, 256, "outdoor scenes need %s", r->outdoor_missing);
        return SU_E_UNSUPPORTED_METHOD;
    }
    o = calloc(1, sizeof *o);
    if (o == NULL) {
        return SU_E_RESOURCE_LIMIT;
    }
    o->r = r;
    o->desc = *desc;
    d = &o->desc;
    o->low = (d->flags & SU_OUTDOOR_LOW) != 0u;
#define DEFAULT(field, high, low_) if (d->field == 0u) d->field = o->low ? (low_) : (high)
    DEFAULT(samples, 4u, 1u);
    DEFAULT(shadow_size, 1536u, 1024u);
    DEFAULT(max_vertices, 6000000u, 6000000u);
    DEFAULT(max_indices, 24000000u, 24000000u);
    DEFAULT(max_instances, 65536u, 65536u);
    DEFAULT(max_visible, 4000000u, 4000000u);
    DEFAULT(max_figure_vertices, 1500000u, 1500000u);
    DEFAULT(max_textures, 1024u, 1024u);
    DEFAULT(max_blades, 160000u, 40000u);
    DEFAULT(sky_size, 1536u, 768u);
#undef DEFAULT
    if (!(d->render_scale > 0.0f)) d->render_scale = 1.0f;
    if (d->render_scale < 0.25f || d->render_scale > 1.0f || (d->samples != 1u && d->samples != 2u && d->samples != 4u) ||
        d->shadow_size < 256u || d->shadow_size > 8192u || d->sky_size < 64u || d->sky_size > 4096u || d->max_blades < 1024u ||
        d->max_instances < OD_MAX_MOVING + OD_MAX_FIGURES || d->max_instances > (1u << 20)) {
        free(o);
        if (message != NULL) snprintf(message, 256, "a value of SuOutdoorDesc is out of range");
        return SU_E_INVALID_ARGUMENT;
    }
    can = r->props.limits.framebufferColorSampleCounts & r->props.limits.framebufferDepthSampleCounts;
    while (d->samples > 1u && (can & d->samples) == 0u) d->samples /= 2u;
    o->samples = (VkSampleCountFlagBits)d->samples;
    o->hdr_format = o->low ? VK_FORMAT_B10G11R11_UFLOAT_PACK32 : VK_FORMAT_R16G16B16A16_SFLOAT;
    o->depth_format = VK_FORMAT_D32_SFLOAT;
    o->cascades = o->low ? 3u : 4u;
    o->shadow_size = d->shadow_size;
    o->sea_cells = o->low ? 32u : 64u;
    o->sea_indices = o->sea_cells * o->sea_cells * 6u;
    o->meshes = calloc(OD_MAX_MESHES, sizeof *o->meshes);
    o->mats = calloc(OD_MAX_MATERIALS, sizeof *o->mats);
    o->mat_ids = calloc(OD_MAX_MATERIALS, sizeof *o->mat_ids);
    o->tex_ids = calloc(d->max_textures, sizeof *o->tex_ids);
    o->textures = calloc(d->max_textures, sizeof *o->textures);
    o->draw_table = calloc(OD_MAX_DRAWS, sizeof *o->draw_table);
    o->draw_refs = calloc(OD_MAX_DRAWS, sizeof *o->draw_refs);
    o->mesh_dynamic = calloc(OD_MAX_MESHES, sizeof *o->mesh_dynamic);
    o->placed = calloc(d->max_instances, sizeof *o->placed);
    if (o->meshes == NULL || o->mats == NULL || o->mat_ids == NULL || o->tex_ids == NULL || o->textures == NULL ||
        o->draw_table == NULL || o->draw_refs == NULL || o->mesh_dynamic == NULL || o->placed == NULL) {
        step = "memory";
    } else if (!make_layouts(o)) {
        step = "descriptor layouts";
    } else if (!make_samplers(o)) {
        step = "samplers";
    } else if (!make_pass(o, 0, &o->solid_pass) || !make_pass(o, 1, &o->over_pass) || !make_pass(o, 2, &o->shadow_pass)) {
        step = "render passes";
    } else if (!make_pipes(o)) {
        step = "pipelines";
    } else if (!make_fixed(o)) {
        step = "buffers and images";
    }
    if (step != NULL) {
        if (message != NULL) snprintf(message, 256, "outdoor scene: %s could not be created", step);
        su_outdoor_destroy(o);
        return SU_E_RESOURCE_LIMIT;
    }
    /* material 0 stands in for models without one */
    o->mats[0].color[0] = o->mats[0].color[1] = o->mats[0].color[2] = 0.5f;
    o->mats[0].color[3] = 1.0f;
    o->mats[0].albedo = o->mats[0].normal = o->mats[0].arm = UINT32_MAX;
    o->mats[0].rough = 0.8f;
    o->mats[0].normal_scale = 1.0f;
    o->material_count = 1;
    o->layout_dirty = 1;
    o->last_wave_height = 1.0f;
    o->stats.gpu_prepare_ms = o->stats.gpu_shadow_ms = o->stats.gpu_solid_ms = o->stats.gpu_contact_ms = -1.0;
    o->stats.gpu_sea_ms = o->stats.gpu_finish_ms = o->stats.gpu_total_ms = -1.0;
    *out = o;
    return SU_OK;
}

void su_outdoor_destroy(SuOutdoor *o) {
    SuRenderer *r;
    Buffer *b[15];
    uint32_t i;
    if (o == NULL) {
        return;
    }
    r = o->r;
    (void)r->f.vkDeviceWaitIdle(r->dev);
    free_targets(o);
    for (i = 0; i < OD_CASCADES; i++) {
        if (o->shadow_fb[i] != VK_NULL_HANDLE) r->f.vkDestroyFramebuffer(r->dev, o->shadow_fb[i], NULL);
        if (o->shadow_layer[i] != VK_NULL_HANDLE) r->f.vkDestroyImageView(r->dev, o->shadow_layer[i], NULL);
    }
    image_free(o, &o->shadow);
    image_free(o, &o->noise);
    image_free(o, &o->block);
    image_free(o, &o->trans);
    image_free(o, &o->wave_d);
    image_free(o, &o->wave_n);
    for (i = 0; i < OD_SKIES; i++) image_free(o, &o->sky[i]);
    image_free(o, &o->img_height);
    image_free(o, &o->img_shares0);
    image_free(o, &o->img_shares1);
    image_free(o, &o->img_shade);
    image_free(o, &o->img_albedo);
    image_free(o, &o->img_detail);
    for (i = 0; i < o->texture_count; i++) image_free(o, &o->textures[i]);
    for (i = 0; i < o->block_count; i++) r->f.vkFreeMemory(r->dev, o->blocks[i].mem, NULL);
    b[0] = &o->vb;
    b[1] = &o->ib;
    b[2] = &o->weights;
    b[3] = &o->insts;
    b[4] = &o->draws;
    b[5] = &o->visible;
    b[6] = &o->materials;
    b[7] = &o->meshes_gpu;
    b[8] = &o->cmds;
    b[9] = &o->light_state;
    b[10] = &o->blades;
    b[11] = &o->grass_cmd;
    b[12] = &o->bones;
    b[13] = &o->waves;
    b[14] = &o->grid_ib;
    for (i = 0; i < 15u; i++) su_rvk_free_buffer(r, b[i]);
    for (i = 0; i < FRAMES_IN_FLIGHT; i++) {
        OdSpare *p = &o->spare[i];
        su_rvk_free_buffer(r, &p->ubo);
        su_rvk_free_buffer(r, &p->stage);
        su_rvk_free_buffer(r, &p->ground_nodes);
        su_rvk_free_buffer(r, &p->sea_nodes);
        su_rvk_free_buffer(r, &p->puffs);
        if (p->stamps != VK_NULL_HANDLE) r->f.vkDestroyQueryPool(r->dev, p->stamps, NULL);
    }
    for (i = 0; i < OD_CS_COUNT; i++) {
        if (o->cs[i] != VK_NULL_HANDLE) r->f.vkDestroyPipeline(r->dev, o->cs[i], NULL);
    }
    for (i = 0; i < OD_PIPE_COUNT; i++) {
        if (o->pipe[i] != VK_NULL_HANDLE) r->f.vkDestroyPipeline(r->dev, o->pipe[i], NULL);
    }
#define GONE(fn, handle) if (o->handle != VK_NULL_HANDLE) r->f.fn(r->dev, o->handle, NULL)
    GONE(vkDestroyRenderPass, solid_pass);
    GONE(vkDestroyRenderPass, over_pass);
    GONE(vkDestroyRenderPass, shadow_pass);
    GONE(vkDestroyPipelineLayout, draw_layout);
    GONE(vkDestroyPipelineLayout, compute_layout);
    GONE(vkDestroyDescriptorPool, pool);
    GONE(vkDestroyDescriptorPool, bind_pool);
    GONE(vkDestroyDescriptorSetLayout, global_dsl);
    GONE(vkDestroyDescriptorSetLayout, pass_dsl);
    GONE(vkDestroyDescriptorSetLayout, input_dsl);
    GONE(vkDestroySampler, repeat);
    GONE(vkDestroySampler, clamp);
    GONE(vkDestroySampler, nearest);
    GONE(vkDestroySampler, compare);
#undef GONE
    free(o->blocks);
    free(o->meshes);
    free(o->subs);
    free(o->mats);
    free(o->mat_ids);
    free(o->tex_ids);
    free(o->textures);
    free(o->placed);
    free(o->draw_table);
    free(o->draw_refs);
    free(o->mesh_dynamic);
    free(o->height);
    free(o->node_lo);
    free(o->node_hi);
    free(o);
}

/* ---------- packs ---------- */

uint32_t od_snorm3(const float v[3], uint32_t top) {
    float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    uint32_t p = top << 30;
    uint32_t i;
    for (i = 0; i < 3u; i++) {
        float x = l > 1e-12f ? v[i] / l : (i == 1u ? 1.0f : 0.0f);
        p |= ((uint32_t)(int32_t)lrintf(x * 511.0f) & 1023u) << (i * 10u);
    }
    return p;
}

static uint32_t find_id(const uint64_t *ids, uint32_t n, uint64_t id) {
    uint32_t i;
    for (i = 0; i < n; i++) {
        if (ids[i] == id) return i;
    }
    return UINT32_MAX;
}

static uint32_t add_texture(SuOutdoor *o, Up *u, const SuAssetPak *pak, uint64_t id) {
    SuAssetTextureView t;
    ImageSpec s;
    OdImage *m;
    static Writes w;
    uint32_t i;
    if (find_id(o->tex_ids, o->texture_count, id) != UINT32_MAX) {
        return SU_OK;
    }
    if (o->texture_count >= o->desc.max_textures) {
        return od_fail(o, SU_E_RESOURCE_LIMIT, "more than %u textures", (unsigned)o->desc.max_textures);
    }
    if (su_asset_pak_texture(pak, id, &t) != SU_OK) {
        return od_fail(o, SU_E_INVALID_ARGUMENT, "texture missing from its pack");
    }
    memset(&s, 0, sizeof s);
    s.w = t.header->width;
    s.h = t.header->height;
    s.levels = t.header->mip_count;
    s.format = texture_format(t.header->format);
    s.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    s.shared = 1;
    if (s.format == VK_FORMAT_UNDEFINED) {
        return od_fail(o, SU_E_UNSUPPORTED_METHOD, "texture format %s", su_asset_texture_format_name(t.header->format));
    }
    m = &o->textures[o->texture_count];
    if (!image_make(o, &s, m)) {
        image_free(o, m);
        return od_fail(o, SU_E_RESOURCE_LIMIT, "device memory for a %u x %u texture", (unsigned)s.w, (unsigned)s.h);
    }
    if (u->ok) image_layout(o, u->cmd, m, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    for (i = 0; i < s.levels; i++) {
        up_level(u, m, 0, i, t.mip_data[i], t.mip_size[i]);
    }
    if (u->ok) image_layout(o, u->cmd, m, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, READ);
    w.n = 0;
    for (i = 0; i < FRAMES_IN_FLIGHT; i++) {
        put_image(&w, o->spare[i].global, 20, o->texture_count, m->view, o->repeat, READ);
    }
    put_all(o, &w);
    o->tex_ids[o->texture_count++] = id;
    return SU_OK;
}

static uint32_t add_material(SuOutdoor *o, const SuAssetPak *pak, uint64_t id) {
    SuAssetMaterial a;
    OdMaterial *m;
    if (find_id(o->mat_ids, o->material_count, id) != UINT32_MAX) {
        return SU_OK;
    }
    if (o->material_count >= OD_MAX_MATERIALS) {
        return od_fail(o, SU_E_RESOURCE_LIMIT, "more than %u materials", OD_MAX_MATERIALS);
    }
    if (su_asset_pak_material(pak, id, &a) != SU_OK) {
        return od_fail(o, SU_E_INVALID_ARGUMENT, "material missing from its pack");
    }
    m = &o->mats[o->material_count];
    memcpy(m->color, a.base_color, sizeof m->color);
    m->albedo = a.texture[SU_ASSET_SLOT_BASE_COLOR] != 0u ? find_id(o->tex_ids, o->texture_count, a.texture[SU_ASSET_SLOT_BASE_COLOR])
                                                          : UINT32_MAX;
    m->normal = a.texture[SU_ASSET_SLOT_NORMAL] != 0u ? find_id(o->tex_ids, o->texture_count, a.texture[SU_ASSET_SLOT_NORMAL]) : UINT32_MAX;
    m->arm = a.texture[SU_ASSET_SLOT_METAL_ROUGH] != 0u ? find_id(o->tex_ids, o->texture_count, a.texture[SU_ASSET_SLOT_METAL_ROUGH])
                                                        : UINT32_MAX;
    m->flags = 0;
    m->rough = a.roughness;
    m->metal = a.metallic;
    m->normal_scale = a.normal_scale;
    m->cutoff = a.alpha_mode == SU_ASSET_ALPHA_OPAQUE ? 0.0f : (a.alpha_cutoff > 0.0f ? a.alpha_cutoff : 0.5f);
    m->emissive[0] = a.emissive[0] * a.emissive_strength;
    m->emissive[1] = a.emissive[1] * a.emissive_strength;
    m->emissive[2] = a.emissive[2] * a.emissive_strength;
    m->emissive[3] = 1.0f;
    o->mat_ids[o->material_count++] = id;
    o->mats_dirty = 1;
    return SU_OK;
}

static uint8_t byte_of(float x) {
    return (uint8_t)(x <= 0.0f ? 0.0f : (x >= 1.0f ? 255.0f : x * 255.0f + 0.5f));
}

static uint32_t add_model(SuOutdoor *o, Up *u, const SuAssetPak *pak, uint64_t id) {
    SuAssetModelView v;
    const SuAssetModelNode *n;
    const float *t;
    OdMesh *m;
    float cx, cy, cz;
    float grow;
    uint32_t l;
    if (su_outdoor_model(o, id) != SU_OUTDOOR_NO_MODEL) {
        return SU_OK;
    }
    if (o->mesh_count >= OD_MAX_MESHES) {
        return od_fail(o, SU_E_RESOURCE_LIMIT, "more than %u models", OD_MAX_MESHES);
    }
    if (su_asset_pak_model(pak, id, &v) != SU_OK || v.header->node_count != 1u) {
        return od_fail(o, SU_E_INVALID_ARGUMENT, "a model needs exactly one node");
    }
    n = &v.nodes[0];
    t = n->transform;
    m = &o->meshes[o->mesh_count];
    memset(m, 0, sizeof *m);
    m->id = id;
    m->lods = n->lod_count;
    m->min_size = 0.004f;
    m->shadow_min = 0.012f;
    m->weights = UINT32_MAX;
    grow = sqrtf(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]);
    for (l = 0; l < n->lod_count; l++) {
        SuAssetMeshView a;
        const SuAssetVertexColor *colors = NULL;
        OdLod *lod = &m->lod[l];
        OdVertex *dst;
        uint32_t *ix;
        uint32_t i;
        if (su_asset_pak_mesh(pak, n->lod_mesh[l], &a) != SU_OK) {
            return od_fail(o, SU_E_INVALID_ARGUMENT, "mesh missing from its pack");
        }
        (void)su_asset_pak_mesh_colors(pak, n->lod_mesh[l], &colors);
        m->lod_size[l] = l == 0u ? 1.0f : n->lod_screen[l];
        if (l == 0u) {
            cx = a.header->center[0];
            cy = a.header->center[1];
            cz = a.header->center[2];
            m->sphere[0] = t[0] * cx + t[4] * cy + t[8] * cz + t[12];
            m->sphere[1] = t[1] * cx + t[5] * cy + t[9] * cz + t[13];
            m->sphere[2] = t[2] * cx + t[6] * cy + t[10] * cz + t[14];
            m->sphere[3] = a.header->radius * grow;
        }
        if (o->vertex_count + a.header->vertex_count > o->desc.max_vertices ||
            o->index_count + a.header->index_count > o->desc.max_indices) {
            return od_fail(o, SU_E_RESOURCE_LIMIT, "the model pools are full (%u vertices, %u indices)", (unsigned)o->vertex_count,
                           (unsigned)o->index_count);
        }
        if (o->sub_count + a.header->submesh_count > o->sub_cap) {
            uint32_t cap = (o->sub_cap + a.header->submesh_count) * 2u + 64u;
            OdSub *grown = realloc(o->subs, cap * sizeof *grown);
            if (grown == NULL) {
                return od_fail(o, SU_E_RESOURCE_LIMIT, "memory");
            }
            o->subs = grown;
            o->sub_cap = cap;
        }
        lod->first_vertex = o->vertex_count;
        lod->vertex_count = a.header->vertex_count;
        lod->first_sub = o->sub_count;
        lod->sub_count = a.header->submesh_count;
        lod->first_weight = l == 0u ? 0u : m->lod[l - 1u].first_weight + m->lod[l - 1u].vertex_count;
        dst = up_buffer(u, &o->vb, (VkDeviceSize)o->vertex_count * sizeof *dst, (VkDeviceSize)a.header->vertex_count * sizeof *dst);
        if (dst == NULL) {
            return od_fail(o, SU_E_RESOURCE_LIMIT, "staging memory");
        }
        for (i = 0; i < a.header->vertex_count; i++) {
            const SuAssetVertex *s = &a.vertices[i];
            float nn[3];
            float tt[3];
            uint8_t c[4] = {0, 0, 255, 255};
            uint32_t k;
            for (k = 0; k < 3u; k++) {
                dst[i].pos[k] = t[k] * s->pos[0] + t[4u + k] * s->pos[1] + t[8u + k] * s->pos[2] + t[12u + k];
                nn[k] = t[k] * s->normal[0] + t[4u + k] * s->normal[1] + t[8u + k] * s->normal[2];
                tt[k] = t[k] * s->tangent[0] + t[4u + k] * s->tangent[1] + t[8u + k] * s->tangent[2];
            }
            dst[i].normal = od_snorm3(nn, 0);
            dst[i].tangent = od_snorm3(tt, s->tangent[3] < 0.0f ? 3u : 1u);
            dst[i].uv[0] = s->uv0[0];
            dst[i].uv[1] = s->uv0[1];
            if (colors != NULL) {
                for (k = 0; k < 4u; k++) c[k] = byte_of(colors[i].rgba[k]);
            }
            memcpy(&dst[i].color, c, 4);
        }
        ix = up_buffer(u, &o->ib, (VkDeviceSize)o->index_count * 4u, (VkDeviceSize)a.header->index_count * 4u);
        if (ix == NULL) {
            return od_fail(o, SU_E_RESOURCE_LIMIT, "staging memory");
        }
        memcpy(ix, a.indices, (size_t)a.header->index_count * 4u);
        for (i = 0; i < a.header->submesh_count; i++) {
            OdSub *sub = &o->subs[o->sub_count + i];
            SuAssetMaterial mat;
            sub->first_index = o->index_count + a.submeshes[i].first_index;
            sub->index_count = a.submeshes[i].index_count;
            sub->material = 0;
            sub->cls = 0;
            if (a.submeshes[i].material != 0u && su_asset_pak_material(pak, a.submeshes[i].material, &mat) == SU_OK) {
                sub->material = find_id(o->mat_ids, o->material_count, a.submeshes[i].material);
                sub->cls = mat.alpha_mode != SU_ASSET_ALPHA_OPAQUE ? 2u : (mat.double_sided != 0u ? 1u : 0u);
            }
        }
        o->sub_count += a.header->submesh_count;
        o->vertex_count += a.header->vertex_count;
        o->index_count += a.header->index_count;
    }
    o->mesh_count++;
    return SU_OK;
}

uint32_t su_outdoor_add_pack(SuOutdoor *o, const SuAssetPak *pak) {
    static const uint32_t order[3] = {SU_ASSET_TEXTURE, SU_ASSET_MATERIAL, SU_ASSET_MODEL};
    uint32_t n, k, i;
    uint32_t st = SU_OK;
    Up u;
    if (o == NULL || pak == NULL) {
        return SU_E_INVALID_ARGUMENT;
    }
    n = su_asset_pak_entry_count(pak);
    up_begin(&u, o);
    for (k = 0; k < 3u && st == SU_OK; k++) {
        for (i = 0; i < n && st == SU_OK; i++) {
            SuAssetEntry e;
            if (su_asset_pak_entry(pak, i, &e) != SU_OK || e.type != order[k]) {
                continue;
            }
            if (k == 0u) {
                st = add_texture(o, &u, pak, e.id);
            } else if (k == 1u) {
                st = add_material(o, pak, e.id);
            } else {
                st = add_model(o, &u, pak, e.id);
            }
        }
    }
    if (!up_end(&u) && st == SU_OK) {
        st = od_fail(o, SU_E_RESOURCE_LIMIT, "copying a pack to the GPU failed");
    }
    o->layout_dirty = 1;
    return st;
}

uint32_t su_outdoor_model(const SuOutdoor *o, uint64_t id) {
    uint32_t i;
    for (i = 0; o != NULL && i < o->mesh_count; i++) {
        if (o->meshes[i].id == id) return i;
    }
    return SU_OUTDOOR_NO_MODEL;
}

uint32_t su_outdoor_model_bounds(const SuOutdoor *o, uint32_t model, float center_radius[4]) {
    if (o == NULL || model >= o->mesh_count || center_radius == NULL) {
        return SU_E_INVALID_ARGUMENT;
    }
    memcpy(center_radius, o->meshes[model].sphere, 4u * sizeof(float));
    return SU_OK;
}

uint32_t su_outdoor_model_limits(SuOutdoor *o, uint32_t model, float min_size, float shadow_min_size) {
    if (o == NULL || model >= o->mesh_count || !(min_size >= 0.0f) || !(shadow_min_size >= 0.0f)) {
        return SU_E_INVALID_ARGUMENT;
    }
    o->meshes[model].min_size = min_size > 0.0f ? min_size : 0.004f;
    o->meshes[model].shadow_min = shadow_min_size > 0.0f ? shadow_min_size : 0.012f;
    o->layout_dirty = 1;
    return SU_OK;
}

uint32_t su_outdoor_material(SuOutdoor *o, uint64_t id, uint32_t flags, float wind) {
    uint32_t i;
    if (o == NULL || (i = find_id(o->mat_ids, o->material_count, id)) == UINT32_MAX || !(wind >= 0.0f)) {
        return SU_E_INVALID_ARGUMENT;
    }
    o->mats[i].flags = flags;
    o->mats[i].emissive[3] = wind;
    o->mats_dirty = 1;
    return SU_OK;
}

uint32_t su_outdoor_model_weights(SuOutdoor *o, uint32_t model, const SuOutdoorWeights *weights, uint32_t count) {
    OdMesh *m;
    Up u;
    void *p;
    if (o == NULL || model >= o->mesh_count || weights == NULL) {
        return SU_E_INVALID_ARGUMENT;
    }
    m = &o->meshes[model];
    if (count != m->lod[m->lods - 1u].first_weight + m->lod[m->lods - 1u].vertex_count) {
        return od_fail(o, SU_E_INVALID_ARGUMENT, "%u weights for a model of %u vertices", (unsigned)count,
                       (unsigned)(m->lod[m->lods - 1u].first_weight + m->lod[m->lods - 1u].vertex_count));
    }
    if (o->weight_count + count > o->desc.max_figure_vertices) {
        return od_fail(o, SU_E_RESOURCE_LIMIT, "the pool of bone weights is full");
    }
    up_begin(&u, o);
    p = up_buffer(&u, &o->weights, (VkDeviceSize)o->weight_count * sizeof *weights, (VkDeviceSize)count * sizeof *weights);
    if (p != NULL) memcpy(p, weights, (size_t)count * sizeof *weights);
    if (!up_end(&u)) {
        return od_fail(o, SU_E_RESOURCE_LIMIT, "copying bone weights failed");
    }
    m->weights = o->weight_count;
    o->weight_count += count;
    o->layout_dirty = 1;
    return SU_OK;
}

/* ---------- the region ---------- */

static int map_image(SuOutdoor *o, Up *u, uint32_t side, VkFormat format, const void *data, VkDeviceSize texel, OdImage *m) {
    ImageSpec s;
    memset(&s, 0, sizeof s);
    s.w = s.h = side;
    s.format = format;
    s.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    image_free(o, m);
    if (!image_make(o, &s, m) || !u->ok) {
        return 0;
    }
    image_layout(o, u->cmd, m, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    up_level(u, m, 0, 0, data, (VkDeviceSize)side * side * texel);
    if (!u->ok) {
        return 0;
    }
    image_layout(o, u->cmd, m, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, READ);
    return 1;
}

/* The pictures of all layers as one array: their colours, or their details. */
static uint32_t layer_images(SuOutdoor *o, Up *u, const SuOutdoorGround *g, int detail, OdImage *m) {
    const SuAssetPak *pak = g->pak;
    SuAssetTextureView t, first;
    ImageSpec s;
    uint32_t i, k;
    if (su_asset_pak_texture(pak, detail ? g->layers[0].detail : g->layers[0].albedo, &first) != SU_OK) {
        return od_fail(o, SU_E_INVALID_ARGUMENT, "a ground layer's picture is not in the pack");
    }
    memset(&s, 0, sizeof s);
    s.w = first.header->width;
    s.h = first.header->height;
    s.layers = g->layer_count;
    s.array = 1;
    s.levels = first.header->mip_count;
    s.format = texture_format(first.header->format);
    s.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    image_free(o, m);
    if (s.format == VK_FORMAT_UNDEFINED || !image_make(o, &s, m) || !u->ok) {
        return od_fail(o, SU_E_RESOURCE_LIMIT, "device memory for the ground's pictures");
    }
    image_layout(o, u->cmd, m, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    for (i = 0; i < g->layer_count; i++) {
        if (su_asset_pak_texture(pak, detail ? g->layers[i].detail : g->layers[i].albedo, &t) != SU_OK || t.header->width != s.w || t.header->height != s.h ||
            t.header->mip_count != s.levels || t.header->format != first.header->format) {
            return od_fail(o, SU_E_INVALID_ARGUMENT, "ground layer %u: missing, or not the size and format of the first", (unsigned)i);
        }
        for (k = 0; k < s.levels; k++) {
            up_level(u, m, i, k, t.mip_data[k], t.mip_size[k]);
        }
    }
    if (u->ok) image_layout(o, u->cmd, m, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, READ);
    return SU_OK;
}

static int finite3(const float v[3]) {
    return isfinite(v[0]) && isfinite(v[1]) && isfinite(v[2]) && v[0] >= 0.0f && v[1] >= 0.0f && v[2] >= 0.0f;
}

static int ground_valid(const SuOutdoorGround *g) {
    uint32_t i;
    if (g->struct_size != sizeof *g || g->points < 3u || g->points > 8193u || !(g->spacing > 0.0f) || !isfinite(g->spacing) ||
        g->height == NULL || g->map_size == 0u || g->shares0 == NULL || g->pak == NULL || g->layer_count == 0u ||
        g->layer_count > SU_OUTDOOR_LAYERS || (g->layer_count > 4u && g->shares1 == NULL) ||
        (g->slope_layer != SU_OUTDOOR_NO_LAYER && g->slope_layer >= g->layer_count) || !isfinite(g->water_level) ||
        !(g->grass_height >= 0.0f && g->grass_height < 100.0f) || !(g->edge_hills >= 0.0f) || !isfinite(g->edge_hills) || !finite3(g->grass_color) ||
        !finite3(g->dry_grass_color) || !finite3(g->water_absorption) || !finite3(g->water_color)) {
        return 0;
    }
    for (i = 0; i < g->layer_count; i++) {
        const SuOutdoorLayer *l = &g->layers[i];
        if (!(l->size > 0.0f) || !isfinite(l->size) || !(l->bumps >= 0.0f) || !isfinite(l->bumps) || !(l->soak >= 0.0f && l->soak <= 1.0f) ||
            !(l->grass >= 0.0f && l->grass <= 1.0f) || (l->flags & ~SU_OUTDOOR_LAYER_ROCK) != 0u) {
            return 0;
        }
    }
    return 1;
}

static void color_or(float to[4], const float v[3], float r, float g, float b) {
    int given = v[0] > 0.0f || v[1] > 0.0f || v[2] > 0.0f;
    to[0] = given ? v[0] : r;
    to[1] = given ? v[1] : g;
    to[2] = given ? v[2] : b;
}

/* What the shaders read of the layers, the grass and the water (common.glsl, Globals). */
static void ground_look(SuOutdoor *o, const SuOutdoorGround *g) {
    uint32_t i;
    memset(o->layer, 0, sizeof o->layer);
    o->layer_bits = g->layer_count | (g->slope_layer != SU_OUTDOOR_NO_LAYER ? g->slope_layer : 255u) << 16u;
    for (i = 0; i < g->layer_count; i++) {
        const SuOutdoorLayer *l = &g->layers[i];
        o->layer[i][0] = l->size;
        o->layer[i][1] = l->bumps > 0.0f ? l->bumps : 1.0f;
        o->layer[i][2] = l->soak;
        o->layer[i][3] = l->grass;
        if ((l->flags & SU_OUTDOOR_LAYER_ROCK) != 0u) o->layer_bits |= 0x100u << i;
    }
    color_or(o->grass, g->grass_color, 0.1025f, 0.140f, 0.037f);
    color_or(o->dry_grass, g->dry_grass_color, 0.235f, 0.185f, 0.090f);
    color_or(o->absorb, g->water_absorption, 0.52f, 0.155f, 0.125f);
    color_or(o->deep, g->water_color, 0.022f, 0.066f, 0.062f);
    o->grass[3] = g->grass_height > 0.0f ? g->grass_height : 0.8f;
    o->absorb[3] = g->edge_hills;
}

uint32_t su_outdoor_ground(SuOutdoor *o, const SuOutdoorGround *g) {
    Up u;
    uint8_t *plain = NULL;         /* stands in for a map that was not given */
    float *hs;
    float *height;
    float *lo;
    float *hi;
    size_t n;
    size_t i;
    uint32_t side, x, z;
    uint32_t st = SU_OK;
    if (o == NULL || g == NULL) {
        return SU_E_INVALID_ARGUMENT;
    }
    if (!ground_valid(g)) {
        return od_fail(o, SU_E_INVALID_ARGUMENT, "invalid ground description");
    }
    n = (size_t)g->points * g->points;
    side = (uint32_t)ceilf((float)(g->points - 1u) * g->spacing / OD_GROUND_LEAF);
    hs = malloc(n * 2u * sizeof *hs);
    height = malloc(n * sizeof *height);
    lo = malloc((size_t)side * side * sizeof *lo);
    hi = malloc((size_t)side * side * sizeof *hi);
    if (g->shares1 == NULL || g->shade == NULL) plain = calloc((size_t)g->map_size * g->map_size, 4u);
    if (hs == NULL || height == NULL || lo == NULL || hi == NULL || (plain == NULL && (g->shares1 == NULL || g->shade == NULL))) {
        free(plain);
        free(hs);
        free(height);
        free(lo);
        free(hi);
        return od_fail(o, SU_E_RESOURCE_LIMIT, "memory for the ground");
    }
    memcpy(height, g->height, n * sizeof *height);
    for (i = 0; i < n; i++) {
        hs[i * 2u] = g->height[i];
        hs[i * 2u + 1u] = g->shore != NULL ? g->shore[i] : 1000.0f;
    }
    for (z = 0; z < side; z++) {
        for (x = 0; x < side; x++) {
            uint32_t step = (uint32_t)ceilf(OD_GROUND_LEAF / g->spacing);
            uint32_t x0 = (uint32_t)((float)x * OD_GROUND_LEAF / g->spacing);
            uint32_t z0 = (uint32_t)((float)z * OD_GROUND_LEAF / g->spacing);
            uint32_t a, b;
            float l = 1e9f, h = -1e9f;
            for (b = z0; b <= z0 + step && b < g->points; b++) {
                for (a = x0; a <= x0 + step && a < g->points; a++) {
                    float v = height[(size_t)b * g->points + a];
                    l = v < l ? v : l;
                    h = v > h ? v : h;
                }
            }
            lo[z * side + x] = l;
            hi[z * side + x] = h;
        }
    }
    up_begin(&u, o);
    if (!map_image(o, &u, g->points, VK_FORMAT_R32G32_SFLOAT, hs, 8, &o->img_height) ||
        !map_image(o, &u, g->map_size, VK_FORMAT_R8G8B8A8_UNORM, g->shares0, 4, &o->img_shares0) ||
        !map_image(o, &u, g->map_size, VK_FORMAT_R8G8B8A8_UNORM, g->shares1 != NULL ? g->shares1 : plain, 4, &o->img_shares1)) {
        st = od_fail(o, SU_E_RESOURCE_LIMIT, "device memory for the ground's maps");
    }
    if (g->shade == NULL) { /* open sky everywhere; the shares have been copied by now */
        for (i = 0; i < (size_t)g->map_size * g->map_size; i++) plain[i * 4u] = 255;
    }
    if (st == SU_OK && !map_image(o, &u, g->map_size, VK_FORMAT_R8G8B8A8_UNORM, g->shade != NULL ? g->shade : plain, 4, &o->img_shade)) {
        st = od_fail(o, SU_E_RESOURCE_LIMIT, "device memory for the ground's maps");
    }
    if (st == SU_OK) st = layer_images(o, &u, g, 0, &o->img_albedo);
    if (st == SU_OK) st = layer_images(o, &u, g, 1, &o->img_detail);
    if (st == SU_OK) {
        void *p;
        float l = sqrtf(g->swell[0] * g->swell[0] + g->swell[1] * g->swell[1]);
        make_waves(o, l > 0.0f ? g->swell[0] : 1.0f, l > 0.0f ? g->swell[1] : 0.0f);
        p = up_buffer(&u, &o->waves, 0, sizeof o->wave_list);
        if (p != NULL) memcpy(p, o->wave_list, sizeof o->wave_list);
    }
    if (!up_end(&u) && st == SU_OK) {
        st = od_fail(o, SU_E_RESOURCE_LIMIT, "copying the ground to the GPU failed");
    }
    free(plain);
    free(hs);
    free(o->height);
    free(o->node_lo);
    free(o->node_hi);
    o->height = height;
    o->node_lo = lo;
    o->node_hi = hi;
    o->node_side = side;
    o->points = g->points;
    o->spacing = g->spacing;
    o->half = (float)(g->points - 1u) * g->spacing * 0.5f;
    o->water_level = g->water_level;
    o->has_sea = g->shore != NULL;
    o->outside_lo = lo[0];
    o->outside_hi = hi[0];
    for (i = 1; i < (size_t)side * side; i++) {
        o->outside_lo = lo[i] < o->outside_lo ? lo[i] : o->outside_lo;
        o->outside_hi = hi[i] > o->outside_hi ? hi[i] : o->outside_hi;
    }
    if (o->has_sea && o->water_level < o->outside_lo) o->outside_lo = o->water_level;
    o->outside_lo -= 80.0f;
    o->outside_hi += 1.1f * g->edge_hills;
    ground_look(o, g);
    o->has_ground = st == SU_OK;
    memset(o->cascade_drawn, 0, sizeof o->cascade_drawn);
    write_global(o);
    return st;
}

uint32_t su_outdoor_place(SuOutdoor *o, const SuOutdoorInstance *instances, uint32_t count) {
    uint32_t i;
    if (o == NULL || (instances == NULL && count > 0u)) {
        return SU_E_INVALID_ARGUMENT;
    }
    if (count > o->desc.max_instances - OD_MAX_MOVING - OD_MAX_FIGURES) {
        return od_fail(o, SU_E_RESOURCE_LIMIT, "%u placed models; there is room for %u", (unsigned)count,
                       (unsigned)(o->desc.max_instances - OD_MAX_MOVING - OD_MAX_FIGURES));
    }
    for (i = 0; i < count; i++) {
        if (instances[i].model >= o->mesh_count) {
            return od_fail(o, SU_E_INVALID_ARGUMENT, "placed model %u does not exist", (unsigned)i);
        }
    }
    for (i = 0; i < o->mesh_count; i++) o->meshes[i].static_count = 0;
    for (i = 0; i < count; i++) {
        o->meshes[instances[i].model].static_count++;
        o->meshes[instances[i].model].used = 1;
    }
    if (count > 0u) memcpy(o->placed, instances, (size_t)count * sizeof *instances);
    o->placed_count = count;
    o->layout_dirty = 1;
    return SU_OK;
}

/* Writes the tables the culling step works from: one draw record per part of every level of every model in use, grouped
 * so that everything drawn with the same pipeline lies together. */
uint32_t od_layout(SuOutdoor *o) {
    OdMeshGpu *mg;
    Up u;
    void *p;
    uint32_t c, m, l, s;
    if (!o->layout_dirty && !o->mats_dirty) {
        return SU_OK;
    }
    mg = calloc(OD_MAX_MESHES, sizeof *mg);
    if (mg == NULL) {
        return od_fail(o, SU_E_RESOURCE_LIMIT, "memory");
    }
    o->draw_count = 0;
    for (c = 0; c < OD_CLASSES; c++) {
        o->class_first[c] = o->draw_count;
        for (m = 0; m < o->mesh_count; m++) {
            const OdMesh *a = &o->meshes[m];
            for (l = 0; a->used && l < a->lods; l++) {
                mg[m].first_draw[c][l] = o->draw_count;
                for (s = 0; s < a->lod[l].sub_count; s++) {
                    const OdSub *sub = &o->subs[a->lod[l].first_sub + s];
                    OdDraw *d = &o->draw_table[o->draw_count];
                    if (sub->cls != c) {
                        continue;
                    }
                    if (o->draw_count >= OD_MAX_DRAWS || ((mg[m].draw_count[l] >> (c * 8u)) & 255u) == 255u) {
                        free(mg);
                        return od_fail(o, SU_E_RESOURCE_LIMIT, "the models in use have more than %u parts", OD_MAX_DRAWS);
                    }
                    d->material = sub->material;
                    d->lod = l;
                    /* figures switch at once, everything else fades from one level to the next */
                    d->near_size = l > 0u && a->weights == UINT32_MAX ? a->lod_size[l] : 0.0f;
                    d->far_size = a->weights != UINT32_MAX ? 0.0f : (l + 1u < a->lods ? a->lod_size[l + 1u] : a->min_size);
                    memcpy(d->sphere, a->sphere, sizeof d->sphere);
                    o->draw_refs[o->draw_count].mesh = m;
                    o->draw_refs[o->draw_count].lod = l;
                    o->draw_refs[o->draw_count].sub = a->lod[l].first_sub + s;
                    o->draw_count++;
                    mg[m].draw_count[l] += 1u << (c * 8u);
                }
            }
        }
    }
    o->class_first[OD_CLASSES] = o->draw_count;
    for (m = 0; m < o->mesh_count; m++) {
        const OdMesh *a = &o->meshes[m];
        memcpy(mg[m].sphere, a->sphere, sizeof mg[m].sphere);
        memcpy(mg[m].lod_size, a->lod_size, sizeof mg[m].lod_size);
        mg[m].lods = a->lods;
        mg[m].min_size = a->min_size;
        mg[m].shadow_min = a->shadow_min;
    }
    up_begin(&u, o);
    p = up_buffer(&u, &o->meshes_gpu, 0, OD_MAX_MESHES * sizeof *mg);
    if (p != NULL) memcpy(p, mg, OD_MAX_MESHES * sizeof *mg);
    p = up_buffer(&u, &o->draws, 0, (VkDeviceSize)o->draw_count * sizeof(OdDraw));
    if (p != NULL) memcpy(p, o->draw_table, o->draw_count * sizeof(OdDraw));
    p = up_buffer(&u, &o->materials, 0, (VkDeviceSize)o->material_count * sizeof(OdMaterial));
    if (p != NULL) memcpy(p, o->mats, o->material_count * sizeof(OdMaterial));
    p = up_buffer(&u, &o->insts, 0, (VkDeviceSize)o->placed_count * sizeof(OdInst));
    if (p != NULL) memcpy(p, o->placed, o->placed_count * sizeof(OdInst));
    free(mg);
    if (!up_end(&u)) {
        return od_fail(o, SU_E_RESOURCE_LIMIT, "copying the scene's tables failed");
    }
    o->layout_dirty = o->mats_dirty = 0;
    memset(o->cascade_drawn, 0, sizeof o->cascade_drawn);
    return SU_OK;
}

/* ---------- questions ---------- */

float su_outdoor_sea_height(const SuOutdoor *o, float x, float z, double time_s) {
    float px = x, pz = z;
    float y = 0.0f;
    uint32_t pass, l, i;
    if (o == NULL) {
        return 0.0f;
    }
    for (pass = 0; pass < 3u; pass++) {
        /* the surface is also pushed sideways: find the point that ends up here */
        float dx = 0.0f, dz = 0.0f;
        y = 0.0f;
        for (l = 0; l < 2u; l++) {
            for (i = 0; i < OD_WAVES; i++) {
                const float *w = o->wave_list[(l * OD_WAVES + i) * 2u];
                float k = sqrtf(w[0] * w[0] + w[1] * w[1]);
                double a = (double)(w[0] * px + w[1] * pz) - fmod((double)w[3] * time_s, 6.283185307179586) + (double)w[4];
                float sn = sinf((float)a) * w[2];
                y += cosf((float)a) * w[2];
                dx -= w[0] / k * sn;
                dz -= w[1] / k * sn;
            }
        }
        px = x - dx * o->last_wave_height;
        pz = z - dz * o->last_wave_height;
    }
    return y * o->last_wave_height;
}

uint32_t su_outdoor_stats(const SuOutdoor *o, SuOutdoorStats *out) {
    if (o == NULL || out == NULL) {
        return SU_E_INVALID_ARGUMENT;
    }
    *out = o->stats;
    return SU_OK;
}

const char *su_outdoor_last_error(const SuOutdoor *o) {
    return o != NULL ? o->error : "";
}
