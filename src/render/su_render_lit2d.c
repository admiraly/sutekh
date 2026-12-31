/* The lit 2D pipeline of sutekh/render.h (SuRender2dLit): sprites and procedural ground into surface buffers, light
 * transport by radiance cascades, lamps and sun with height-field shadows, then one composite draw in the scene pass. */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#include "su_render_vk_int.h"
#include "su_render_shaders.h"

#define SURFACES 4u
#define FIELD_MIPS 5u
#define CASCADES 5u
#define SURFACE_SAMPLERS 26u /* sampled images of the set: bindings 3..12 */
#define STORAGE_IMAGES 19u   /* bindings 13..17 */

typedef struct LitUbo {
    float view[4], screen[4], scene[4], scene_dim[4];
    int32_t cells[4], misc[4];
    SuLit2dLook look;
} LitUbo;

_Static_assert(sizeof(SuLit2dLight) == 48u, "light storage layout");
_Static_assert(sizeof(SuLit2dLook) == 16u * 16u, "look uniform layout");
_Static_assert(sizeof(LitUbo) == 22u * 16u, "lit uniform layout");

typedef struct LitImage {
    VkImage img;
    VkDeviceMemory mem;
    VkImageView view;
    VkImageView mip[FIELD_MIPS];
    uint32_t levels;
} LitImage;

typedef struct LitTarget {
    LitImage at[SURFACES];
    VkFramebuffer fb;
} LitTarget;

struct SuLit2d {
    int failed;
    VkRenderPass pass;
    VkDescriptorSetLayout dsl;
    VkDescriptorPool pool;
    VkPipelineLayout layout;
    VkSampler smooth;
    VkFormat format[SURFACES]; /* albedo, normal and height, emission, gloss and material */
    VkPipeline ground[SU_LIT2D_GROUND_EDEN + 1]; /* by style, built when first shown */
    VkPipeline copy, sprite, composite, field, gi, light;
    VkDescriptorSet set[FRAMES_IN_FLIGHT];
    Buffer ubo[FRAMES_IN_FLIGHT], cells[FRAMES_IN_FLIGHT], lights[FRAMES_IN_FLIGHT];
    LitTarget ground_t, scene_t, view_t;
    LitImage field_i[2], cascade_i[2], fluence_i[3], light_i[4];
    uint32_t scene_w, scene_h;   /* allocated texels */
    uint32_t view_w, view_h;
    int fresh_scene, fresh_view; /* storage images not yet cleared */
    int history;                 /* the light images hold a finished frame */
    /* this frame */
    int active;
    uint32_t used_w, used_h, sprites, style;
    float scene_rect[4], view_rect[4];
};

static void free_lit_image(SuRenderer *r, LitImage *i) {
    for (uint32_t m = 0; m < FIELD_MIPS; m++) {
        if (i->mip[m] != VK_NULL_HANDLE) r->f.vkDestroyImageView(r->dev, i->mip[m], NULL);
    }
    if (i->view != VK_NULL_HANDLE) r->f.vkDestroyImageView(r->dev, i->view, NULL);
    if (i->img != VK_NULL_HANDLE) r->f.vkDestroyImage(r->dev, i->img, NULL);
    if (i->mem != VK_NULL_HANDLE) r->f.vkFreeMemory(r->dev, i->mem, NULL);
    memset(i, 0, sizeof *i);
}

static int make_lit_image(SuRenderer *r, uint32_t w, uint32_t h, VkFormat format, uint32_t levels, VkImageUsageFlags usage,
                          LitImage *out) {
    VkImageCreateInfo ii;
    VkMemoryRequirements req;
    VkMemoryAllocateInfo ai;
    VkImageViewCreateInfo vi;
    uint32_t type = 0;
    memset(&ii, 0, sizeof ii);
    ii.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = format;
    ii.extent = (VkExtent3D){w, h, 1};
    ii.mipLevels = levels;
    ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = usage | VK_IMAGE_USAGE_SAMPLED_BIT;
    if (r->f.vkCreateImage(r->dev, &ii, NULL, &out->img) != VK_SUCCESS) return 0;
    r->f.vkGetImageMemoryRequirements(r->dev, out->img, &req);
    if (!su_rvk_find_memory(r, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &type)) return 0;
    memset(&ai, 0, sizeof ai);
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = type;
    if (r->f.vkAllocateMemory(r->dev, &ai, NULL, &out->mem) != VK_SUCCESS ||
        r->f.vkBindImageMemory(r->dev, out->img, out->mem, 0) != VK_SUCCESS) return 0;
    memset(&vi, 0, sizeof vi);
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = out->img;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = format;
    vi.subresourceRange = (VkImageSubresourceRange){VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1};
    if (r->f.vkCreateImageView(r->dev, &vi, NULL, &out->view) != VK_SUCCESS) return 0;
    out->levels = levels;
    if (levels > 1u) {
        vi.subresourceRange.levelCount = 1;
        for (uint32_t m = 0; m < levels; m++) {
            vi.subresourceRange.baseMipLevel = m;
            if (r->f.vkCreateImageView(r->dev, &vi, NULL, &out->mip[m]) != VK_SUCCESS) return 0;
        }
    }
    return 1;
}

static void free_target(SuRenderer *r, LitTarget *t) {
    if (t->fb != VK_NULL_HANDLE) r->f.vkDestroyFramebuffer(r->dev, t->fb, NULL);
    for (uint32_t i = 0; i < SURFACES; i++) free_lit_image(r, &t->at[i]);
    t->fb = VK_NULL_HANDLE;
}

static int make_target(SuRenderer *r, uint32_t w, uint32_t h, LitTarget *t) {
    VkImageView views[SURFACES];
    VkFramebufferCreateInfo fi;
    for (uint32_t i = 0; i < SURFACES; i++) {
        if (!make_lit_image(r, w, h, r->lit2d->format[i], 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, &t->at[i])) return 0;
        views[i] = t->at[i].view;
    }
    memset(&fi, 0, sizeof fi);
    fi.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fi.renderPass = r->lit2d->pass;
    fi.attachmentCount = SURFACES;
    fi.pAttachments = views;
    fi.width = w;
    fi.height = h;
    fi.layers = 1;
    return r->f.vkCreateFramebuffer(r->dev, &fi, NULL, &t->fb) == VK_SUCCESS;
}

static void free_scene_images(SuRenderer *r, SuLit2d *l) {
    free_target(r, &l->ground_t);
    free_target(r, &l->scene_t);
    for (uint32_t i = 0; i < 2u; i++) {
        free_lit_image(r, &l->field_i[i]);
        free_lit_image(r, &l->cascade_i[i]);
    }
    for (uint32_t i = 0; i < 3u; i++) free_lit_image(r, &l->fluence_i[i]);
    l->scene_w = l->scene_h = 0;
}

static void free_view_images(SuRenderer *r, SuLit2d *l) {
    free_target(r, &l->view_t);
    for (uint32_t i = 0; i < 4u; i++) free_lit_image(r, &l->light_i[i]);
    l->view_w = l->view_h = 0;
}

static int make_scene_images(SuRenderer *r, SuLit2d *l, uint32_t w, uint32_t h) {
    int ok = make_target(r, w, h, &l->ground_t) && make_target(r, w, h, &l->scene_t);
    for (uint32_t i = 0; ok && i < 2u; i++) {
        ok = make_lit_image(r, w / 2u, h / 2u, HDR_FORMAT, FIELD_MIPS, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, &l->field_i[i]) &&
             make_lit_image(r, w, h, HDR_FORMAT, 1, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, &l->cascade_i[i]);
    }
    for (uint32_t i = 0; ok && i < 3u; i++) {
        ok = make_lit_image(r, w / 2u, h / 2u, HDR_FORMAT, 1, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, &l->fluence_i[i]);
    }
    l->scene_w = w;
    l->scene_h = h;
    l->fresh_scene = 1;
    return ok;
}

static int make_view_images(SuRenderer *r, SuLit2d *l, uint32_t w, uint32_t h) {
    int ok = make_target(r, w, h, &l->view_t);
    for (uint32_t i = 0; ok && i < 4u; i++) {
        ok = make_lit_image(r, (w + 1u) / 2u, (h + 1u) / 2u, HDR_FORMAT, 1, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, &l->light_i[i]);
    }
    l->view_w = w;
    l->view_h = h;
    l->fresh_view = 1;
    l->history = 0;
    return ok;
}

static VkShaderModule lit_module(SuRenderer *r, const uint32_t *code, size_t bytes) {
    VkShaderModuleCreateInfo si;
    VkShaderModule m = VK_NULL_HANDLE;
    memset(&si, 0, sizeof si);
    si.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    si.codeSize = bytes;
    si.pCode = code;
    (void)r->f.vkCreateShaderModule(r->dev, &si, NULL, &m);
    return m;
}

#define SPV(name) su_shader_##name, sizeof su_shader_##name

static int make_compute(SuRenderer *r, SuLit2d *l, const uint32_t *code, size_t bytes, VkPipeline *out) {
    VkComputePipelineCreateInfo pi;
    VkShaderModule m = lit_module(r, code, bytes);
    VkResult vr;
    if (m == VK_NULL_HANDLE) return 0;
    memset(&pi, 0, sizeof pi);
    pi.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    pi.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    pi.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    pi.stage.module = m;
    pi.stage.pName = "main";
    pi.layout = l->layout;
    vr = r->f.vkCreateComputePipelines(r->dev, r->cache, 1, &pi, NULL, out);
    r->f.vkDestroyShaderModule(r->dev, m, NULL);
    return vr == VK_SUCCESS;
}

/* kind 0: fullscreen into the surfaces, 1: sprites into the surfaces, 2: fullscreen into the HDR scene */
static int make_graphics(SuRenderer *r, SuLit2d *l, const uint32_t *vs, size_t vs_bytes, const uint32_t *fs, size_t fs_bytes,
                         int kind, int32_t style, VkPipeline *out) {
    const VkSpecializationMapEntry entry = {0, 0, sizeof style};
    const VkSpecializationInfo spec = {1, &entry, sizeof style, &style};
    VkPipelineShaderStageCreateInfo st[2];
    VkVertexInputBindingDescription bind = {0, sizeof(SpriteInstance), VK_VERTEX_INPUT_RATE_INSTANCE};
    VkVertexInputAttributeDescription at[4];
    VkPipelineVertexInputStateCreateInfo vin;
    VkPipelineInputAssemblyStateCreateInfo ia;
    VkPipelineViewportStateCreateInfo vp;
    VkPipelineRasterizationStateCreateInfo rs;
    VkPipelineMultisampleStateCreateInfo ms;
    VkPipelineDepthStencilStateCreateInfo ds;
    VkPipelineColorBlendAttachmentState cba[SURFACES];
    VkPipelineColorBlendStateCreateInfo cb;
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy;
    VkGraphicsPipelineCreateInfo gi;
    VkResult vr = VK_ERROR_UNKNOWN;
    memset(st, 0, sizeof st);
    st[0].sType = st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    st[0].module = lit_module(r, vs, vs_bytes);
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    st[1].module = lit_module(r, fs, fs_bytes);
    st[0].pName = st[1].pName = "main";
    if (style >= 0) st[1].pSpecializationInfo = &spec;
    for (uint32_t i = 0; i < 4u; i++) at[i] = (VkVertexInputAttributeDescription){i, 0, VK_FORMAT_R32G32B32A32_SFLOAT, i * 16u};
    memset(&vin, 0, sizeof vin);
    vin.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    if (kind == 1) {
        vin.vertexBindingDescriptionCount = 1;
        vin.pVertexBindingDescriptions = &bind;
        vin.vertexAttributeDescriptionCount = 4;
        vin.pVertexAttributeDescriptions = at;
    }
    memset(&ia, 0, sizeof ia);
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    memset(&vp, 0, sizeof vp);
    vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount = vp.scissorCount = 1;
    memset(&rs, 0, sizeof rs);
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.lineWidth = 1.0f;
    memset(&ms, 0, sizeof ms);
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    memset(&ds, 0, sizeof ds);
    ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    memset(cba, 0, sizeof cba);
    for (uint32_t i = 0; i < SURFACES; i++) {
        cba[i].colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        if (kind != 1) continue;
        cba[i].blendEnable = VK_TRUE;
        cba[i].srcColorBlendFactor = cba[i].srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        cba[i].dstColorBlendFactor = cba[i].dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        cba[i].colorBlendOp = cba[i].alphaBlendOp = VK_BLEND_OP_ADD;
    }
    memset(&cb, 0, sizeof cb);
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = kind == 2 ? 1u : SURFACES;
    cb.pAttachments = cba;
    memset(&dy, 0, sizeof dy);
    dy.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dy.dynamicStateCount = 2;
    dy.pDynamicStates = dyn;
    memset(&gi, 0, sizeof gi);
    gi.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    gi.stageCount = 2;
    gi.pStages = st;
    gi.pVertexInputState = &vin;
    gi.pInputAssemblyState = &ia;
    gi.pViewportState = &vp;
    gi.pRasterizationState = &rs;
    gi.pMultisampleState = &ms;
    gi.pDepthStencilState = kind == 2 ? &ds : NULL;
    gi.pColorBlendState = &cb;
    gi.pDynamicState = &dy;
    gi.layout = l->layout;
    gi.renderPass = kind == 2 ? r->scene_pass : l->pass;
    gi.subpass = kind == 2 ? 3u : 0u;
    if (st[0].module != VK_NULL_HANDLE && st[1].module != VK_NULL_HANDLE) {
        vr = r->f.vkCreateGraphicsPipelines(r->dev, r->cache, 1, &gi, NULL, out);
    }
    if (st[0].module != VK_NULL_HANDLE) r->f.vkDestroyShaderModule(r->dev, st[0].module, NULL);
    if (st[1].module != VK_NULL_HANDLE) r->f.vkDestroyShaderModule(r->dev, st[1].module, NULL);
    return vr == VK_SUCCESS;
}

static int make_surface_pass(SuRenderer *r, SuLit2d *l) {
    VkAttachmentDescription at[SURFACES];
    VkAttachmentReference ref[SURFACES];
    VkSubpassDescription sub;
    VkSubpassDependency dep[2];
    VkRenderPassCreateInfo pi;
    const VkPipelineStageFlags readers = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    memset(at, 0, sizeof at);
    for (uint32_t i = 0; i < SURFACES; i++) {
        at[i].format = l->format[i];
        at[i].samples = VK_SAMPLE_COUNT_1_BIT;
        at[i].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; /* the ground covers every pixel */
        at[i].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        at[i].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        at[i].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        at[i].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        at[i].finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        ref[i] = (VkAttachmentReference){i, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    }
    memset(&sub, 0, sizeof sub);
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = SURFACES;
    sub.pColorAttachments = ref;
    memset(dep, 0, sizeof dep);
    dep[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    dep[0].srcStageMask = readers | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep[0].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    dep[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    dep[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    dep[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep[1].dstStageMask = readers;
    dep[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    dep[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    memset(&pi, 0, sizeof pi);
    pi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    pi.attachmentCount = SURFACES;
    pi.pAttachments = at;
    pi.subpassCount = 1;
    pi.pSubpasses = &sub;
    pi.dependencyCount = 2;
    pi.pDependencies = dep;
    return r->f.vkCreateRenderPass(r->dev, &pi, NULL, &l->pass) == VK_SUCCESS;
}

static const struct { uint8_t type, count; } lit_binding[18] = { /* type 0 uniform, 1 storage buffer, 2 sampled, 3 storage image */
    {0, 1}, {1, 1}, {1, 1}, {2, 1}, {2, 1}, {2, 1}, {2, SURFACES}, {2, SURFACES}, {2, SURFACES}, {2, 2}, {2, 2}, {2, 3}, {2, 4},
    {3, FIELD_MIPS}, {3, FIELD_MIPS}, {3, 2}, {3, 3}, {3, 4}};
static const VkDescriptorType lit_type[4] = {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                             VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE};

static int lit2d_create(SuRenderer *r) {
    SuLit2d *l = calloc(1, sizeof *l);
    const VkPhysicalDeviceLimits *lim = &r->props.limits;
    const VkMemoryPropertyFlags host = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    VkDescriptorSetLayoutBinding b[18];
    VkDescriptorSetLayoutCreateInfo di;
    VkDescriptorPoolSize ps[4];
    VkDescriptorPoolCreateInfo po;
    VkDescriptorSetLayout layouts[FRAMES_IN_FLIGHT];
    VkDescriptorSetAllocateInfo sa;
    VkPipelineLayoutCreateInfo pl;
    VkPushConstantRange push = {VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT, 0, 16};
    VkSamplerCreateInfo si;
    VkFormatProperties fp;
    if (l == NULL) return 0;
    r->lit2d = l;
    l->failed = 1;
    r->f.vkGetPhysicalDeviceFormatProperties(r->pd, HDR_FORMAT, &fp);
    if (!r->info.gpu_particles || lim->maxPerStageDescriptorStorageImages < STORAGE_IMAGES ||
        lim->maxPerStageDescriptorSampledImages < SURFACE_SAMPLERS || lim->maxPerStageDescriptorSamplers < SURFACE_SAMPLERS ||
        lim->maxColorAttachments < SURFACES || (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) == 0u ||
        (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) == 0u) return 0;
    l->format[0] = VK_FORMAT_R8G8B8A8_SRGB;
    l->format[1] = HDR_FORMAT;
    l->format[3] = VK_FORMAT_R8G8B8A8_UNORM;
    r->f.vkGetPhysicalDeviceFormatProperties(r->pd, VK_FORMAT_B10G11R11_UFLOAT_PACK32, &fp); /* four bytes instead of eight */
    l->format[2] = (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT) != 0u &&
                   (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) != 0u ? VK_FORMAT_B10G11R11_UFLOAT_PACK32 : HDR_FORMAT;
    memset(b, 0, sizeof b);
    memset(ps, 0, sizeof ps);
    for (uint32_t i = 0; i < 4u; i++) ps[i].type = lit_type[i];
    for (uint32_t i = 0; i < 18u; i++) {
        b[i].binding = i;
        b[i].descriptorType = lit_type[lit_binding[i].type];
        b[i].descriptorCount = lit_binding[i].count;
        b[i].stageFlags = lit_binding[i].type == 3u ? VK_SHADER_STAGE_COMPUTE_BIT : VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
        ps[lit_binding[i].type].descriptorCount += lit_binding[i].count * FRAMES_IN_FLIGHT;
    }
    memset(&di, 0, sizeof di);
    di.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    di.bindingCount = 18;
    di.pBindings = b;
    memset(&po, 0, sizeof po);
    po.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    po.maxSets = FRAMES_IN_FLIGHT;
    po.poolSizeCount = 4;
    po.pPoolSizes = ps;
    if (r->f.vkCreateDescriptorSetLayout(r->dev, &di, NULL, &l->dsl) != VK_SUCCESS ||
        r->f.vkCreateDescriptorPool(r->dev, &po, NULL, &l->pool) != VK_SUCCESS) return 0;
    for (uint32_t i = 0; i < FRAMES_IN_FLIGHT; i++) layouts[i] = l->dsl;
    memset(&sa, 0, sizeof sa);
    sa.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    sa.descriptorPool = l->pool;
    sa.descriptorSetCount = FRAMES_IN_FLIGHT;
    sa.pSetLayouts = layouts;
    memset(&pl, 0, sizeof pl);
    pl.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &l->dsl;
    pl.pushConstantRangeCount = 1;
    pl.pPushConstantRanges = &push;
    memset(&si, 0, sizeof si);
    si.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.maxLod = VK_LOD_CLAMP_NONE;
    if (r->f.vkAllocateDescriptorSets(r->dev, &sa, l->set) != VK_SUCCESS ||
        r->f.vkCreatePipelineLayout(r->dev, &pl, NULL, &l->layout) != VK_SUCCESS ||
        r->f.vkCreateSampler(r->dev, &si, NULL, &l->smooth) != VK_SUCCESS || !make_surface_pass(r, l)) return 0;
    for (uint32_t i = 0; i < FRAMES_IN_FLIGHT; i++) {
        if (!su_rvk_make_buffer(r, sizeof(LitUbo), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, host, &l->ubo[i]) ||
            !su_rvk_make_buffer(r, SU_LIT2D_MAX_CELLS * sizeof(uint32_t), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, host, &l->cells[i]) ||
            !su_rvk_make_buffer(r, SU_LIT2D_MAX_LIGHTS * sizeof(SuLit2dLight), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, host, &l->lights[i])) return 0;
    }
    l->failed = !(make_graphics(r, l, SPV(fullscreen_vert), SPV(lit2d_copy_frag), 0, -1, &l->copy) &&
                  make_graphics(r, l, SPV(lit2d_sprite_vert), SPV(lit2d_sprite_frag), 1, -1, &l->sprite) &&
                  make_graphics(r, l, SPV(fullscreen_vert), SPV(lit2d_composite_frag), 2, -1, &l->composite) &&
                  make_compute(r, l, SPV(lit2d_field_comp), &l->field) && make_compute(r, l, SPV(lit2d_gi_comp), &l->gi) &&
                  make_compute(r, l, SPV(lit2d_light_comp), &l->light));
    return !l->failed;
}

void su_rvk_lit2d_shutdown(SuRenderer *r) {
    SuLit2d *l = r->lit2d;
    VkPipeline *pipes[6];
    if (l == NULL) return;
    pipes[0] = &l->copy; pipes[1] = &l->sprite; pipes[2] = &l->composite;
    pipes[3] = &l->field; pipes[4] = &l->gi; pipes[5] = &l->light;
    free_scene_images(r, l);
    free_view_images(r, l);
    for (uint32_t i = 0; i <= SU_LIT2D_GROUND_EDEN; i++) {
        if (l->ground[i] != VK_NULL_HANDLE) r->f.vkDestroyPipeline(r->dev, l->ground[i], NULL);
    }
    for (uint32_t i = 0; i < 6u; i++) {
        if (*pipes[i] != VK_NULL_HANDLE) r->f.vkDestroyPipeline(r->dev, *pipes[i], NULL);
    }
    for (uint32_t i = 0; i < FRAMES_IN_FLIGHT; i++) {
        su_rvk_free_buffer(r, &l->ubo[i]);
        su_rvk_free_buffer(r, &l->cells[i]);
        su_rvk_free_buffer(r, &l->lights[i]);
    }
    if (l->smooth != VK_NULL_HANDLE) r->f.vkDestroySampler(r->dev, l->smooth, NULL);
    if (l->layout != VK_NULL_HANDLE) r->f.vkDestroyPipelineLayout(r->dev, l->layout, NULL);
    if (l->pool != VK_NULL_HANDLE) r->f.vkDestroyDescriptorPool(r->dev, l->pool, NULL);
    if (l->dsl != VK_NULL_HANDLE) r->f.vkDestroyDescriptorSetLayout(r->dev, l->dsl, NULL);
    if (l->pass != VK_NULL_HANDLE) r->f.vkDestroyRenderPass(r->dev, l->pass, NULL);
    free(l);
    r->lit2d = NULL;
}

int su_rvk_lit2d_supported(SuRenderer *r) {
    if (r->lit2d == NULL) (void)lit2d_create(r);
    return r->lit2d != NULL && !r->lit2d->failed;
}

static int all_finite(const float *v, size_t count) {
    for (size_t i = 0; i < count; i++) {
        if (!isfinite(v[i])) return 0;
    }
    return 1;
}

int su_rvk_lit2d_valid(const SuRenderFrameDesc *f) {
    const SuRender2dLit *d = f->lit_2d;
    /* negated comparisons also reject NaN */
    if (!(fabsf(d->view_min[0]) <= SU_LIT2D_MAX_COORD && fabsf(d->view_min[1]) <= SU_LIT2D_MAX_COORD) ||
        !(d->view_size[0] > 0.0f && d->view_size[0] <= 2048.0f) || !(d->view_size[1] > 0.0f && d->view_size[1] <= 2048.0f) ||
        !(d->margin >= 0.0f && d->margin <= 32.0f)) return 0;
    if (!all_finite((const float *)&d->look, sizeof d->look / sizeof(float)) ||
        !(d->look.style[0] >= 0.0f && d->look.style[0] <= (float)SU_LIT2D_GROUND_EDEN)) return 0;
    if (d->light_count > SU_LIT2D_MAX_LIGHTS || (d->lights == NULL && d->light_count != 0u)) return 0;
    for (uint32_t i = 0; i < d->light_count; i++) {
        if (!all_finite((const float *)&d->lights[i], sizeof d->lights[i] / sizeof(float)) || !(d->lights[i].radius > 0.0f)) return 0;
    }
    if (d->cell_w == 0u || d->cell_h == 0u) return d->cell_w == d->cell_h;
    return d->cells != NULL && d->cell_w <= SU_LIT2D_MAX_CELLS && d->cell_h <= SU_LIT2D_MAX_CELLS / d->cell_w;
}

static int lit_order_cmp(const void *lhs, const void *rhs) {
    const SpriteOrder *a = lhs, *b = rhs;
    if (a->layer != b->layer) return a->layer < b->layer ? -1 : 1;
    return (a->index > b->index) - (a->index < b->index);
}

static void write_lit_sprite(SpriteInstance *dst, const SuRender2dSprite *s, uint32_t blend) {
    float c = cosf(s->rotation), n = sinf(s->rotation);
    uint32_t fx = (s->flags & SU_RENDER_2D_FLIP_X) != 0u ? 2u : 0u, fy = (s->flags & SU_RENDER_2D_FLIP_Y) != 0u ? 2u : 0u;
    uint32_t mode = blend == SU_RENDER_2D_ADDITIVE ? 1u : (s->flags & SU_RENDER_2D_UNLIT) != 0u ? 2u : 0u;
    SuWorldPos zero = {0};
    SuVec3f at = su_wpos_delta(s->pos, zero);
    dst->center_mode[0] = at.x + s->offset.x;
    dst->center_mode[1] = at.y + s->offset.y;
    dst->center_mode[2] = s->offset.z;
    dst->center_mode[3] = (float)((s->flags & 0xFFF0u) | mode);
    dst->axes[0] = c * s->size[0];
    dst->axes[1] = n * s->size[0];
    dst->axes[2] = -n * s->size[1];
    dst->axes[3] = c * s->size[1];
    dst->uv_rect[0] = s->uv_rect[fx];
    dst->uv_rect[1] = s->uv_rect[1u + fy];
    dst->uv_rect[2] = s->uv_rect[2u - fx];
    dst->uv_rect[3] = s->uv_rect[3u - fy];
    memcpy(dst->tint, s->tint, sizeof dst->tint);
}

static VkImageView ready_view(SuRenderer *r, SuRenderHandle h) {
    Res *t = su_rvk_get(r, h, RES_TEXTURE, NULL);
    if (t == NULL || t->state != SU_RENDER_STATE_READY || t->u.tex.layers != 1u || t->u.tex.depth > 1u) return VK_NULL_HANDLE;
    return t->u.tex.view;
}

static void write_lit_set(SuRenderer *r, SuLit2d *l, uint32_t slot, const VkImageView atlas[3]) {
    VkDescriptorBufferInfo bi[3];
    VkDescriptorImageInfo ii[SURFACE_SAMPLERS + STORAGE_IMAGES];
    VkWriteDescriptorSet w[18];
    uint32_t n = 0;
    LitTarget *targets[3] = {&l->ground_t, &l->scene_t, &l->view_t};
    bi[0] = (VkDescriptorBufferInfo){l->ubo[slot].buf, 0, VK_WHOLE_SIZE};
    bi[1] = (VkDescriptorBufferInfo){l->cells[slot].buf, 0, VK_WHOLE_SIZE};
    bi[2] = (VkDescriptorBufferInfo){l->lights[slot].buf, 0, VK_WHOLE_SIZE};
    memset(w, 0, sizeof w);
    for (uint32_t i = 0; i < 18u; i++) {
        w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[i].dstSet = l->set[slot];
        w[i].dstBinding = i;
        w[i].descriptorCount = lit_binding[i].count;
        w[i].descriptorType = lit_type[lit_binding[i].type];
        if (i < 3u) w[i].pBufferInfo = &bi[i];
        else w[i].pImageInfo = &ii[n];
        for (uint32_t k = 0; i >= 3u && k < lit_binding[i].count; k++, n++) {
            VkImageView v;
            VkImageLayout layout = i < 9u ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_GENERAL;
            VkSampler sampler = i < 6u ? r->nearest : l->smooth;
            switch (i) {
            case 3: case 4: case 5: v = atlas[i - 3u]; break;
            case 6: case 7: case 8: v = targets[i - 6u]->at[k].view; break;
            case 9: v = l->field_i[k].view; break;
            case 10: case 15: v = l->cascade_i[k].view; break;
            case 11: case 16: v = l->fluence_i[k].view; break;
            case 12: case 17: v = l->light_i[k].view; break;
            default: v = l->field_i[i - 13u].mip[k]; break;
            }
            ii[n] = (VkDescriptorImageInfo){i < 13u ? sampler : VK_NULL_HANDLE, v, layout};
        }
    }
    r->f.vkUpdateDescriptorSets(r->dev, 18, w, 0, NULL);
}

static void fence_all(SuRenderer *r, VkCommandBuffer cmd, VkPipelineStageFlags src, VkPipelineStageFlags dst) {
    VkMemoryBarrier mb;
    memset(&mb, 0, sizeof mb);
    mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    r->f.vkCmdPipelineBarrier(cmd, src, dst, 0, 1, &mb, 0, NULL, 0, NULL);
}

static void clear_images(SuRenderer *r, VkCommandBuffer cmd, LitImage *const *images, uint32_t count) {
    VkImageMemoryBarrier b[8];
    VkClearColorValue zero;
    memset(&zero, 0, sizeof zero);
    memset(b, 0, sizeof b);
    for (uint32_t i = 0; i < count; i++) {
        b[i].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b[i].dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b[i].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        b[i].newLayout = VK_IMAGE_LAYOUT_GENERAL;
        b[i].srcQueueFamilyIndex = b[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b[i].image = images[i]->img;
        b[i].subresourceRange = (VkImageSubresourceRange){VK_IMAGE_ASPECT_COLOR_BIT, 0, images[i]->levels, 0, 1};
    }
    r->f.vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, count, b);
    for (uint32_t i = 0; i < count; i++) {
        r->f.vkCmdClearColorImage(cmd, images[i]->img, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &b[i].subresourceRange);
        b[i].srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b[i].dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        b[i].oldLayout = VK_IMAGE_LAYOUT_GENERAL;
    }
    r->f.vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                              0, 0, NULL, 0, NULL, count, b);
}

/* Sizes the images, fills this slot's buffers and descriptors. Called with the slot's fence passed. */
int su_rvk_lit2d_prepare(SuRenderer *r, Frame *fr, uint32_t slot, const SuRenderFrameDesc *f) {
    SuLit2d *l = r->lit2d;
    const SuRender2dLit *d = f->lit_2d;
    SpriteOrder *order = r->sprite_order;
    LitUbo *u = l->ubo[slot].map;
    int32_t x0, y0, x1, y1, snap = 2;
    uint32_t w, h, count = 0;
    float tpt = 16.0f;
    int ordered = 1;
    l->active = 0;
    l->style = (uint32_t)d->look.style[0];
    if (l->ground[l->style] == VK_NULL_HANDLE &&
        !make_graphics(r, l, SPV(fullscreen_vert), SPV(lit2d_ground_frag), 0, (int32_t)l->style, &l->ground[l->style])) {
        return su_rvk_fail(r, SU_E_RESOURCE_LIMIT, "the ground pipeline of the lit 2D view") == SU_OK;
    }
    for (;;) { /* whole blocks of the coarsest cascade, so probes stay put while the camera pans */
        x0 = (int32_t)floorf((d->view_min[0] - d->margin) / (float)snap) * snap;
        y0 = (int32_t)floorf((d->view_min[1] - d->margin) / (float)snap) * snap;
        x1 = (int32_t)ceilf((d->view_min[0] + d->view_size[0] + d->margin) / (float)snap) * snap;
        y1 = (int32_t)ceilf((d->view_min[1] + d->view_size[1] + d->margin) / (float)snap) * snap;
        w = (uint32_t)((float)(x1 - x0) * tpt);
        h = (uint32_t)((float)(y1 - y0) * tpt);
        if ((w <= 2048u && h <= 2048u) || tpt <= 2.0f) break;
        tpt *= 0.5f;
        snap *= 2;
    }
    if (w > 4096u || h > 4096u) return su_rvk_fail(r, SU_E_INVALID_ARGUMENT, "the lit 2D view covers too many tiles") == SU_OK;
    if (w > l->scene_w || h > l->scene_h || r->width != l->view_w || r->height != l->view_h) {
        (void)r->f.vkDeviceWaitIdle(r->dev);
        if (w > l->scene_w || h > l->scene_h) {
            uint32_t aw = (w > l->scene_w ? w : l->scene_w), ah = (h > l->scene_h ? h : l->scene_h);
            free_scene_images(r, l);
            if (!make_scene_images(r, l, (aw + 127u) & ~127u, (ah + 127u) & ~127u)) goto memory;
        }
        if (r->width != l->view_w || r->height != l->view_h) {
            free_view_images(r, l);
            if (!make_view_images(r, l, r->width, r->height)) goto memory;
        }
    }
    l->used_w = w;
    l->used_h = h;
    memset(u, 0, sizeof *u);
    u->view[0] = d->view_min[0]; u->view[1] = d->view_min[1]; u->view[2] = d->view_size[0]; u->view[3] = d->view_size[1];
    u->screen[0] = (float)r->width; u->screen[1] = (float)r->height;
    u->screen[2] = 1.0f / (float)r->width; u->screen[3] = 1.0f / (float)r->height;
    u->scene[0] = (float)x0; u->scene[1] = (float)y0; u->scene[2] = tpt; u->scene[3] = 1.0f / tpt;
    u->scene_dim[0] = (float)w; u->scene_dim[1] = (float)h;
    u->scene_dim[2] = 1.0f / (float)l->scene_w; u->scene_dim[3] = 1.0f / (float)l->scene_h;
    u->cells[0] = d->cell_x; u->cells[1] = d->cell_y; u->cells[2] = (int32_t)d->cell_w; u->cells[3] = (int32_t)d->cell_h;
    u->misc[0] = (int32_t)d->light_count; u->misc[1] = l->history; u->misc[2] = CASCADES;
    u->look = d->look;
    if (d->cell_w != 0u) memcpy(l->cells[slot].map, d->cells, (size_t)d->cell_w * d->cell_h * sizeof *d->cells);
    if (d->light_count != 0u) memcpy(l->lights[slot].map, d->lights, d->light_count * sizeof *d->lights);
    l->scene_rect[0] = (float)x0; l->scene_rect[1] = (float)y0;
    l->scene_rect[2] = 2.0f / (float)(x1 - x0); l->scene_rect[3] = 2.0f / (float)(y1 - y0);
    l->view_rect[0] = d->view_min[0]; l->view_rect[1] = d->view_min[1];
    l->view_rect[2] = 2.0f / d->view_size[0]; l->view_rect[3] = 2.0f / d->view_size[1];
    for (uint32_t b = 0; b < f->sprite_2d_batch_count; b++) {
        const SuRender2dBatch *batch = &f->sprite_2d_batches[b];
        for (uint32_t i = batch->first_sprite; i < batch->first_sprite + batch->sprite_count; i++) {
            int32_t layer = f->sprites_2d[i].sort_layer;
            if (count != 0u && layer < order[count - 1u].layer) ordered = 0;
            order[count++] = (SpriteOrder){layer, i, b};
        }
    }
    if (!ordered) qsort(order, count, sizeof *order, lit_order_cmp);
    for (uint32_t i = 0; i < count; i++) {
        write_lit_sprite((SpriteInstance *)fr->sprites.map + i, &f->sprites_2d[order[i].index], f->sprite_2d_batches[order[i].batch].blend);
    }
    l->sprites = count;
    return 1;
memory:
    free_scene_images(r, l);
    free_view_images(r, l);
    return su_rvk_fail(r, SU_E_RESOURCE_LIMIT, "device memory for the lit 2D targets") == SU_OK;
}

static void surface_pass(SuRenderer *r, SuLit2d *l, Frame *fr, VkCommandBuffer cmd, const LitTarget *t, uint32_t w, uint32_t h,
                         const float rect[4], VkPipeline base, uint32_t sprites) {
    const VkShaderStageFlags all = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
    VkRenderPassBeginInfo rp;
    VkViewport vp = {0.0f, 0.0f, (float)w, (float)h, 0.0f, 1.0f};
    VkRect2D sc = {{0, 0}, {w, h}};
    VkDeviceSize zero = 0;
    memset(&rp, 0, sizeof rp);
    rp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rp.renderPass = l->pass;
    rp.framebuffer = t->fb;
    rp.renderArea = sc;
    r->f.vkCmdBeginRenderPass(cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);
    r->f.vkCmdSetViewport(cmd, 0, 1, &vp);
    r->f.vkCmdSetScissor(cmd, 0, 1, &sc);
    r->f.vkCmdPushConstants(cmd, l->layout, all, 0, 16, rect);
    r->f.vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, base);
    r->f.vkCmdDraw(cmd, 3, 1, 0, 0);
    if (sprites != 0u) {
        r->f.vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, l->sprite);
        r->f.vkCmdBindVertexBuffers(cmd, 0, 1, &fr->sprites.buf, &zero);
        r->f.vkCmdDraw(cmd, 6, sprites, 0, 0);
    }
    r->f.vkCmdEndRenderPass(cmd);
}

static void dispatch(SuRenderer *r, SuLit2d *l, VkCommandBuffer cmd, VkPipeline pipe, uint32_t w, uint32_t h, int32_t a, int32_t b) {
    int32_t push[4] = {a, b, 0, 0};
    r->f.vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
    r->f.vkCmdPushConstants(cmd, l->layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT, 0, 16, push);
    r->f.vkCmdDispatch(cmd, (w + 7u) / 8u, (h + 7u) / 8u, 1);
    fence_all(r, cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
}

/* Everything up to the composite; outside any render pass, after the frame's uploads. */
void su_rvk_lit2d_record(SuRenderer *r, Frame *fr, uint32_t slot, VkCommandBuffer cmd, const SuRenderFrameDesc *f) {
    SuLit2d *l = r->lit2d;
    const SuRender2dLit *d = f->lit_2d;
    VkImageView atlas[3] = {ready_view(r, d->albedo), ready_view(r, d->emissive), ready_view(r, d->normal)};
    uint32_t hw = l->used_w / 2u, hh = l->used_h / 2u;
    if (atlas[0] == VK_NULL_HANDLE || atlas[1] == VK_NULL_HANDLE || atlas[2] == VK_NULL_HANDLE) return; /* not active: dropped */
    if (l->fresh_scene) {
        LitImage *im[7] = {&l->field_i[0], &l->field_i[1], &l->cascade_i[0], &l->cascade_i[1], &l->fluence_i[0], &l->fluence_i[1], &l->fluence_i[2]};
        clear_images(r, cmd, im, 7);
        l->fresh_scene = 0;
    }
    if (l->fresh_view) {
        LitImage *im[4] = {&l->light_i[0], &l->light_i[1], &l->light_i[2], &l->light_i[3]};
        clear_images(r, cmd, im, 4);
        l->fresh_view = 0;
    }
    write_lit_set(r, l, slot, atlas);
    /* the previous frame's composite may still read the images this one overwrites */
    fence_all(r, cmd, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
              VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    r->f.vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, l->layout, 0, 1, &l->set[slot], 0, NULL);
    r->f.vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, l->layout, 0, 1, &l->set[slot], 0, NULL);
    surface_pass(r, l, fr, cmd, &l->ground_t, l->used_w, l->used_h, l->scene_rect, l->ground[l->style], 0);
    surface_pass(r, l, fr, cmd, &l->scene_t, l->used_w, l->used_h, l->scene_rect, l->copy, l->sprites);
    surface_pass(r, l, fr, cmd, &l->view_t, r->width, r->height, l->view_rect, l->copy, l->sprites);
    for (uint32_t m = 0; m < FIELD_MIPS; m++) dispatch(r, l, cmd, l->field, (hw >> m) + 1u, (hh >> m) + 1u, (int32_t)m, 0);
    for (int32_t c = (int32_t)CASCADES - 1; c >= 0; c--) dispatch(r, l, cmd, l->gi, l->used_w, l->used_h, c, c & 1);
    dispatch(r, l, cmd, l->gi, hw, hh, -1, 0);
    dispatch(r, l, cmd, l->light, (r->width + 1u) / 2u, (r->height + 1u) / 2u, 0, 0);
    l->history = 1;
    l->active = 1;
}

/* The composite; inside subpass 3 of the scene pass with the full viewport set. */
void su_rvk_lit2d_draw(SuRenderer *r, uint32_t slot, VkCommandBuffer cmd) {
    SuLit2d *l = r->lit2d;
    if (!l->active) { /* an atlas is not resident */
        r->stats.dropped += l->sprites;
        return;
    }
    r->f.vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, l->composite);
    r->f.vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, l->layout, 0, 1, &l->set[slot], 0, NULL);
    r->f.vkCmdDraw(cmd, 3, 1, 0, 0);
    r->stats.sprites_2d_drawn = l->sprites;
    r->stats.sprite_2d_draws = 2;
    r->stats.draws += 6;
}
