/* Character animation (sutekh/anim.h). */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#include <math.h>
#include <string.h>

#include "sutekh/anim.h"

static float clamp01(float x) {
    return x > 0.0f ? (x < 1.0f ? x : 1.0f) : 0.0f; /* NaN: 0 */
}

static float mix(float a, float b, float t) {
    return a + (b - a) * t;
}

static SuQuatf quat(const float *q) {
    SuQuatf r;
    r.x = q[0];
    r.y = q[1];
    r.z = q[2];
    r.w = q[3];
    return r;
}

static void put_quat(float *o, SuQuatf q) {
    o[0] = q.x;
    o[1] = q.y;
    o[2] = q.z;
    o[3] = q.w;
}

static SuMat4f pose_matrix(const SuAssetJointPose *p) {
    SuMat4f m = su_mat4f_from_quat(quat(p->rotation));
    int c, k;
    for (c = 0; c < 3; c++) {
        for (k = 0; k < 3; k++) {
            m.m[c * 4 + k] *= p->scale[c];
        }
        m.m[12 + c] = p->translation[c];
    }
    return m;
}

/* ---------- rigs ---------- */

uint32_t su_anim_rig_init(SuAnimRig *rig, const SuAssetSkeletonView *skeleton) {
    SuMat4f frame = su_mat4f_identity();
    uint32_t j;
    float det;
    int c, k;
    if (rig == NULL || skeleton == NULL || skeleton->header == NULL || skeleton->joints == NULL) {
        return SU_E_INVALID_ARGUMENT;
    }
    memset(rig, 0, sizeof *rig);
    rig->skeleton = *skeleton;
    for (j = skeleton->joints[skeleton->header->root].parent; j != SU_ASSET_NO_JOINT; j = skeleton->joints[j].parent) {
        frame = su_mat4f_mul(pose_matrix(&skeleton->joints[j].rest), frame);
    }
    for (c = 0; c < 3; c++) {
        for (k = 0; k < 3; k++) {
            rig->root_frame[c * 3 + k] = frame.m[c * 4 + k];
        }
    }
    {
        const float *m = rig->root_frame;
        float *o = rig->root_inverse;
        det = m[0] * (m[4] * m[8] - m[7] * m[5]) - m[3] * (m[1] * m[8] - m[7] * m[2]) + m[6] * (m[1] * m[5] - m[4] * m[2]);
        if (fabsf(det) > 1e-20f) { /* else zero: nothing is taken out of a flattened figure */
            o[0] = (m[4] * m[8] - m[7] * m[5]) / det;
            o[1] = (m[7] * m[2] - m[1] * m[8]) / det;
            o[2] = (m[1] * m[5] - m[4] * m[2]) / det;
            o[3] = (m[6] * m[5] - m[3] * m[8]) / det;
            o[4] = (m[0] * m[8] - m[6] * m[2]) / det;
            o[5] = (m[3] * m[2] - m[0] * m[5]) / det;
            o[6] = (m[3] * m[7] - m[6] * m[4]) / det;
            o[7] = (m[6] * m[1] - m[0] * m[7]) / det;
            o[8] = (m[0] * m[4] - m[3] * m[1]) / det;
        }
    }
    return SU_OK;
}

uint32_t su_anim_joint(const SuAnimRig *rig, const char *name) {
    uint32_t j, hash;
    if (rig == NULL || name == NULL || name[0] == '\0') {
        return SU_ASSET_NO_JOINT;
    }
    hash = (uint32_t)su_asset_id(name);
    for (j = 0; j < rig->skeleton.header->joint_count; j++) {
        if (rig->skeleton.joints[j].name_hash == hash) {
            return j;
        }
    }
    return SU_ASSET_NO_JOINT;
}

void su_anim_rest(const SuAnimRig *rig, SuAssetJointPose *pose) {
    uint32_t j;
    for (j = 0; j < rig->skeleton.header->joint_count; j++) {
        pose[j] = rig->skeleton.joints[j].rest;
    }
}

int su_anim_fits(const SuAnimRig *rig, const SuAssetClipView *clip) {
    return rig != NULL && clip != NULL && clip->header != NULL && clip->header->skeleton == rig->skeleton.id &&
           clip->header->joint_count == rig->skeleton.header->joint_count;
}

/* ---------- clips ---------- */

/* Time brought into the clip. */
static float wrap(float seconds, float duration, int loop) {
    if (!(duration > 0.0f)) {
        return 0.0f;
    }
    if (loop) {
        seconds -= duration * floorf(seconds / duration);
    }
    return seconds > 0.0f ? (seconds < duration ? seconds : duration) : 0.0f;
}

/* The keys around a time and how far it is from the first to the second. */
static float key_at(const SuAssetClipHeader *h, float seconds, uint32_t *first) {
    const float at = h->frame_count > 1u ? seconds / h->duration * (float)(h->frame_count - 1u) : 0.0f;
    *first = at > 0.0f ? (uint32_t)at : 0u;
    if (*first + 1u >= h->frame_count) {
        *first = h->frame_count > 1u ? h->frame_count - 2u : 0u;
    }
    return clamp01(at - (float)*first);
}

static void lerp3(const float *keys, uint32_t base, int animated, uint32_t first, float u, float *out) {
    const float *a = keys + (size_t)(base + (animated ? first : 0u)) * 3u;
    int k;
    for (k = 0; k < 3; k++) {
        out[k] = animated ? mix(a[k], a[3 + k], u) : a[k];
    }
}

/* The way on the ground from where the root stands in the clip's first key, in model space. */
static SuVec3f ground(const SuAnimRig *rig, const SuAssetClipView *clip, float seconds) {
    const uint32_t root = rig->skeleton.header->root;
    const SuAssetClipTrack *t = &clip->tracks[root];
    const float *start = clip->translations + (size_t)t->translation * 3u, *f = rig->root_frame;
    SuVec3f d = {0.0f, 0.0f, 0.0f};
    float at[3];
    uint32_t first;
    float u;
    if ((t->animated & SU_ASSET_CLIP_MOVES) != 0u) {
        u = key_at(clip->header, seconds, &first);
        lerp3(clip->translations, t->translation, 1, first, u, at);
        d.x = f[0] * (at[0] - start[0]) + f[3] * (at[1] - start[1]) + f[6] * (at[2] - start[2]);
        d.z = f[2] * (at[0] - start[0]) + f[5] * (at[1] - start[1]) + f[8] * (at[2] - start[2]);
    }
    return d;
}

void su_anim_sample(const SuAnimRig *rig, const SuAssetClipView *clip, float seconds, uint32_t flags, SuAssetJointPose *pose) {
    const SuAssetClipHeader *h = clip->header;
    const float at = wrap(seconds, h->duration, (flags & SU_ANIM_LOOP) != 0u);
    uint32_t first, j;
    const float u = key_at(h, at, &first);
    for (j = 0; j < h->joint_count; j++) {
        const SuAssetClipTrack *t = &clip->tracks[j];
        const int turns = (t->animated & SU_ASSET_CLIP_ROTATES) != 0u;
        const int16_t *q = clip->rotations + (size_t)(t->rotation + (turns ? first : 0u)) * 4u;
        SuQuatf a, b;
        a.x = q[0];
        a.y = q[1];
        a.z = q[2];
        a.w = q[3];
        b = a;
        if (turns) {
            b.x = q[4];
            b.y = q[5];
            b.z = q[6];
            b.w = q[7];
        }
        put_quat(pose[j].rotation, su_quatf_nlerp(a, b, u)); /* also makes it a unit again */
        lerp3(clip->translations, t->translation, (t->animated & SU_ASSET_CLIP_MOVES) != 0u, first, u, pose[j].translation);
        lerp3(clip->scales, t->scale, (t->animated & SU_ASSET_CLIP_SCALES) != 0u, first, u, pose[j].scale);
    }
    if ((flags & SU_ANIM_IN_PLACE) != 0u) {
        const SuVec3f d = ground(rig, clip, at);
        float *t = pose[rig->skeleton.header->root].translation;
        int k;
        for (k = 0; k < 3; k++) {
            t[k] -= rig->root_inverse[k] * d.x + rig->root_inverse[6 + k] * d.z;
        }
    }
}

/* Cuts the way from one time to another into stretches inside the clip: call until it returns 0. *at is where the next one
 * starts (in the end, where the way ends), *left how far there is to go. */
static int stretch(float duration, int loop, float *at, float *left, float *a, float *b) {
    if (!(duration > 0.0f) || *left == 0.0f || !isfinite(*left)) {
        return 0;
    }
    *a = *at;
    *b = *a + *left;
    if (*b > 0.0f && *b < duration) {
        *left = 0.0f;
        *at = *b;
        return 1;
    }
    *b = *left > 0.0f ? duration : 0.0f;
    *left = loop ? *left - (*b - *a) : 0.0f;
    *at = loop ? duration - *b : *b;
    return 1;
}

#define MAX_ROUNDS 1000 /* of a clip in one step; more would be a mistake in the caller's time */

SuVec3f su_anim_travel(const SuAnimRig *rig, const SuAssetClipView *clip, float from, float to, uint32_t flags) {
    const float duration = clip->header->duration;
    const int loop = (flags & SU_ANIM_LOOP) != 0u;
    SuVec3f sum = {0.0f, 0.0f, 0.0f};
    float at = wrap(from, duration, loop), left = to - from, a, b;
    int round;
    for (round = 0; round < MAX_ROUNDS && stretch(duration, loop, &at, &left, &a, &b); round++) {
        const SuVec3f start = ground(rig, clip, a), end = ground(rig, clip, b);
        sum.x += end.x - start.x;
        sum.z += end.z - start.z;
    }
    return sum;
}

uint32_t su_anim_events(const SuAssetClipView *clip, float from, float to, uint32_t flags, uint32_t *names, uint32_t cap) {
    const float duration = clip->header->duration;
    const int loop = (flags & SU_ANIM_LOOP) != 0u;
    float at = wrap(from, duration, loop), left = to - from, a, b;
    const uint32_t count = clip->header->event_count;
    uint32_t n = 0, i;
    int round;
    for (round = 0; count > 0u && n < cap && round < MAX_ROUNDS && stretch(duration, loop, &at, &left, &a, &b); round++) {
        for (i = 0; i < count && n < cap && a != b; i++) {
            const SuAssetClipEvent *e = &clip->events[a < b ? i : count - 1u - i];
            const int passed = a < b ? e->seconds >= a && (e->seconds < b || b == duration)
                                     : e->seconds <= a && (e->seconds > b || b == 0.0f);
            if (passed) {
                names[n++] = e->name_hash;
            }
        }
    }
    return n;
}

static float moved_on(const SuAnimPlay *p, float to) {
    const float duration = p->clip.header->duration;
    float at = p->seconds, left = to - at, a, b;
    int round;
    for (round = 0; round < MAX_ROUNDS && stretch(duration, (p->flags & SU_ANIM_LOOP) != 0u, &at, &left, &a, &b); round++) {
    }
    return at;
}

/* ---------- poses ---------- */

void su_anim_blend(uint32_t joints, const SuAssetJointPose *a, const SuAssetJointPose *b, float weight, const float *mask,
                   SuAssetJointPose *out) {
    uint32_t j;
    int k;
    for (j = 0; j < joints; j++) {
        const float w = clamp01(mask != NULL ? weight * mask[j] : weight);
        const SuQuatf q = su_quatf_nlerp(quat(a[j].rotation), quat(b[j].rotation), w);
        for (k = 0; k < 3; k++) {
            out[j].translation[k] = mix(a[j].translation[k], b[j].translation[k], w);
            out[j].scale[k] = mix(a[j].scale[k], b[j].scale[k], w);
        }
        put_quat(out[j].rotation, q);
    }
}

void su_anim_add(uint32_t joints, const SuAssetJointPose *base, const SuAssetJointPose *from, const SuAssetJointPose *to,
                 float weight, const float *mask, SuAssetJointPose *out) {
    const SuQuatf none = {0.0f, 0.0f, 0.0f, 1.0f};
    uint32_t j;
    int k;
    for (j = 0; j < joints; j++) {
        const float w = clamp01(mask != NULL ? weight * mask[j] : weight);
        SuQuatf back = quat(from[j].rotation);
        back.x = -back.x;
        back.y = -back.y;
        back.z = -back.z;
        put_quat(out[j].rotation, su_quatf_mul(quat(base[j].rotation),
                                               su_quatf_nlerp(none, su_quatf_mul(back, quat(to[j].rotation)), w)));
        for (k = 0; k < 3; k++) {
            const float ratio = from[j].scale[k] != 0.0f ? to[j].scale[k] / from[j].scale[k] : 1.0f;
            out[j].translation[k] = base[j].translation[k] + (to[j].translation[k] - from[j].translation[k]) * w;
            out[j].scale[k] = base[j].scale[k] * mix(1.0f, ratio, w);
        }
    }
}

void su_anim_mask(const SuAnimRig *rig, uint32_t joint, float *mask) {
    uint32_t j;
    for (j = 0; j < rig->skeleton.header->joint_count; j++) { /* parents come first */
        const uint32_t up = rig->skeleton.joints[j].parent;
        mask[j] = j == joint || (up != SU_ASSET_NO_JOINT && mask[up] > 0.0f) ? 1.0f : 0.0f;
    }
}

void su_anim_model(const SuAnimRig *rig, const SuAssetJointPose *pose, SuMat4f *model) {
    uint32_t j;
    for (j = 0; j < rig->skeleton.header->joint_count; j++) {
        const uint32_t up = rig->skeleton.joints[j].parent;
        const SuMat4f own = pose_matrix(&pose[j]);
        model[j] = up == SU_ASSET_NO_JOINT ? own : su_mat4f_mul(model[up], own);
    }
}

uint32_t su_anim_palette(const SuAnimRig *rig, const SuMat4f *model, SuMat4f *palette) {
    uint32_t b;
    for (b = 0; b < rig->skeleton.header->bind_count; b++) {
        SuMat4f inverse;
        memcpy(inverse.m, rig->skeleton.binds[b].inverse, sizeof inverse.m);
        palette[b] = su_mat4f_mul(model[rig->skeleton.binds[b].joint], inverse);
    }
    return b;
}

void su_anim_place(const SuMat4f *joint, SuVec3f *pos, SuQuatf *rot, float *scale) {
    const float *m = joint->m;
    const float det = m[0] * (m[5] * m[10] - m[9] * m[6]) - m[4] * (m[1] * m[10] - m[9] * m[2]) + m[8] * (m[1] * m[6] - m[5] * m[2]);
    float r[3][3], q[4], sum = 0.0f, trace;
    int c, k;
    for (c = 0; c < 3; c++) {
        const float l = sqrtf(m[c * 4] * m[c * 4] + m[c * 4 + 1] * m[c * 4 + 1] + m[c * 4 + 2] * m[c * 4 + 2]);
        const float s = c == 0 && det < 0.0f ? -l : l;
        sum += l;
        for (k = 0; k < 3; k++) {
            r[c][k] = l > 0.0f ? m[c * 4 + k] / s : (c == k ? 1.0f : 0.0f);
        }
    }
    trace = r[0][0] + r[1][1] + r[2][2];
    if (trace > 0.0f) {
        q[0] = r[1][2] - r[2][1];
        q[1] = r[2][0] - r[0][2];
        q[2] = r[0][1] - r[1][0];
        q[3] = 1.0f + trace;
    } else { /* the largest component first, so that no small number is divided by */
        const int a = r[0][0] >= r[1][1] && r[0][0] >= r[2][2] ? 0 : r[1][1] >= r[2][2] ? 1 : 2;
        const int b = (a + 1) % 3, d = (a + 2) % 3;
        q[a] = 1.0f + r[a][a] - r[b][b] - r[d][d];
        q[b] = r[a][b] + r[b][a];
        q[d] = r[a][d] + r[d][a];
        q[3] = r[b][d] - r[d][b];
    }
    if (pos != NULL) {
        pos->x = m[12];
        pos->y = m[13];
        pos->z = m[14];
    }
    if (rot != NULL) {
        *rot = su_quatf_nlerp(quat(q), quat(q), 0.0f);
    }
    if (scale != NULL) {
        *scale = sum / 3.0f;
    }
}

/* ---------- player ---------- */

static float ease(float t) {
    return t * t * (3.0f - 2.0f * t);
}

/* A fade's next step: at once when it takes no time. */
static float step_of(float dt, float fade) {
    return fade > 0.0f ? dt / fade : 1.0f;
}

static int ended(const SuAnimPlay *a) {
    return (a->flags & SU_ANIM_LOOP) == 0u && (a->speed < 0.0f ? a->seconds <= 0.0f : a->seconds >= a->clip.header->duration);
}

void su_anim_player_init(SuAnimPlayer *p, const SuAnimRig *rig) {
    uint32_t i;
    memset(p, 0, sizeof *p);
    p->rig = rig;
    for (i = 0; i < SU_ANIM_LAYERS; i++) {
        p->layer[i].weight = 1.0f;
    }
}

uint32_t su_anim_layer(SuAnimPlayer *p, uint32_t layer, float weight, const float *mask, int additive) {
    if (p == NULL || layer >= SU_ANIM_LAYERS || !(weight >= 0.0f && weight <= 1.0f)) {
        return SU_E_INVALID_ARGUMENT;
    }
    p->layer[layer].weight = weight;
    p->layer[layer].mask = mask;
    p->layer[layer].additive = additive;
    return SU_OK;
}

uint32_t su_anim_play(SuAnimPlayer *p, uint32_t layer, const SuAssetClipView *clip, float fade_s, float speed, uint32_t flags) {
    SuAnimLayer *l;
    SuAnimPlay *a;
    if (p == NULL || layer >= SU_ANIM_LAYERS || !su_anim_fits(p->rig, clip) || !(fade_s >= 0.0f) || !isfinite(speed) ||
        (flags & ~(SU_ANIM_LOOP | SU_ANIM_IN_PLACE | SU_ANIM_RESTART | SU_ANIM_HOLD)) != 0u) {
        return SU_E_INVALID_ARGUMENT;
    }
    l = &p->layer[layer];
    a = l->count > 0u ? &l->play[l->count - 1u] : NULL;
    if (a != NULL && a->clip.header == clip->header && (flags & SU_ANIM_RESTART) == 0u && !ended(a)) {
        a->flags = flags;
        a->speed = speed;
        l->leaving = 0;
        return SU_OK;
    }
    if (l->count == 0u) {
        l->presence = layer == 0u ? 1.0f : 0.0f; /* the first clip of a body does not grow out of the rest pose */
        l->fade = fade_s;
    } else if (l->leaving) {
        l->fade = fade_s;
    }
    l->leaving = 0;
    if (l->count == SU_ANIM_FADES) {
        memmove(l->play, l->play + 1, (SU_ANIM_FADES - 1u) * sizeof l->play[0]);
        l->play[0].weight = 1.0f;
        l->count--;
    }
    a = &l->play[l->count];
    a->clip = *clip;
    a->flags = flags & ~SU_ANIM_RESTART;
    a->speed = speed;
    a->seconds = speed < 0.0f ? clip->header->duration : 0.0f;
    a->fade = fade_s;
    a->weight = l->count == 0u ? 1.0f : 0.0f;
    l->count++;
    return SU_OK;
}

void su_anim_stop(SuAnimPlayer *p, uint32_t layer, float fade_s) {
    if (p != NULL && layer < SU_ANIM_LAYERS && p->layer[layer].count > 0u) {
        p->layer[layer].leaving = 1;
        p->layer[layer].fade = fade_s;
    }
}

int su_anim_done(const SuAnimPlayer *p, uint32_t layer) {
    return p == NULL || layer >= SU_ANIM_LAYERS || p->layer[layer].count == 0u ||
           ended(&p->layer[layer].play[p->layer[layer].count - 1u]);
}

void su_anim_update(SuAnimPlayer *p, float dt_s) {
    const float dt = dt_s > 0.0f && isfinite(dt_s) ? dt_s : 0.0f;
    uint32_t i, k;
    p->event_count = 0;
    memset(&p->travel, 0, sizeof p->travel);
    for (i = 0; i < SU_ANIM_LAYERS; i++) {
        SuAnimLayer *l = &p->layer[i];
        float share = l->weight * ease(l->presence); /* what the newer clips leave */
        if (l->count == 0u) {
            continue;
        }
        for (k = l->count; k-- > 0u;) {
            SuAnimPlay *a = &l->play[k];
            const float to = a->seconds + dt * a->speed;
            a->weight = k == 0u ? 1.0f : clamp01(a->weight + step_of(dt, a->fade));
            if (k + 1u == l->count) {
                uint32_t names[SU_ANIM_EVENTS], n, e;
                n = su_anim_events(&a->clip, a->seconds, to, a->flags, names, SU_ANIM_EVENTS - p->event_count);
                for (e = 0; e < n; e++) {
                    p->event[p->event_count].name_hash = names[e];
                    p->event[p->event_count++].layer = i;
                }
            }
            if (i == 0u && (a->flags & SU_ANIM_IN_PLACE) != 0u) {
                const SuVec3f d = su_anim_travel(p->rig, &a->clip, a->seconds, to, a->flags);
                p->travel.x += d.x * share * ease(a->weight);
                p->travel.z += d.z * share * ease(a->weight);
            }
            share *= 1.0f - ease(a->weight);
            a->seconds = moved_on(a, to);
            if (a->weight >= 1.0f && k > 0u) { /* nothing below shows any more */
                memmove(l->play, a, (l->count - k) * sizeof *a);
                l->count -= k;
                break;
            }
        }
        {
            const SuAnimPlay *a = &l->play[l->count - 1u];
            const float pace = fabsf(a->speed), whole = a->clip.header->duration;
            const float fade = fminf(a->fade, 0.5f * whole / pace); /* a short clip still gets to be seen */
            if (i > 0u && !l->leaving && (a->flags & (SU_ANIM_LOOP | SU_ANIM_HOLD)) == 0u && pace > 0.0f &&
                (a->speed < 0.0f ? a->seconds : whole - a->seconds) <= fade * pace) {
                l->leaving = 1;
                l->fade = fade;
            }
        }
        l->presence = clamp01(l->leaving ? l->presence - step_of(dt, l->fade) : l->presence + step_of(dt, l->fade));
        if (l->leaving && l->presence <= 0.0f) {
            l->count = 0;
            l->leaving = 0;
        }
    }
}

void su_anim_player_pose(const SuAnimPlayer *p, SuAssetJointPose *pose) {
    const uint32_t n = p->rig->skeleton.header->joint_count;
    SuAssetJointPose sum[SU_ASSET_MAX_JOINTS], one[SU_ASSET_MAX_JOINTS];
    uint32_t i, k;
    su_anim_rest(p->rig, pose);
    for (i = 0; i < SU_ANIM_LAYERS; i++) {
        const SuAnimLayer *l = &p->layer[i];
        const float weight = l->weight * ease(l->presence);
        float share = weight;
        if (l->count == 0u || !(weight > 0.0f)) {
            continue;
        }
        if (l->additive) {
            for (k = l->count; k-- > 0u;) {
                const SuAnimPlay *a = &l->play[k];
                su_anim_sample(p->rig, &a->clip, 0.0f, 0, sum);
                su_anim_sample(p->rig, &a->clip, a->seconds, a->flags & ~SU_ANIM_LOOP, one);
                su_anim_add(n, pose, sum, one, share * ease(a->weight), l->mask, pose);
                share *= 1.0f - ease(a->weight);
            }
            continue;
        }
        for (k = 0; k < l->count; k++) {
            const SuAnimPlay *a = &l->play[k];
            su_anim_sample(p->rig, &a->clip, a->seconds, a->flags & ~SU_ANIM_LOOP, k == 0u ? sum : one);
            if (k > 0u) {
                su_anim_blend(n, sum, one, ease(a->weight), NULL, sum);
            }
        }
        su_anim_blend(n, pose, sum, weight, l->mask, pose);
    }
}

uint32_t su_anim_player_palette(const SuAnimPlayer *p, SuMat4f *model, SuMat4f *palette) {
    SuAssetJointPose pose[SU_ASSET_MAX_JOINTS];
    SuMat4f own[SU_ASSET_MAX_JOINTS];
    su_anim_player_pose(p, pose);
    su_anim_model(p->rig, pose, model != NULL ? model : own);
    return su_anim_palette(p->rig, model != NULL ? model : own, palette);
}
