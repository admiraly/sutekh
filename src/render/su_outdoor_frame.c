/* sutekh/outdoor.h: one frame. od_prepare decides on the CPU what is drawn, od_record writes the commands. */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#include "render/su_outdoor_int.h"

#define TAU 6.283185307179586
#define CLOCK 16384.0              /* s: times given to shaders start over, floats would lose their small steps */
#define WIND_SPEED 14.0f           /* m/s of the clouds, as in sky_map.comp and common.glsl */
#define GRASS_SQUARE 8.0f

/* ---------- small helpers ---------- */

static float dot3(const float *a, const float *b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static int unit3(float *v) {
    float l = sqrtf(dot3(v, v));
    if (!(l > 1e-6f)) {
        return 0;
    }
    v[0] /= l;
    v[1] /= l;
    v[2] /= l;
    return 1;
}

static void cross3(const float *a, const float *b, float *c) {
    c[0] = a[1] * b[2] - a[2] * b[1];
    c[1] = a[2] * b[0] - a[0] * b[2];
    c[2] = a[0] * b[1] - a[1] * b[0];
}

static void turn(const SuQuatf *q, const float *v, float *out) {
    float t[3], u[3];
    const float a[3] = {q->x, q->y, q->z};
    uint32_t i;
    cross3(a, v, t);
    for (i = 0; i < 3u; i++) t[i] += q->w * v[i];
    cross3(a, t, u);
    for (i = 0; i < 3u; i++) out[i] = v[i] + 2.0f * u[i];
}

static float in01(float x) {
    return x > 0.0f ? (x < 1.0f ? x : 1.0f) : 0.0f; /* NaN becomes 0 */
}

static int inverse(const float *m, float *out) {
    double a[4][8];
    int i, j, k;
    for (i = 0; i < 4; i++) {
        for (j = 0; j < 4; j++) {
            a[i][j] = m[j * 4 + i];
            a[i][j + 4] = i == j ? 1.0 : 0.0;
        }
    }
    for (i = 0; i < 4; i++) {
        int best = i;
        double p;
        for (k = i + 1; k < 4; k++) {
            if (fabs(a[k][i]) > fabs(a[best][i])) best = k;
        }
        if (fabs(a[best][i]) < 1e-30) {
            return 0;
        }
        for (j = 0; j < 8; j++) {
            double t = a[i][j];
            a[i][j] = a[best][j];
            a[best][j] = t;
        }
        p = a[i][i];
        for (j = 0; j < 8; j++) a[i][j] /= p;
        for (k = 0; k < 4; k++) {
            double f = a[k][i];
            for (j = 0; k != i && j < 8; j++) a[k][j] -= f * a[i][j];
        }
    }
    for (i = 0; i < 4; i++) {
        for (j = 0; j < 4; j++) out[j * 4 + i] = (float)a[i][j + 4];
    }
    return 1;
}

static int sphere_in(const float plane[5][4], const float *c, float r) {
    uint32_t i;
    for (i = 0; i < 5u; i++) {
        if (dot3(plane[i], c) + plane[i][3] < -r) return 0;
    }
    return 1;
}

static int box_in(const float plane[5][4], const float *lo, const float *hi) {
    uint32_t i;
    for (i = 0; i < 5u; i++) {
        float d = plane[i][3];
        uint32_t k;
        for (k = 0; k < 3u; k++) d += plane[i][k] * (plane[i][k] > 0.0f ? hi[k] : lo[k]);
        if (d < 0.0f) return 0;
    }
    return 1;
}

/* ---------- squares of ground and sea ---------- */

typedef struct Square {
    float x, z, size;
    float lo[3], hi[3];            /* relative to the camera */
    float dist;
} Square;

typedef struct Walk {
    const SuOutdoor *o;
    const float *cam;
    float leaf, reach;
    int sea;
    Square *out;
    uint32_t n, cap;
} Walk;

static void heights(const SuOutdoor *o, float x, float z, float size, float *lo, float *hi) {
    int side = (int)o->node_side;
    int x0 = (int)floorf((x + o->half) / OD_GROUND_LEAF);
    int z0 = (int)floorf((z + o->half) / OD_GROUND_LEAF);
    int x1 = (int)ceilf((x + size + o->half) / OD_GROUND_LEAF);
    int z1 = (int)ceilf((z + size + o->half) / OD_GROUND_LEAF);
    int i, k;
    *lo = 1e9f;
    *hi = -1e9f;
    if (x0 < 0 || z0 < 0 || x1 > side || z1 > side) {
        *lo = o->outside_lo;
        *hi = o->outside_hi;
    }
    x0 = x0 < 0 ? 0 : x0;
    z0 = z0 < 0 ? 0 : z0;
    x1 = x1 > side ? side : x1;
    z1 = z1 > side ? side : z1;
    for (k = z0; k < z1; k++) {
        for (i = x0; i < x1; i++) {
            float l = o->node_lo[k * side + i], h = o->node_hi[k * side + i];
            *lo = l < *lo ? l : *lo;
            *hi = h > *hi ? h : *hi;
        }
    }
}

static void walk(Walk *w, float x, float z, float size) {
    const SuOutdoor *o = w->o;
    Square s;
    float lo, hi;
    float d[3];
    uint32_t i;
    heights(o, x, z, size, &lo, &hi);
    if (w->sea) {
        if (lo > o->water_level + 3.0f) {
            return;
        }
        lo = o->water_level - 6.0f;
        hi = o->water_level + 6.0f;
    } else if (o->has_sea && hi < o->water_level - 26.0f) {
        return; /* too deep to be seen */
    }
    s.x = x;
    s.z = z;
    s.size = size;
    s.lo[0] = x - w->cam[0];
    s.hi[0] = s.lo[0] + size;
    s.lo[1] = lo - w->cam[1];
    s.hi[1] = hi - w->cam[1];
    s.lo[2] = z - w->cam[2];
    s.hi[2] = s.lo[2] + size;
    for (i = 0; i < 3u; i++) d[i] = s.lo[i] > 0.0f ? s.lo[i] : (s.hi[i] < 0.0f ? -s.hi[i] : 0.0f);
    s.dist = sqrtf(dot3(d, d));
    if (size > w->leaf * 1.5f && s.dist < w->reach * size * 0.5f) {
        float h = size * 0.5f;
        walk(w, x, z, h);
        walk(w, x + h, z, h);
        walk(w, x, z + h, h);
        walk(w, x + h, z + h, h);
        return;
    }
    if (w->n < w->cap) {
        w->out[w->n++] = s;
    }
}

static int nearer(const void *a, const void *b) {
    float x = ((const Square *)a)->dist, y = ((const Square *)b)->dist;
    return x < y ? -1 : (x > y ? 1 : 0);
}

/* ---------- shadow maps ---------- */

static void cascades(SuOutdoor *o, const SuOutdoorFrame *f, const float *cam, const float *fwd, const float *light, float reach) {
    OdPlan *p = &o->plan;
    OdGlobals *g = &o->now;
    const uint32_t n = o->cascades;
    const float first = 14.0f;
    float right[3], up[3];
    const float sky[3] = {0.0f, 1.0f, 0.0f};
    float flat[2] = {fwd[0], fwd[2]};
    float fl = sqrtf(flat[0] * flat[0] + flat[1] * flat[1]);
    uint32_t c, i;
    /* how often each map is redrawn, and in which of those frames: never more than two maps in a frame (one when low) */
    static const uint32_t every_high[OD_CASCADES] = {1, 2, 4, 8};
    static const uint32_t turn_high[OD_CASCADES] = {0, 0, 1, 3};
    static const uint32_t every_low[OD_CASCADES] = {2, 4, 8, 8};
    static const uint32_t turn_low[OD_CASCADES] = {0, 1, 3, 7};
    (void)f;
    cross3(sky, light, right);
    if (!unit3(right)) {
        right[0] = 1.0f;
        right[1] = right[2] = 0.0f;
    }
    cross3(light, right, up);
    if (fl > 1e-4f) {
        flat[0] /= fl;
        flat[1] /= fl;
    }
    o->stats.shadow_maps = 0;
    for (c = 0; c < n; c++) {
        float r = reach * powf(first / reach, 1.0f - (float)c / (float)(n - 1u));
        uint32_t every = o->low ? every_low[c] : every_high[c];
        uint32_t turn = o->low ? turn_low[c] : turn_high[c];
        float ahead = c == 0u ? 0.62f : (c == 1u ? 0.45f : 0.0f); /* maps kept for long must hold when the camera turns */
        float moved[3];
        int again;
        for (i = 0; i < 3u; i++) moved[i] = cam[i] - o->cascade_cam[c][i];
        again = !o->cascade_drawn[c] || p->reset || o->cascade_reach[c] != r || o->frames % every == turn ||
                dot3(moved, moved) > r * r * 0.01f || dot3(light, o->cascade_light[c]) < 0.99985f;
        if (again) {
            float texel = 2.0f * r / (float)o->shadow_size;
            float deep = r * 1.4f + 130.0f;
            float at[3];
            float a, b, l;
            float *m = o->cascade_vp[c];
            float(*pl)[4] = p->plane[1u + c];
            at[0] = cam[0] + flat[0] * r * ahead;
            at[1] = cam[1];
            at[2] = cam[2] + flat[1] * r * ahead;
            /* whole texels in the light's own directions: edges do not crawl while the camera moves */
            a = roundf(dot3(at, right) / texel) * texel - dot3(cam, right);
            b = roundf(dot3(at, up) / texel) * texel - dot3(cam, up);
            l = dot3(at, light) - dot3(cam, light);
            memset(m, 0, 16u * sizeof *m);
            for (i = 0; i < 3u; i++) {
                m[i * 4u] = right[i] / r;
                m[i * 4u + 1u] = -up[i] / r;
                m[i * 4u + 2u] = -light[i] / (2.0f * deep);
                pl[0][i] = right[i];
                pl[1][i] = -right[i];
                pl[2][i] = up[i];
                pl[3][i] = -up[i];
                pl[4][i] = light[i];
            }
            m[12] = -a / r;
            m[13] = b / r;
            m[14] = l / (2.0f * deep) + 0.5f;
            m[15] = 1.0f;
            pl[0][3] = r - a;
            pl[1][3] = r + a;
            pl[2][3] = r - b;
            pl[3][3] = r + b;
            pl[4][3] = deep - l;
            memcpy(o->cascade_cam[c], cam, sizeof o->cascade_cam[c]);
            memcpy(o->cascade_light[c], light, sizeof o->cascade_light[c]);
            memcpy(g->shadow_vp[c], m, 16u * sizeof *m);
            o->cascade_reach[c] = r;
            o->cascade_texel[c] = texel;
            o->cascade_drawn[c] = 1;
            p->views |= 2u << c;
            o->stats.shadow_maps++;
        } else {
            float *m = g->shadow_vp[c];
            memcpy(m, o->cascade_vp[c], 16u * sizeof *m);
            for (i = 0; i < 3u; i++) m[12u + i] += m[i] * moved[0] + m[4u + i] * moved[1] + m[8u + i] * moved[2];
        }
        g->shadow_size[c] = o->cascade_texel[c];
    }
    g->shadow[0] = 1.0f / (float)o->shadow_size;
    g->shadow[1] = (float)n;
    g->shadow[2] = reach * 0.95f;
    g->shadow[3] = o->low ? 0.0f : 1.0f;
}

/* ---------- characters ---------- */

static void figures(SuOutdoor *o, OdSpare *sp, const SuOutdoorFrame *f, const float *cam, float proj) {
    OdPlan *p = &o->plan;
    VkDrawIndexedIndirectCommand *cmds =
        (VkDrawIndexedIndirectCommand *)(void *)((uint8_t *)sp->stage.map + o->off_cmds) + OD_VIEWS * OD_MAX_DRAWS;
    uint32_t *visible = (uint32_t *)(void *)((uint8_t *)sp->stage.map + o->off_visible);
    static uint32_t seen[OD_MAX_FIGURES];   /* views */
    static uint32_t level[OD_MAX_FIGURES];
    static uint32_t skinned[OD_MAX_FIGURES];
    uint32_t next = o->desc.max_vertices;
    const uint32_t end = o->desc.max_vertices + o->desc.max_figure_vertices;
    uint32_t i, v, c, d;
    p->skins = p->fig_cmds = 0;
    memset(p->fig, 0, sizeof p->fig);
    for (i = 0; i < p->figures; i++) {
        const SuOutdoorFigure *a = &f->figures[i];
        const OdMesh *m = &o->meshes[a->at.model];
        float c3[3];
        float r = m->sphere[3] * a->at.scale * 1.25f; /* a pose reaches farther than the bind pose */
        float size;
        uint32_t l = 0;
        seen[i] = 0;
        turn(&a->at.rot, m->sphere, c3);
        for (v = 0; v < 3u; v++) c3[v] = c3[v] * a->at.scale + a->at.pos[v] - cam[v];
        size = r * proj / fmaxf(sqrtf(dot3(c3, c3)), 1e-3f);
        if ((a->at.flags & SU_OUTDOOR_HIDDEN) != 0u || size < m->min_size) {
            continue;
        }
        while (l + 1u < m->lods && size < m->lod_size[l + 1u]) l++;
        for (v = 0; v < OD_VIEWS; v++) {
            if ((p->views >> v & 1u) != 0u && (v == 0u || ((a->at.flags & SU_OUTDOOR_NO_SHADOW) == 0u && size >= m->shadow_min)) &&
                sphere_in((const float(*)[4])p->plane[v], c3, r)) {
                seen[i] |= 1u << v;
            }
        }
        if (seen[i] == 0u || next + m->lod[l].vertex_count > end) {
            seen[i] = 0;
            continue;
        }
        level[i] = l;
        skinned[i] = next;
        p->skin[p->skins].src = m->lod[l].first_vertex;
        p->skin[p->skins].dst = next;
        p->skin[p->skins].count = m->lod[l].vertex_count;
        p->skin[p->skins].bone = a->first_bone * 3u;
        p->skin[p->skins].first_weight = m->weights + m->lod[l].first_weight;
        p->skins++;
        next += m->lod[l].vertex_count;
    }
    o->stats.figures = p->skins;
    for (v = 0; v < OD_VIEWS && p->skins > 0u; v++) {
        for (c = 0; c < OD_CLASSES; c++) {
            p->fig[v][c].first = p->fig_cmds;
            for (i = 0; i < p->figures && (p->views >> v & 1u) != 0u; i++) {
                if ((seen[i] >> v & 1u) == 0u) {
                    continue;
                }
                for (d = o->class_first[c]; d < o->class_first[c + 1u]; d++) {
                    const OdDrawRef *ref = &o->draw_refs[d];
                    VkDrawIndexedIndirectCommand *k;
                    if (ref->mesh != f->figures[i].at.model || ref->lod != level[i] || p->fig_cmds >= OD_MAX_FIGURE_DRAWS) {
                        continue;
                    }
                    k = &cmds[p->fig_cmds];
                    k->indexCount = o->subs[ref->sub].index_count;
                    k->instanceCount = 1;
                    k->firstIndex = o->subs[ref->sub].first_index;
                    k->vertexOffset = (int32_t)skinned[i];
                    k->firstInstance = o->desc.max_visible + p->fig_cmds;
                    visible[p->fig_cmds] = (o->placed_count + p->moving + i) | (d << 20);
                    p->fig_cmds++;
                }
            }
            p->fig[v][c].count = p->fig_cmds - p->fig[v][c].first;
        }
    }
}

/* ---------- lamps ---------- */

static void lamps(SuOutdoor *o, const SuOutdoorFrame *f, const float *cam) {
    OdGlobals *g = &o->now;
    float key[SU_OUTDOOR_MAX_LIGHTS];
    uint32_t n = 0;
    uint32_t i;
    for (i = 0; i < f->light_count; i++) {
        const SuOutdoorLight *l = &f->lights[i];
        float d[3];
        float k;
        uint32_t at;
        for (at = 0; at < 3u; at++) d[at] = l->pos[at] - cam[at];
        k = sqrtf(dot3(d, d)) - l->radius;
        if (!(l->radius > 0.0f) || !isfinite(k)) {
            continue;
        }
        at = n < SU_OUTDOOR_MAX_LIGHTS ? n : SU_OUTDOOR_MAX_LIGHTS - 1u;
        if (n == SU_OUTDOOR_MAX_LIGHTS && k >= key[at]) {
            continue;
        }
        for (; at > 0u && key[at - 1u] > k; at--) {
            key[at] = key[at - 1u];
            memcpy(g->lights[at * 2u], g->lights[at * 2u - 2u], 8u * sizeof(float));
        }
        key[at] = k;
        memcpy(g->lights[at * 2u], d, sizeof d);
        g->lights[at * 2u][3] = l->radius;
        memcpy(g->lights[at * 2u + 1u], l->color, sizeof l->color);
        g->lights[at * 2u + 1u][3] = 0.0f;
        n = n < SU_OUTDOOR_MAX_LIGHTS ? n + 1u : n;
    }
    g->count[0] = n;
}

/* ---------- the CPU's part ---------- */

static void collect(SuOutdoor *o, OdSpare *sp) {
    uint64_t t[OD_STAMPS];
    double ms = (double)o->r->info.timestamp_period_ns * 1e-6;
    double *to[OD_STAMPS - 1u];
    uint32_t i;
    if (!sp->stamped || sp->stamps == VK_NULL_HANDLE ||
        o->r->f.vkGetQueryPoolResults(o->r->dev, sp->stamps, 0, OD_STAMPS, sizeof t, t, sizeof t[0], VK_QUERY_RESULT_64_BIT) !=
            VK_SUCCESS) {
        return;
    }
    sp->stamped = 0;
    to[0] = &o->stats.gpu_prepare_ms;
    to[1] = &o->stats.gpu_shadow_ms;
    to[2] = &o->stats.gpu_solid_ms;
    to[3] = &o->stats.gpu_contact_ms;
    to[4] = &o->stats.gpu_sea_ms;
    to[5] = &o->stats.gpu_finish_ms;
    for (i = 0; i < 6u; i++) *to[i] = (double)(t[i + 1u] - t[i]) * ms;
    o->stats.gpu_finish_ms += (double)(t[7] - t[6]) * ms;
    o->stats.gpu_total_ms = (double)(t[7] - t[0]) * ms;
}

static uint32_t check(SuOutdoor *o, const SuOutdoorFrame *f) {
    uint32_t i;
    if (f == NULL || f->struct_size != sizeof *f || (f->objects == NULL && f->object_count > 0u) ||
        (f->figures == NULL && f->figure_count > 0u) || (f->bones == NULL && f->bone_count > 0u) ||
        (f->lights == NULL && f->light_count > 0u) || (f->puffs == NULL && f->puff_count > 0u) || !isfinite(f->time_s)) {
        return od_fail(o, SU_E_INVALID_ARGUMENT, "invalid outdoor frame");
    }
    if (!o->has_ground) {
        return od_fail(o, SU_E_INVALID_ARGUMENT, "su_outdoor_ground has not been called");
    }
    if (f->object_count > OD_MAX_MOVING || f->figure_count > OD_MAX_FIGURES || f->bone_count > OD_MAX_BONES ||
        f->puff_count > SU_OUTDOOR_MAX_PUFFS) {
        return od_fail(o, SU_E_RESOURCE_LIMIT, "more than %u objects, %u figures, %u bones or %u puffs", OD_MAX_MOVING, OD_MAX_FIGURES,
                       OD_MAX_BONES, SU_OUTDOOR_MAX_PUFFS);
    }
    for (i = 0; i < f->object_count; i++) {
        if (f->objects[i].model >= o->mesh_count) {
            return od_fail(o, SU_E_INVALID_ARGUMENT, "object %u: no such model", (unsigned)i);
        }
    }
    for (i = 0; i < f->figure_count; i++) {
        const SuOutdoorFigure *a = &f->figures[i];
        if (a->at.model >= o->mesh_count || o->meshes[a->at.model].weights == UINT32_MAX || a->first_bone >= f->bone_count) {
            return od_fail(o, SU_E_INVALID_ARGUMENT, "figure %u: no such model, no bone weights or no bones", (unsigned)i);
        }
    }
    return SU_OK;
}

uint32_t od_prepare(SuOutdoor *o, uint32_t slot, const SuRenderFrameDesc *frame) {
    const SuOutdoorFrame *f = frame->outdoor_frame;
    OdSpare *sp = &o->spare[slot];
    OdPlan *p = &o->plan;
    OdGlobals *g = &o->now;
    static Square squares[2048];
    double t0 = su_rvk_now_ms();
    uint8_t *stage = sp->stage.map;
    SuMat4f view, proj, vp;
    SuVec3f rel;
    float cam[3], fwd[3], sun[3], moon[3], wind[2], storm[2];
    float len, reach, py;
    double clock;
    uint32_t st, i, v, k;
    Walk w;
    collect(o, sp);
    st = check(o, f);
    if (st != SU_OK) {
        return st;
    }
    memset(o->mesh_dynamic, 0, OD_MAX_MESHES * sizeof *o->mesh_dynamic);
    for (i = 0; i < f->object_count; i++) o->mesh_dynamic[f->objects[i].model]++;
    for (i = 0; i < o->mesh_count; i++) {
        if (o->mesh_dynamic[i] > 0u && !o->meshes[i].used) {
            o->meshes[i].used = 1;
            o->layout_dirty = 1;
        }
    }
    for (i = 0; i < f->figure_count; i++) {
        if (!o->meshes[f->figures[i].at.model].used) {
            o->meshes[f->figures[i].at.model].used = 1;
            o->layout_dirty = 1;
        }
    }
    st = od_targets(o);
    if (st == SU_OK) st = od_layout(o);
    if (st != SU_OK) {
        return st;
    }
    p->reset = f->reset != 0u || o->frames == 0u;
    p->dt = f->dt_s > 0.0f ? (f->dt_s < 0.25f ? f->dt_s : 0.25f) : 0.0f;
    p->moving = f->object_count;
    p->figures = f->figure_count;
    p->bones = f->bone_count;
    p->views = 1u;
    clock = fmod(f->time_s, CLOCK);
    memset(g, 0, sizeof *g);

    /* camera */
    rel = su_wpos_delta(frame->camera.pos, f->origin);
    cam[0] = rel.x;
    cam[1] = rel.y;
    cam[2] = rel.z;
    view = su_render_camera_view(&frame->camera);
    proj = su_mat4f_perspective_rz(frame->camera.fov_y, (float)o->out_w / (float)o->out_h, frame->camera.near_z);
    py = -proj.m[5];
    vp = su_mat4f_mul(proj, view);
    memcpy(g->vp, vp.m, sizeof g->vp);
    if (!inverse(vp.m, g->inv_vp)) {
        return od_fail(o, SU_E_INVALID_ARGUMENT, "the camera has no direction");
    }
    fwd[0] = vp.m[3]; /* the row that yields depth */
    fwd[1] = vp.m[7];
    fwd[2] = vp.m[11];
    (void)unit3(fwd);
    for (k = 0; k < 4u; k++) {
        float x = vp.m[k * 4u], y = vp.m[k * 4u + 1u], z = vp.m[k * 4u + 2u], wv = vp.m[k * 4u + 3u];
        p->plane[0][0][k] = wv + x;
        p->plane[0][1][k] = wv - x;
        p->plane[0][2][k] = wv + y;
        p->plane[0][3][k] = wv - y;
        p->plane[0][4][k] = wv - z;
    }
    for (k = 0; k < 5u; k++) {
        float l = sqrtf(dot3(p->plane[0][k], p->plane[0][k]));
        for (i = 0; i < 4u && l > 0.0f; i++) p->plane[0][k][i] /= l;
    }
    memcpy(g->cam, cam, sizeof cam);
    g->cam[3] = frame->camera.near_z;
    g->view[0] = (float)o->w;
    g->view[1] = (float)o->h;
    g->view[2] = py;
    g->view[3] = (float)clock;
    memcpy(g->fwd, fwd, sizeof fwd);
    g->fwd[3] = f->exposure > 0.0f ? f->exposure : 1.0f;

    /* sun, moon, weather */
    memcpy(sun, f->sun_dir, sizeof sun);
    memcpy(moon, f->moon_dir, sizeof moon);
    if (!unit3(sun)) {
        sun[0] = 0.0f;
        sun[1] = 1.0f;
        sun[2] = 0.0f;
    }
    if (!unit3(moon)) {
        moon[0] = moon[2] = 0.0f;
        moon[1] = -1.0f;
    }
    memcpy(g->sun, sun, sizeof sun);
    g->sun[3] = f->sun_strength > 0.0f ? f->sun_strength : 20.0f;
    memcpy(g->moon, moon, sizeof moon);
    g->moon[3] = f->moon_strength > 0.0f && moon[1] > -0.05f ? f->moon_strength : 0.0f;
    if (sun[1] > -0.035f || g->moon[3] <= 0.0f) {
        memcpy(g->light, sun, sizeof sun);
        g->light[3] = 1.0f;
    } else {
        memcpy(g->light, moon, sizeof moon);
        g->light[3] = 0.0f;
    }
    if (g->light[1] < 0.05f) { /* shadows of a light at the horizon would never end */
        float l[3] = {g->light[0], 0.0f, g->light[2]};
        if (unit3(l)) {
            g->light[0] = l[0] * 0.99875f;
            g->light[1] = 0.05f;
            g->light[2] = l[2] * 0.99875f;
        }
    }
    wind[0] = f->wind[0];
    wind[1] = f->wind[1];
    len = sqrtf(wind[0] * wind[0] + wind[1] * wind[1]);
    if (!(len > 1e-4f)) {
        wind[0] = len = 1.0f;
        wind[1] = 0.0f;
    }
    g->wind[0] = wind[0] / len;
    g->wind[1] = wind[1] / len;
    g->wind[2] = in01(f->wind_strength);
    g->wind[3] = in01(f->storm);
    g->fog[0] = f->fog > 0.0f ? f->fog : 0.00035f;
    g->fog[1] = f->fog_height > 0.0f ? f->fog_height : 90.0f;
    g->fog[2] = in01(f->cloud);
    g->fog[3] = in01(f->rain);
    g->ground[0] = o->half;
    g->ground[1] = o->spacing;
    g->ground[2] = (float)o->points;
    g->ground[3] = o->low ? 0.0f : 1.0f;
    g->water[0] = o->water_level;
    g->water[1] = o->last_wave_height = f->wave_height > 0.0f ? f->wave_height : 0.0f;
    g->water[2] = f->surf_height > 0.0f ? f->surf_height : 0.0f;
    g->water[3] = o->has_sea ? 1.0f : 0.0f;
    memcpy(g->wave_len, o->wave_len, sizeof g->wave_len);
    storm[0] = f->storm_dir[0];
    storm[1] = f->storm_dir[1];
    len = sqrtf(storm[0] * storm[0] + storm[1] * storm[1]);
    g->storm[0] = len > 1e-4f ? storm[0] / len : 1.0f;
    g->storm[1] = len > 1e-4f ? storm[1] / len : 0.0f;
    g->storm[2] = in01(f->storm_far);
    g->storm[3] = in01(f->flash);
    g->count[1] = (uint32_t)o->frames;
    g->count[2] = o->low ? 1u : 2u;
    g->count[3] = o->layer_bits;
    memcpy(g->layer, o->layer, sizeof g->layer);
    memcpy(g->grass, o->grass, sizeof g->grass);
    memcpy(g->dry_grass, o->dry_grass, sizeof g->dry_grass);
    memcpy(g->absorb, o->absorb, sizeof g->absorb);
    memcpy(g->deep, o->deep, sizeof g->deep);
    lamps(o, f, cam);

    /* sky: the next rows of the map in the making; when it is complete it becomes the newer of the two shown */
    p->sky_all = p->reset || !o->sky_ready;
    p->sky_first = o->sky_row;
    if (p->sky_all) {
        for (i = 0; i < OD_SKIES; i++) o->sky_time[i] = f->time_s;
        o->sky_row = 0;
        o->sky_ready = 1;
        p->sky_rows = o->desc.sky_size;
    } else {
        uint32_t making = (o->sky_at + 2u) % OD_SKIES;
        if (o->sky_row == 0u) o->sky_time[making] = f->time_s;
        p->sky_rows = (o->desc.sky_size / 96u + 7u) & ~7u;
        o->sky_row += p->sky_rows;
        if (o->sky_row >= o->desc.sky_size) {
            o->sky_row = 0;
            o->sky_at = (o->sky_at + 1u) % OD_SKIES;
        }
    }
    {
        double newer = o->sky_time[(o->sky_at + 1u) % OD_SKIES];
        float drift = (float)(f->time_s - newer) * -WIND_SPEED;
        g->sky[0] = p->sky_all ? 1.0f : (float)o->sky_row / (float)o->desc.sky_size;
        g->sky[1] = (float)(o->sky_levels - 1u);
        g->sky[2] = g->wind[0] * drift;
        g->sky[3] = g->wind[1] * drift;
        g->wave_len[3] = (float)(newer - o->sky_time[o->sky_at]);
    }

    /* shadows */
    reach = f->shadow_reach > 0.0f ? f->shadow_reach : (o->low ? 160.0f : 420.0f);
    cascades(o, f, cam, fwd, g->light, reach < 40.0f ? 40.0f : reach);

    /* moving things and the culling step's draw commands */
    if (p->moving > 0u) memcpy(stage, f->objects, (size_t)p->moving * sizeof(OdInst));
    for (i = 0; i < p->figures; i++) memcpy(stage + (p->moving + i) * sizeof(OdInst), &f->figures[i].at, sizeof(OdInst));
    if (p->bones > 0u) memcpy(stage + o->off_bones, f->bones, (size_t)p->bones * 48u);
    k = 0;
    for (v = 0; v < OD_VIEWS; v++) {
        VkDrawIndexedIndirectCommand *c =
            (VkDrawIndexedIndirectCommand *)(void *)(stage + o->off_cmds) + (size_t)v * OD_MAX_DRAWS;
        for (i = 0; i < o->draw_count && (p->views >> v & 1u) != 0u; i++) {
            const OdDrawRef *ref = &o->draw_refs[i];
            const OdMesh *m = &o->meshes[ref->mesh];
            uint32_t most = m->static_count + o->mesh_dynamic[ref->mesh];
            c[i].indexCount = o->subs[ref->sub].index_count;
            c[i].instanceCount = 0;
            c[i].firstIndex = o->subs[ref->sub].first_index;
            c[i].vertexOffset = (int32_t)m->lod[ref->lod].first_vertex;
            c[i].firstInstance = k;
            k += most;
        }
    }
    if (k > o->visible_room) {
        return od_fail(o, SU_E_RESOURCE_LIMIT, "the draw lists need %u entries, SuOutdoorDesc.max_visible is %u", (unsigned)k,
                       (unsigned)o->visible_room);
    }
    figures(o, sp, f, cam, py);

    /* ground */
    memset(&w, 0, sizeof w);
    w.o = o;
    w.cam = cam;
    w.leaf = OD_GROUND_LEAF;
    w.reach = OD_GROUND_REACH;
    w.out = squares;
    w.cap = sizeof squares / sizeof squares[0];
    walk(&w, -8192.0f, -8192.0f, 8192.0f);
    walk(&w, 0.0f, -8192.0f, 8192.0f);
    walk(&w, -8192.0f, 0.0f, 8192.0f);
    walk(&w, 0.0f, 0.0f, 8192.0f);
    qsort(squares, w.n, sizeof *squares, nearer);
    {
        float *to = sp->ground_nodes.map;
        uint32_t n = 0;
        for (v = 0; v < OD_VIEWS; v++) {
            p->ground[v].first = n;
            for (i = 0; i < w.n && (p->views >> v & 1u) != 0u && n < OD_MAX_GROUND_NODES; i++) {
                if (box_in((const float(*)[4])p->plane[v], squares[i].lo, squares[i].hi)) {
                    to[n * 4u] = squares[i].x;
                    to[n * 4u + 1u] = squares[i].z;
                    to[n * 4u + 2u] = squares[i].size;
                    to[n * 4u + 3u] = 0.0f;
                    n++;
                }
            }
            p->ground[v].count = n - p->ground[v].first;
        }
        o->stats.ground_squares = p->ground[0].count;
    }
    /* sea */
    p->sea_nodes = 0;
    if (o->has_sea) {
        float *to = sp->sea_nodes.map;
        w.n = 0;
        w.sea = 1;
        w.leaf = OD_SEA_LEAF;
        walk(&w, -32768.0f, -32768.0f, 32768.0f);
        walk(&w, 0.0f, -32768.0f, 32768.0f);
        walk(&w, -32768.0f, 0.0f, 32768.0f);
        walk(&w, 0.0f, 0.0f, 32768.0f);
        qsort(squares, w.n, sizeof *squares, nearer);
        for (i = 0; i < w.n && p->sea_nodes < OD_MAX_SEA_NODES; i++) {
            if (box_in((const float(*)[4])p->plane[0], squares[i].lo, squares[i].hi)) {
                to[p->sea_nodes * 4u] = squares[i].x;
                to[p->sea_nodes * 4u + 1u] = squares[i].z;
                to[p->sea_nodes * 4u + 2u] = squares[i].size;
                to[p->sea_nodes * 4u + 3u] = squares[i].size * OD_GROUND_REACH;
                p->sea_nodes++;
            }
        }
    }
    o->stats.sea_squares = p->sea_nodes;
    /* the waves' phases, exact at any time of the day */
    {
        float *to = (float *)(void *)(stage + o->off_grass + 2u * sizeof(VkDrawIndirectCommand));
        for (i = 0; i < OD_WAVE_LAYERS * OD_WAVES; i++) {
            const float *a = o->wave_list[i * 2u];
            to[i * 8u] = a[0];
            to[i * 8u + 1u] = a[1];
            to[i * 8u + 2u] = a[2];
            to[i * 8u + 3u] = 0.0f;
            to[i * 8u + 4u] = (float)((double)a[4] - fmod((double)a[3] * f->time_s, TAU));
            to[i * 8u + 5u] = to[i * 8u + 6u] = to[i * 8u + 7u] = 0.0f;
        }
    }
    /* grass */
    p->grass_squares = 0;
    p->grass_reach = f->grass_reach < 0.0f ? 0.0f : (f->grass_reach > 0.0f ? f->grass_reach : (o->low ? 30.0f : 70.0f));
    if (p->grass_reach > 90.0f) p->grass_reach = 90.0f;
    {
        VkDrawIndirectCommand *c = (VkDrawIndirectCommand *)(void *)(stage + o->off_grass);
        int n = (int)ceilf(p->grass_reach / GRASS_SQUARE) + 1;
        int cx = (int)floorf(cam[0] / GRASS_SQUARE), cz = (int)floorf(cam[2] / GRASS_SQUARE);
        int x, z;
        memset(c, 0, 2u * sizeof *c);
        c[0].vertexCount = o->low ? 2u * 9u : 5u * 11u; /* tufts: see grass.vert */
        c[1].vertexCount = o->low ? 7u : 3u * 7u;
        for (z = cz - n; z <= cz + n && p->grass_reach > 0.0f; z++) {
            for (x = cx - n; x <= cx + n; x++) {
                float q[3], hi[3], d[2], lo_, hi_;
                float corner[2] = {(float)x * GRASS_SQUARE, (float)z * GRASS_SQUARE};
                if (corner[0] < -o->half || corner[1] < -o->half || corner[0] + GRASS_SQUARE > o->half ||
                    corner[1] + GRASS_SQUARE > o->half) {
                    continue;
                }
                heights(o, corner[0], corner[1], GRASS_SQUARE, &lo_, &hi_);
                q[0] = corner[0] - cam[0];
                q[1] = lo_ - cam[1];
                q[2] = corner[1] - cam[2];
                hi[0] = q[0] + GRASS_SQUARE;
                hi[1] = hi_ + o->grass[3] * 1.25f - cam[1];
                hi[2] = q[2] + GRASS_SQUARE;
                d[0] = q[0] > 0.0f ? q[0] : (hi[0] < 0.0f ? -hi[0] : 0.0f);
                d[1] = q[2] > 0.0f ? q[2] : (hi[2] < 0.0f ? -hi[2] : 0.0f);
                if ((o->has_sea && hi_ < o->water_level) || d[0] * d[0] + d[1] * d[1] > p->grass_reach * p->grass_reach ||
                    !box_in((const float(*)[4])p->plane[0], q, hi) || p->grass_squares >= 1024u) {
                    continue;
                }
                p->grass_corner[p->grass_squares][0] = corner[0];
                p->grass_corner[p->grass_squares][1] = corner[1];
                p->grass_squares++;
            }
        }
    }
    p->puffs = f->puff_count;
    if (p->puffs > 0u) memcpy(sp->puffs.map, f->puffs, (size_t)p->puffs * sizeof *f->puffs);
    memcpy(sp->ubo.map, g, sizeof *g);

    /* the two sky maps on show change places every few seconds */
    {
        VkWriteDescriptorSet wr[2];
        VkDescriptorImageInfo ii[2];
        VkDescriptorBufferInfo bi;
        memset(wr, 0, sizeof wr);
        memset(ii, 0, sizeof ii);
        for (i = 0; i < 2u; i++) {
            ii[i].sampler = o->clamp;
            ii[i].imageView = o->sky[(o->sky_at + i) % OD_SKIES].view;
            ii[i].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        }
        bi.buffer = sp->puffs.buf;
        bi.offset = 0;
        bi.range = VK_WHOLE_SIZE;
        wr[0].sType = wr[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        wr[0].dstSet = sp->global;
        wr[0].dstBinding = 7;
        wr[0].descriptorCount = 2;
        wr[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        wr[0].pImageInfo = ii;
        wr[1].dstSet = sp->over;
        wr[1].dstBinding = 3;
        wr[1].descriptorCount = 1;
        wr[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        wr[1].pBufferInfo = &bi;
        o->r->f.vkUpdateDescriptorSets(o->r->dev, 2, wr, 0, NULL);
    }
    o->stats.width = o->w;
    o->stats.height = o->h;
    o->stats.samples = (uint32_t)o->samples;
    o->stats.instances = o->placed_count + p->moving;
    o->stats.draws = o->draw_count;
    o->stats.cpu_ms = su_rvk_now_ms() - t0;
    return SU_OK;
}

/* ---------- commands ---------- */

typedef struct Rec {
    SuOutdoor *o;
    const VkFns *f;
    VkCommandBuffer cmd;
    OdSpare *sp;
} Rec;

static void barrier(const Rec *r, VkPipelineStageFlags from, VkPipelineStageFlags to) {
    VkMemoryBarrier b;
    memset(&b, 0, sizeof b);
    b.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    r->f->vkCmdPipelineBarrier(r->cmd, from, to, 0, 1, &b, 0, NULL, 0, NULL);
}
#define EVERYTHING VK_PIPELINE_STAGE_ALL_COMMANDS_BIT
#define COMPUTE VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT
#define COPY VK_PIPELINE_STAGE_TRANSFER_BIT

static void stamp(const Rec *r, uint32_t i) {
    if (r->sp->stamps != VK_NULL_HANDLE) {
        r->f->vkCmdWriteTimestamp(r->cmd, i == 0u ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT : VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                                  r->sp->stamps, i);
    }
}

static void use(const Rec *r, uint32_t step, uint32_t set) {
    VkDescriptorSet two[2];
    two[0] = r->sp->global;
    two[1] = r->o->pass_set[set];
    r->f->vkCmdBindPipeline(r->cmd, VK_PIPELINE_BIND_POINT_COMPUTE, r->o->cs[step]);
    r->f->vkCmdBindDescriptorSets(r->cmd, VK_PIPELINE_BIND_POINT_COMPUTE, r->o->compute_layout, 0, 2, two, 0, NULL);
}

static void push(const Rec *r, const void *data, uint32_t size) {
    r->f->vkCmdPushConstants(r->cmd, r->o->compute_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, size, data);
}

static void copy(const Rec *r, const Buffer *to, VkDeviceSize from, VkDeviceSize at, VkDeviceSize size) {
    VkBufferCopy c;
    if (size == 0u) {
        return;
    }
    c.srcOffset = from;
    c.dstOffset = at;
    c.size = size;
    r->f->vkCmdCopyBuffer(r->cmd, r->sp->stage.buf, to->buf, 1, &c);
}

/* Smaller copies of level 0, all in the GENERAL layout. */
static void levels(const Rec *r, const OdImage *const *m, uint32_t count) {
    uint32_t i, k;
    for (i = 1; i < m[0]->levels; i++) {
        barrier(r, i == 1u ? COMPUTE : COPY, COPY);
        for (k = 0; k < count; k++) {
            VkImageBlit b;
            memset(&b, 0, sizeof b);
            b.srcSubresource.aspectMask = b.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            b.srcSubresource.layerCount = b.dstSubresource.layerCount = m[k]->layers;
            b.srcSubresource.mipLevel = i - 1u;
            b.dstSubresource.mipLevel = i;
            b.srcOffsets[1].x = (int32_t)(m[k]->w >> (i - 1u) > 0u ? m[k]->w >> (i - 1u) : 1u);
            b.srcOffsets[1].y = (int32_t)(m[k]->h >> (i - 1u) > 0u ? m[k]->h >> (i - 1u) : 1u);
            b.dstOffsets[1].x = (int32_t)(m[k]->w >> i > 0u ? m[k]->w >> i : 1u);
            b.dstOffsets[1].y = (int32_t)(m[k]->h >> i > 0u ? m[k]->h >> i : 1u);
            b.srcOffsets[1].z = b.dstOffsets[1].z = 1;
            r->f->vkCmdBlitImage(r->cmd, m[k]->img, VK_IMAGE_LAYOUT_GENERAL, m[k]->img, VK_IMAGE_LAYOUT_GENERAL, 1, &b, VK_FILTER_LINEAR);
        }
    }
    barrier(r, COPY, EVERYTHING);
}

static void sky_rows(const Rec *r, uint32_t image, uint32_t first, uint32_t rows) {
    struct {
        uint32_t first, rows;
        float time, steps;
    } pc;
    const OdImage *m = &r->o->sky[image];
    const uint32_t part = 64u; /* a whole map in one go could hold a slow GPU for too long */
    uint32_t end = first + rows < m->h ? first + rows : m->h;
    use(r, OD_CS_SKY, OD_SET_SKY0 + image);
    pc.time = (float)fmod(r->o->sky_time[image], CLOCK);
    pc.steps = r->o->low ? 26.0f : 44.0f;
    for (; first < end; first += part) {
        pc.first = first;
        pc.rows = end - first < part ? end - first : part;
        push(r, &pc, sizeof pc);
        r->f->vkCmdDispatch(r->cmd, (m->w + 7u) / 8u, (pc.rows + 7u) / 8u, 1);
    }
}

static void prepare(const Rec *r) {
    SuOutdoor *o = r->o;
    const OdPlan *p = &o->plan;
    const VkFns *f = r->f;
    uint32_t v, i;
    VkDeviceSize command = sizeof(VkDrawIndexedIndirectCommand);
    barrier(r, EVERYTHING, EVERYTHING); /* the frame before this one shares every buffer and image */
    copy(r, &o->insts, 0, (VkDeviceSize)o->placed_count * sizeof(OdInst), (VkDeviceSize)(p->moving + p->figures) * sizeof(OdInst));
    for (v = 0; v < OD_VIEWS; v++) {
        if ((p->views >> v & 1u) != 0u) {
            VkDeviceSize at = (VkDeviceSize)v * OD_MAX_DRAWS * command;
            copy(r, &o->cmds, o->off_cmds + at, at, o->draw_count * command);
        }
    }
    copy(r, &o->cmds, o->off_cmds + OD_VIEWS * OD_MAX_DRAWS * command, OD_VIEWS * OD_MAX_DRAWS * command, p->fig_cmds * command);
    copy(r, &o->visible, o->off_visible, (VkDeviceSize)o->desc.max_visible * 4u, (VkDeviceSize)p->fig_cmds * 4u);
    copy(r, &o->bones, o->off_bones, 0, (VkDeviceSize)p->bones * 48u);
    copy(r, &o->grass_cmd, o->off_grass, 0, 2u * sizeof(VkDrawIndirectCommand));
    copy(r, &o->waves, o->off_grass + 2u * sizeof(VkDrawIndirectCommand), 0, sizeof o->wave_list);
    barrier(r, COPY, EVERYTHING);
    if (!o->made_static) {
        const OdImage *noise = &o->noise;
        uint32_t block = 0;
        use(r, OD_CS_NOISE, OD_SET_NOISE);
        push(r, &block, sizeof block);
        f->vkCmdDispatch(r->cmd, o->noise.w / 8u, o->noise.h / 8u, 1);
        block = 1;
        push(r, &block, sizeof block);
        f->vkCmdDispatch(r->cmd, o->block.w / 8u, o->block.h / 8u, o->block.d);
        use(r, OD_CS_TRANS, OD_SET_TRANS);
        f->vkCmdDispatch(r->cmd, o->trans.w / 8u, o->trans.h / 8u, 1);
        levels(r, &noise, 1);
        o->made_static = 1;
    }
    if (p->sky_all) {
        const OdImage *all[2];
        uint32_t k;
        all[0] = &o->sky[o->sky_at];
        all[1] = &o->sky[(o->sky_at + 1u) % OD_SKIES];
        /* the clouds are lit by the sky, so the second run sees what the first one made */
        for (k = 0; k < 2u; k++) {
            sky_rows(r, (o->sky_at + k) % OD_SKIES, 0, o->desc.sky_size);
            barrier(r, COMPUTE, COMPUTE);
            levels(r, &all[k], 1);
        }
    } else {
        /* od_prepare has moved on already when the map is complete */
        int done = o->sky_row == 0u;
        uint32_t making = (o->sky_at + (done ? 1u : 2u)) % OD_SKIES;
        const OdImage *m = &o->sky[making];
        sky_rows(r, making, p->sky_first, p->sky_rows);
        if (done) levels(r, &m, 1);
    }
    if (o->has_sea) {
        struct {
            uint32_t size, per_layer;
            float choppy;
        } pc = {OD_WAVE_SIZE, OD_WAVES, 1.0f};
        const OdImage *both[2];
        both[0] = &o->wave_d;
        both[1] = &o->wave_n;
        use(r, OD_CS_WAVES, OD_SET_WAVES);
        push(r, &pc, sizeof pc);
        f->vkCmdDispatch(r->cmd, OD_WAVE_SIZE / 8u, OD_WAVE_SIZE / 8u, OD_WAVE_LAYERS);
        levels(r, both, 2);
    }
    use(r, OD_CS_LIGHT, OD_SET_LIGHT);
    f->vkCmdDispatch(r->cmd, 1, 1, 1);
    if (p->skins > 0u) {
        use(r, OD_CS_SKIN, OD_SET_SKIN);
        for (i = 0; i < p->skins; i++) {
            push(r, &p->skin[i], sizeof p->skin[i]);
            f->vkCmdDispatch(r->cmd, (p->skin[i].count + 63u) / 64u, 1, 1);
        }
    }
    if (o->placed_count + p->moving > 0u && o->draw_count > 0u) {
        struct {
            float plane[5][4];
            uint32_t count, first_cmd, shadow;
            float bias;
        } pc;
        use(r, OD_CS_CULL, OD_SET_CULL);
        for (v = 0; v < OD_VIEWS; v++) {
            if ((p->views >> v & 1u) == 0u) {
                continue;
            }
            memcpy(pc.plane, p->plane[v], sizeof pc.plane);
            pc.count = o->placed_count + p->moving;
            pc.first_cmd = v * OD_MAX_DRAWS;
            pc.shadow = v > 0u;
            pc.bias = o->low ? 0.3f : 0.42f;
            push(r, &pc, sizeof pc);
            f->vkCmdDispatch(r->cmd, (pc.count + 63u) / 64u, 1, 1);
        }
    }
    if (p->grass_squares > 0u) {
        struct {
            float plane[5][4];
            float corner[2];
            float size;
            uint32_t side, cap;
            float reach;
        } pc;
        use(r, OD_CS_GRASS, OD_SET_GRASS);
        memcpy(pc.plane, p->plane[0], sizeof pc.plane);
        pc.size = GRASS_SQUARE;
        pc.side = o->low ? 48u : 72u;
        pc.cap = o->blade_cap;
        pc.reach = p->grass_reach;
        for (i = 0; i < p->grass_squares; i++) {
            memcpy(pc.corner, p->grass_corner[i], sizeof pc.corner);
            push(r, &pc, sizeof pc);
            f->vkCmdDispatch(r->cmd, (pc.side + 7u) / 8u, (pc.side + 7u) / 8u, 1);
        }
    }
    barrier(r, COMPUTE, EVERYTHING);
}

static void begin(const Rec *r, VkRenderPass pass, VkFramebuffer fb, uint32_t w, uint32_t h, uint32_t clears, const VkClearValue *clear) {
    VkRenderPassBeginInfo bi;
    VkViewport vp;
    VkRect2D sc;
    memset(&bi, 0, sizeof bi);
    bi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    bi.renderPass = pass;
    bi.framebuffer = fb;
    bi.renderArea.extent.width = w;
    bi.renderArea.extent.height = h;
    bi.clearValueCount = clears;
    bi.pClearValues = clear;
    r->f->vkCmdBeginRenderPass(r->cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
    memset(&vp, 0, sizeof vp);
    vp.width = (float)w;
    vp.height = (float)h;
    vp.maxDepth = 1.0f;
    memset(&sc, 0, sizeof sc);
    sc.extent.width = w;
    sc.extent.height = h;
    r->f->vkCmdSetViewport(r->cmd, 0, 1, &vp);
    r->f->vkCmdSetScissor(r->cmd, 0, 1, &sc);
}

static void push_draw(const Rec *r, const void *data, uint32_t size) {
    r->f->vkCmdPushConstants(r->cmd, r->o->draw_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, size, data);
}

static void sets(const Rec *r, VkDescriptorSet second) {
    VkDescriptorSet two[2];
    two[0] = r->sp->global;
    two[1] = second;
    r->f->vkCmdBindDescriptorSets(r->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, r->o->draw_layout, 0, second != VK_NULL_HANDLE ? 2u : 1u, two,
                                  0, NULL);
}

/* Everything the culling step chose for a view, and the characters. */
static void draw_models(const Rec *r, uint32_t v, uint32_t first_pipe, uint32_t from, uint32_t to) {
    const SuOutdoor *o = r->o;
    const VkDeviceSize command = sizeof(VkDrawIndexedIndirectCommand);
    const VkDeviceSize zero = 0;
    uint32_t c;
    r->f->vkCmdBindVertexBuffers(r->cmd, 0, 1, &o->vb.buf, &zero);
    r->f->vkCmdBindIndexBuffer(r->cmd, o->ib.buf, 0, VK_INDEX_TYPE_UINT32);
    for (c = from; c < to; c++) {
        uint32_t n = o->class_first[c + 1u] - o->class_first[c];
        if (o->placed_count + o->plan.moving == 0u) n = 0;
        if (n + o->plan.fig[v][c].count == 0u) {
            continue;
        }
        r->f->vkCmdBindPipeline(r->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, o->pipe[first_pipe + c]);
        if (n > 0u) {
            r->f->vkCmdDrawIndexedIndirect(r->cmd, o->cmds.buf, ((VkDeviceSize)v * OD_MAX_DRAWS + o->class_first[c]) * command, n,
                                           (uint32_t)command);
        }
        if (o->plan.fig[v][c].count > 0u) {
            r->f->vkCmdDrawIndexedIndirect(r->cmd, o->cmds.buf,
                                           ((VkDeviceSize)OD_VIEWS * OD_MAX_DRAWS + o->plan.fig[v][c].first) * command,
                                           o->plan.fig[v][c].count, (uint32_t)command);
        }
    }
}

static void draw_ground(const Rec *r, uint32_t v, uint32_t pipe) {
    const SuOutdoor *o = r->o;
    const VkDeviceSize zero = 0;
    if (o->plan.ground[v].count == 0u) {
        return;
    }
    r->f->vkCmdBindPipeline(r->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, o->pipe[pipe]);
    r->f->vkCmdBindVertexBuffers(r->cmd, 0, 1, &r->sp->ground_nodes.buf, &zero);
    r->f->vkCmdBindIndexBuffer(r->cmd, o->grid_ib.buf, 0, VK_INDEX_TYPE_UINT16);
    r->f->vkCmdDrawIndexed(r->cmd, o->sea_first, o->plan.ground[v].count, 0, 0, o->plan.ground[v].first);
}

void od_record(SuOutdoor *o, uint32_t slot, VkCommandBuffer cmd) {
    const OdPlan *p = &o->plan;
    const VkDeviceSize zero = 0;
    double t0 = su_rvk_now_ms();
    VkClearValue clear[4];
    Rec rec;
    const Rec *r = &rec;
    uint32_t c, i;
    rec.o = o;
    rec.f = &o->r->f;
    rec.cmd = cmd;
    rec.sp = &o->spare[slot];
    if (rec.sp->stamps != VK_NULL_HANDLE) {
        r->f->vkCmdResetQueryPool(cmd, rec.sp->stamps, 0, OD_STAMPS);
    }
    stamp(r, 0);
    prepare(r);
    stamp(r, 1);

    /* shadow maps that are due */
    memset(clear, 0, sizeof clear);
    clear[0].depthStencil.depth = 1.0f;
    for (c = 0; c < o->cascades; c++) {
        if ((p->views >> (1u + c) & 1u) == 0u) {
            continue;
        }
        begin(r, o->shadow_pass, o->shadow_fb[c], o->shadow_size, o->shadow_size, 1, clear);
        sets(r, VK_NULL_HANDLE);
        push_draw(r, &c, sizeof c);
        draw_models(r, 1u + c, OD_PIPE_SHADOW, 0, OD_CLASSES);
        draw_ground(r, 1u + c, OD_PIPE_SHADOW_GROUND);
        r->f->vkCmdEndRenderPass(cmd);
    }
    stamp(r, 2);

    /* everything solid, then the sky where nothing is */
    memset(clear, 0, sizeof clear);
    begin(r, o->solid_pass, o->fb_solid, o->w, o->h, 2, clear);
    sets(r, VK_NULL_HANDLE);
    draw_models(r, 0, OD_PIPE_CUTOUT_DEPTH - 2u, 2, 3); /* the leaves' outlines first: they hide most of the rest */
    draw_models(r, 0, OD_PIPE_MESH, 0, OD_CLASSES);
    draw_ground(r, 0, OD_PIPE_GROUND);
    if (p->grass_squares > 0u) {
        uint32_t pc[2];
        r->f->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, o->pipe[OD_PIPE_GRASS]);
        for (i = 0; i < 2u; i++) {
            pc[0] = i * o->blade_cap;
            pc[1] = i == 0u ? (o->low ? 3u : 4u) : 2u;
            push_draw(r, pc, sizeof pc);
            r->f->vkCmdDrawIndirect(cmd, o->grass_cmd.buf, i * sizeof(VkDrawIndirectCommand), 1, sizeof(VkDrawIndirectCommand));
        }
    }
    r->f->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, o->pipe[OD_PIPE_SKY]);
    r->f->vkCmdDraw(cmd, 3, 1, 0, 0);
    r->f->vkCmdEndRenderPass(cmd);
    stamp(r, 3);

    if (!o->low) {
        use(r, OD_CS_AO, OD_SET_AO);
        r->f->vkCmdDispatch(cmd, (o->ao.w + 7u) / 8u, (o->ao.h + 7u) / 8u, 1);
        barrier(r, COMPUTE, EVERYTHING);
    }
    stamp(r, 4);

    /* the sea and the effects see what lies behind them */
    begin(r, o->over_pass, o->fb_over, o->w, o->h, 0, NULL);
    sets(r, r->sp->over);
    r->f->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, o->pipe[OD_PIPE_UNDER]);
    r->f->vkCmdDraw(cmd, 3, 1, 0, 0);
    if (p->sea_nodes > 0u) {
        r->f->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, o->pipe[OD_PIPE_SEA]);
        r->f->vkCmdBindVertexBuffers(cmd, 0, 1, &r->sp->sea_nodes.buf, &zero);
        r->f->vkCmdBindIndexBuffer(cmd, o->grid_ib.buf, 0, VK_INDEX_TYPE_UINT16);
        r->f->vkCmdDrawIndexed(cmd, o->sea_indices, p->sea_nodes, o->sea_first, 0, 0);
    }
    if (p->puffs > 0u) {
        r->f->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, o->pipe[OD_PIPE_FX]);
        r->f->vkCmdDraw(cmd, 4, p->puffs, 0, 0);
    }
    r->f->vkCmdEndRenderPass(cmd);
    stamp(r, 5);

    /* glow and exposure */
    for (i = 0; i < OD_BLOOM * 2u - 1u; i++) {
        int down = i < OD_BLOOM;
        uint32_t l = down ? i : OD_BLOOM * 2u - 2u - i;
        uint32_t mode = down ? (i == 0u ? 0u : 1u) : 2u;
        use(r, OD_CS_BLOOM, down ? OD_SET_BLOOM_DOWN + l : OD_SET_BLOOM_UP + l);
        push(r, &mode, sizeof mode);
        r->f->vkCmdDispatch(cmd, (o->bloom[l].w + 7u) / 8u, (o->bloom[l].h + 7u) / 8u, 1);
        barrier(r, COMPUTE, COMPUTE);
        if (i == OD_BLOOM - 1u) {
            struct {
                float dt, key;
                uint32_t reset;
            } pc;
            pc.dt = p->dt;
            pc.key = 0.30f;
            pc.reset = p->reset ? 1u : 0u;
            use(r, OD_CS_EXPOSE, OD_SET_EXPOSE);
            push(r, &pc, sizeof pc);
            r->f->vkCmdDispatch(cmd, 1, 1, 1);
            barrier(r, COMPUTE, COMPUTE);
        }
    }
    barrier(r, COMPUTE, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    stamp(r, 6);
    o->frames++;
    o->stats.cpu_ms += su_rvk_now_ms() - t0;
}

void od_finish(SuOutdoor *o, uint32_t slot, VkCommandBuffer cmd) {
    Rec rec;
    float pc[4];
    rec.o = o;
    rec.f = &o->r->f;
    rec.cmd = cmd;
    rec.sp = &o->spare[slot];
    pc[0] = 0.045f;
    pc[1] = o->desc.render_scale < 1.0f ? 0.7f : 0.25f;
    pc[2] = 0.16f;
    pc[3] = o->desc.render_scale < 1.0f ? 1.0f : 0.0f;
    rec.f->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, o->pipe[OD_PIPE_FINAL]);
    sets(&rec, o->final_set);
    push_draw(&rec, pc, sizeof pc);
}

void od_end(SuOutdoor *o, uint32_t slot, VkCommandBuffer cmd) {
    Rec rec;
    rec.o = o;
    rec.f = &o->r->f;
    rec.cmd = cmd;
    rec.sp = &o->spare[slot];
    stamp(&rec, 7);
    rec.sp->stamped = 1;
}
