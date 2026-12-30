/* Animation (sutekh/anim.h, and skeletons and clips in packs): what the writer and the reader refuse, sampling against the
 * exact motion, loops, events and travel over loop boundaries, blending, additive and masked layers, matrices, and the
 * player. The skeleton is made here: a figure whose joints lie under a turned and scaled node, as exporters write them. */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ir/su_sha256.h"
#include "sutekh/anim.h"

static long g_checks = 0;
static long g_fail = 0;

#define CHECK(cond)                                                                  \
    do {                                                                             \
        g_checks++;                                                                  \
        if (!(cond)) {                                                               \
            g_fail++;                                                                \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                            \
    } while (0)

#define NEAR(a, b, eps) CHECK(fabs((double)(a) - (double)(b)) <= (eps))

#define PI 3.14159265358979f
enum { ARMATURE, HIPS, SPINE, ARM, LEG, JOINTS };
#define FRAMES 31u

static SuAssetJoint g_joint[JOINTS];
static SuAssetBind g_bind[2];
static SuAssetJointPose g_frame[FRAMES * JOINTS];

static uint32_t name(const char *s) {
    return (uint32_t)su_asset_id(s);
}

static void turn(float *q, float x, float y, float z, float angle) {
    q[0] = x * sinf(angle / 2.0f);
    q[1] = y * sinf(angle / 2.0f);
    q[2] = z * sinf(angle / 2.0f);
    q[3] = cosf(angle / 2.0f);
}

/* z-up centimetres under an armature that turns them to y-up metres */
static void make_skeleton(void) {
    static const char *names[JOINTS] = {"Armature", "Hips", "Spine", "Arm", "Leg"};
    static const uint32_t parents[JOINTS] = {SU_ASSET_NO_JOINT, ARMATURE, HIPS, SPINE, HIPS};
    static const float at[JOINTS][3] = {{0, 0, 0}, {0, 0, 100}, {0, 0, 20}, {30, 0, 25}, {0, 0, -10}};
    int j, k;
    memset(g_joint, 0, sizeof g_joint);
    memset(g_bind, 0, sizeof g_bind);
    for (j = 0; j < JOINTS; j++) {
        g_joint[j].parent = parents[j];
        g_joint[j].name_hash = name(names[j]);
        memcpy(g_joint[j].rest.translation, at[j], sizeof at[j]);
        g_joint[j].rest.rotation[3] = 1.0f;
        for (k = 0; k < 3; k++) {
            g_joint[j].rest.scale[k] = j == ARMATURE ? 0.01f : 1.0f;
        }
    }
    turn(g_joint[ARMATURE].rest.rotation, 1, 0, 0, -PI / 2.0f);
    /* binds that make the palette the change since the rest pose: hips and arm */
    g_bind[0].joint = HIPS;
    g_bind[1].joint = ARM;
}

/* Where a z-up centimetre point of the armature is in the model. */
static SuVec3f model_point(float x, float y, float z) {
    SuVec3f p;
    p.x = x * 0.01f;
    p.y = z * 0.01f;
    p.z = -y * 0.01f;
    return p;
}

/* One second: the hips go 1.2 m along the armature's -y (the model's +z) and bob, the arm turns by 90 degrees and back. */
static void make_walk(SuAssetClipDesc *d, const SuAssetClipEvent *events, uint32_t count) {
    uint32_t f, j;
    for (f = 0; f < FRAMES; f++) {
        const float t = (float)f / (float)(FRAMES - 1u);
        for (j = 0; j < JOINTS; j++) {
            g_frame[f * JOINTS + j] = g_joint[j].rest;
        }
        g_frame[f * JOINTS + HIPS].translation[1] = -120.0f * t;
        g_frame[f * JOINTS + HIPS].translation[2] = 100.0f + 5.0f * sinf(2.0f * PI * t);
        turn(g_frame[f * JOINTS + ARM].rotation, 0, 1, 0, PI / 2.0f * sinf(PI * t));
        if (f % 2u == 1u) { /* the same turn, written the other way round */
            for (j = 0; j < 4u; j++) {
                g_frame[f * JOINTS + ARM].rotation[j] *= -1.0f;
            }
        }
    }
    memset(d, 0, sizeof *d);
    d->skeleton = su_asset_id("t/skeleton");
    d->name = "walk";
    d->duration = 1.0f;
    d->joint_count = JOINTS;
    d->frame_count = FRAMES;
    d->frames = g_frame;
    d->events = events;
    d->event_count = count;
}

static void rehash(uint8_t *b, size_t len) { /* the content hash; entry hashes are only read when asked for */
    SuSha256 s;
    su_sha256_init(&s);
    su_sha256_update(&s, b + 64, len - 64u);
    su_sha256_final(&s, b + 24);
}

typedef struct Fixture {
    uint8_t *bytes;
    size_t len;
    SuAssetPak *pak;
    SuAnimRig rig;
    SuAssetClipView walk, raise, flinch;
} Fixture;

static int open_fixture(Fixture *x) {
    static const SuAssetClipEvent steps[3] = {{0.0f, 0}, {0.5f, 0}, {1.0f, 0}};
    SuAssetClipEvent events[3];
    SuAssetSkeletonView skeleton;
    SuAssetClipDesc d;
    SuAssetWriter *w = NULL;
    char msg[256] = "";
    SuMat4f model[JOINTS];
    uint32_t i, f;
    memset(x, 0, sizeof *x);
    make_skeleton();
    memcpy(events, steps, sizeof events);
    events[0].name_hash = name("left");
    events[1].name_hash = name("right");
    events[2].name_hash = name("end");
    /* the inverse binds: from the model back to the joints at rest (no turns below the armature) */
    for (i = 0; i < 2u; i++) {
        const SuVec3f at = i == 0u ? model_point(0, 0, 100) : model_point(30, 0, 145);
        float *m = g_bind[i].inverse;
        m[0] = 100.0f;
        m[6] = 100.0f; /* y up -> z up */
        m[9] = -100.0f;
        m[15] = 1.0f;
        m[12] = -(m[0] * at.x);
        m[13] = -(m[9] * at.z);
        m[14] = -(m[6] * at.y);
    }
    CHECK(su_asset_writer_create(&w) == SU_OK);
    CHECK(su_asset_writer_add_skeleton(w, su_asset_id("t/skeleton"), g_joint, JOINTS, g_bind, 2, HIPS) == SU_OK);
    make_walk(&d, events, 3);
    CHECK(su_asset_writer_add_clip(w, su_asset_id("t/anim/walk"), &d) == SU_OK);
    /* an arm raised and held, in half a second */
    for (f = 0; f < FRAMES; f++) {
        for (i = 0; i < JOINTS; i++) {
            g_frame[f * JOINTS + i] = g_joint[i].rest;
        }
        turn(g_frame[f * JOINTS + ARM].rotation, 0, 0, 1, PI / 2.0f * (float)f / (float)(FRAMES - 1u));
        g_frame[f * JOINTS + LEG].scale[0] = 1.0f + (float)f / (float)(FRAMES - 1u);
    }
    d.name = "raise";
    d.duration = 0.5f;
    d.events = events;
    d.event_count = 0;
    CHECK(su_asset_writer_add_clip(w, su_asset_id("t/anim/raise"), &d) == SU_OK);
    /* a pose of one frame */
    d.name = NULL;
    d.duration = 0.0f;
    d.frame_count = 1;
    CHECK(su_asset_writer_add_clip(w, su_asset_id("t/anim/flinch"), &d) == SU_OK);
    CHECK(su_asset_writer_finish(w, &x->bytes, &x->len) == SU_OK);
    su_asset_writer_destroy(w);
    if (x->bytes == NULL || su_asset_pak_open(x->bytes, x->len, SU_ASSET_PAK_VERIFY_ENTRIES, &x->pak, msg) != SU_OK) {
        fprintf(stderr, "fixture: %s\n", msg);
        g_fail++;
        return 0;
    }
    CHECK(su_asset_pak_skeleton(x->pak, su_asset_id("t/skeleton"), &skeleton) == SU_OK);
    CHECK(su_asset_pak_clip(x->pak, su_asset_id("t/anim/walk"), &x->walk) == SU_OK);
    CHECK(su_asset_pak_clip(x->pak, su_asset_id("t/anim/raise"), &x->raise) == SU_OK);
    CHECK(su_asset_pak_clip(x->pak, su_asset_id("t/anim/flinch"), &x->flinch) == SU_OK);
    CHECK(su_asset_pak_clip(x->pak, su_asset_id("t/skeleton"), &x->flinch) == SU_E_INVALID_ARGUMENT);
    CHECK(su_asset_pak_skeleton(x->pak, su_asset_id("t/anim/walk"), &skeleton) == SU_E_INVALID_ARGUMENT);
    CHECK(su_anim_rig_init(&x->rig, &skeleton) == SU_OK);
    CHECK(su_anim_rig_init(&x->rig, NULL) == SU_E_INVALID_ARGUMENT);
    /* only what moves takes keys: the hips' way, the arm's turn */
    CHECK(x->walk.header->translation_count == FRAMES + JOINTS - 1u && x->walk.header->rotation_count == FRAMES + JOINTS - 1u &&
          x->walk.header->scale_count == JOINTS && x->walk.header->name_hash == name("walk"));
    CHECK(x->raise.header->scale_count == FRAMES + JOINTS - 1u && x->raise.header->translation_count == JOINTS);
    CHECK(x->flinch.header->rotation_count == JOINTS && x->flinch.header->name_hash == 0u);
    {
        SuAssetJointPose rest[JOINTS];
        SuMat4f palette[2];
        su_anim_rest(&x->rig, rest);
        su_anim_model(&x->rig, rest, model);
        NEAR(model[ARM].m[12], 0.3, 1e-5);
        NEAR(model[ARM].m[13], 1.45, 1e-5);
        NEAR(model[ARM].m[14], 0.0, 1e-5);
        CHECK(su_anim_palette(&x->rig, model, palette) == 2u);
        for (i = 0; i < 16u; i++) { /* at rest nothing moves */
            NEAR(palette[0].m[i], i % 5u == 0u ? 1.0 : 0.0, 1e-5);
            NEAR(palette[1].m[i], i % 5u == 0u ? 1.0 : 0.0, 1e-5);
        }
    }
    return 1;
}

static void close_fixture(Fixture *x) {
    su_asset_pak_close(x->pak);
    free(x->bytes);
}

static void test_refusals(void) {
    SuAssetWriter *w = NULL;
    SuAssetClipDesc d;
    SuAssetClipEvent e[2] = {{0.4f, 1}, {0.3f, 2}};
    SuAssetJoint j[JOINTS];
    make_skeleton();
    CHECK(su_asset_writer_create(&w) == SU_OK);
    CHECK(su_asset_writer_add_skeleton(w, 1, g_joint, 0, NULL, 0, 0) == SU_E_INVALID_ARGUMENT);
    CHECK(su_asset_writer_add_skeleton(w, 1, g_joint, SU_ASSET_MAX_JOINTS + 1u, NULL, 0, 0) == SU_E_INVALID_ARGUMENT);
    CHECK(su_asset_writer_add_skeleton(w, 1, g_joint, JOINTS, NULL, 1, 0) == SU_E_INVALID_ARGUMENT);
    CHECK(su_asset_writer_add_skeleton(w, 1, g_joint, JOINTS, g_bind, 2, JOINTS) == SU_E_INVALID_ARGUMENT);
    memcpy(j, g_joint, sizeof j);
    j[SPINE].parent = ARM; /* a child before its parent */
    CHECK(su_asset_writer_add_skeleton(w, 1, j, JOINTS, NULL, 0, 0) == SU_E_INVALID_ARGUMENT);
    memcpy(j, g_joint, sizeof j);
    j[LEG].rest.rotation[3] = 0.5f;
    CHECK(su_asset_writer_add_skeleton(w, 1, j, JOINTS, NULL, 0, 0) == SU_E_INVALID_ARGUMENT);
    memcpy(j, g_joint, sizeof j);
    j[LEG].rest.translation[0] = NAN;
    CHECK(su_asset_writer_add_skeleton(w, 1, j, JOINTS, NULL, 0, 0) == SU_E_INVALID_ARGUMENT);
    g_bind[1].joint = JOINTS;
    CHECK(su_asset_writer_add_skeleton(w, 1, g_joint, JOINTS, g_bind, 2, 0) == SU_E_INVALID_ARGUMENT);
    make_walk(&d, e, 2);
    CHECK(su_asset_writer_add_clip(w, 1, &d) == SU_E_INVALID_ARGUMENT); /* events out of order */
    e[0].seconds = 0.1f;
    e[1].seconds = 1.1f;
    CHECK(su_asset_writer_add_clip(w, 1, &d) == SU_E_INVALID_ARGUMENT); /* after the end */
    d.event_count = 0;
    d.frame_count = 1;
    CHECK(su_asset_writer_add_clip(w, 1, &d) == SU_E_INVALID_ARGUMENT); /* one frame cannot last a second */
    d.frame_count = FRAMES;
    d.duration = INFINITY;
    CHECK(su_asset_writer_add_clip(w, 1, &d) == SU_E_INVALID_ARGUMENT);
    d.duration = 1.0f;
    g_frame[7].rotation[3] = 3.0f;
    CHECK(su_asset_writer_add_clip(w, 1, &d) == SU_E_INVALID_ARGUMENT);
    su_asset_writer_destroy(w);
}

/* Any byte of the skeleton and clip payloads changed, the content hash made right again: refused, or still safe to play. */
static void test_corruption(const Fixture *x) {
    uint8_t *b = malloc(x->len);
    size_t i;
    long refused = 0, played = 0;
    uint32_t e, v;
    for (e = 0; b != NULL && e < su_asset_pak_entry_count(x->pak); e++) {
        SuAssetEntry entry;
        size_t size;
        CHECK(su_asset_pak_entry(x->pak, e, &entry) == SU_OK);
        size = (size_t)entry.size;
        for (i = 0; i < size; i += i < 2048u ? 1u : 37u) {
            for (v = 0; v < 2u; v++) {
                const size_t at = (size_t)entry.offset + i;
                SuAssetPak *p = NULL;
                memcpy(b, x->bytes, x->len);
                b[at] ^= v == 0u ? 0x01u : 0x80u;
                rehash(b, x->len);
                if (su_asset_pak_open(b, x->len, 0, &p, NULL) != SU_OK) {
                    refused++;
                    continue;
                }
                {
                    static const char *const clips[3] = {"t/anim/walk", "t/anim/raise", "t/anim/flinch"};
                    SuAssetSkeletonView s;
                    SuAnimRig rig;
                    int c;
                    CHECK(su_asset_pak_skeleton(p, su_asset_id("t/skeleton"), &s) == SU_OK && su_anim_rig_init(&rig, &s) == SU_OK);
                    for (c = 0; c < 3; c++) {
                        SuAssetClipView clip;
                        SuAnimPlayer player;
                        SuMat4f palette[SU_ASSET_MAX_JOINTS];
                        CHECK(su_asset_pak_clip(p, su_asset_id(clips[c]), &clip) == SU_OK);
                        su_anim_player_init(&player, &rig);
                        if (su_anim_play(&player, 0, &clip, 0, 1.0f, SU_ANIM_LOOP | SU_ANIM_IN_PLACE) == SU_OK) {
                            su_anim_update(&player, 0.7f);
                            (void)su_anim_player_palette(&player, NULL, palette);
                            played++;
                        }
                    }
                }
                su_asset_pak_close(p);
            }
        }
    }
    free(b);
    printf("changed bytes: %ld packs refused, %ld clips played\n", refused, played);
    CHECK(refused > 500 && played > 500);
}

static void test_sampling(const Fixture *x) {
    SuAssetJointPose pose[JOINTS], again[JOINTS];
    SuVec3f d;
    int i;
    CHECK(su_anim_joint(&x->rig, "Arm") == ARM && su_anim_joint(&x->rig, "Tail") == SU_ASSET_NO_JOINT &&
          su_anim_joint(&x->rig, "") == SU_ASSET_NO_JOINT);
    CHECK(su_anim_fits(&x->rig, &x->walk));
    for (i = 0; i <= 200; i++) {
        const float t = (float)i / 200.0f;
        float want[4], dot;
        su_anim_sample(&x->rig, &x->walk, t, 0, pose);
        turn(want, 0, 1, 0, PI / 2.0f * sinf(PI * t));
        dot = want[0] * pose[ARM].rotation[0] + want[1] * pose[ARM].rotation[1] + want[2] * pose[ARM].rotation[2] +
              want[3] * pose[ARM].rotation[3];
        CHECK(fabsf(dot) > 0.99999f); /* within 0.5 degrees between keys, whatever their signs */
        NEAR(pose[HIPS].translation[1], -120.0 * t, 1e-3);
        NEAR(pose[HIPS].translation[2], 100.0 + 5.0 * sin(2.0 * 3.14159265358979 * t), 0.05);
        NEAR(pose[LEG].translation[2], -10.0, 0.0);
        su_anim_sample(&x->rig, &x->walk, t, SU_ANIM_IN_PLACE, pose);
        NEAR(pose[HIPS].translation[1], 0.0, 1e-3);
        NEAR(pose[HIPS].translation[2], 100.0 + 5.0 * sin(2.0 * 3.14159265358979 * t), 0.05);
    }
    su_anim_sample(&x->rig, &x->walk, 0.25f, 0, pose);
    su_anim_sample(&x->rig, &x->walk, 3.25f, SU_ANIM_LOOP, again);
    NEAR(pose[HIPS].translation[1], again[HIPS].translation[1], 1e-3);
    su_anim_sample(&x->rig, &x->walk, -0.75f, SU_ANIM_LOOP, again);
    NEAR(pose[HIPS].translation[1], again[HIPS].translation[1], 1e-3);
    su_anim_sample(&x->rig, &x->walk, 3.25f, 0, again); /* stops at the end */
    NEAR(again[HIPS].translation[1], -120.0, 1e-3);
    su_anim_sample(&x->rig, &x->walk, -1.0f, 0, again);
    NEAR(again[HIPS].translation[1], 0.0, 1e-3);
    su_anim_sample(&x->rig, &x->walk, NAN, 0, again);
    NEAR(again[HIPS].translation[1], 0.0, 1e-3);
    su_anim_sample(&x->rig, &x->flinch, 5.0f, SU_ANIM_LOOP, again);
    NEAR(again[SPINE].translation[2], 20.0, 0.0);
    /* the way on the ground, in model space: +z */
    d = su_anim_travel(&x->rig, &x->walk, 0.25f, 0.75f, 0);
    NEAR(d.x, 0.0, 1e-5);
    NEAR(d.y, 0.0, 0.0);
    NEAR(d.z, 0.6, 1e-4);
    d = su_anim_travel(&x->rig, &x->walk, 0.75f, 3.25f, SU_ANIM_LOOP);
    NEAR(d.z, 3.0, 1e-3);
    d = su_anim_travel(&x->rig, &x->walk, 0.75f, 3.25f, 0);
    NEAR(d.z, 0.3, 1e-4);
    d = su_anim_travel(&x->rig, &x->walk, 0.25f, -0.25f, SU_ANIM_LOOP);
    NEAR(d.z, -0.6, 1e-4);
    d = su_anim_travel(&x->rig, &x->walk, 0.25f, INFINITY, SU_ANIM_LOOP);
    NEAR(d.z, 0.0, 0.0);
    d = su_anim_travel(&x->rig, &x->flinch, 0.0f, 1.0f, SU_ANIM_LOOP);
    NEAR(d.z, 0.0, 0.0);
}

static void test_events(const Fixture *x) {
    const uint32_t left = name("left"), right = name("right"), end = name("end");
    uint32_t n[16], count, i, rights = 0, lefts = 0, ends = 0;
    float at = 0.0f;
    CHECK(su_anim_events(&x->walk, 0.0f, 0.5f, 0, n, 16) == 1u && n[0] == left);
    CHECK(su_anim_events(&x->walk, 0.5f, 0.6f, 0, n, 16) == 1u && n[0] == right);
    CHECK(su_anim_events(&x->walk, 0.6f, 2.0f, 0, n, 16) == 1u && n[0] == end);
    CHECK(su_anim_events(&x->walk, 1.0f, 2.0f, 0, n, 16) == 0u); /* it is over */
    CHECK(su_anim_events(&x->walk, 0.6f, 1.6f, SU_ANIM_LOOP, n, 16) == 3u && n[0] == end && n[1] == left && n[2] == right);
    CHECK(su_anim_events(&x->walk, 0.6f, -0.1f, SU_ANIM_LOOP, n, 16) == 3u && n[0] == right && n[1] == left && n[2] == end);
    CHECK(su_anim_events(&x->walk, 0.0f, 9.0f, SU_ANIM_LOOP, n, 4) == 4u);
    CHECK(su_anim_events(&x->raise, 0.0f, 9.0f, SU_ANIM_LOOP, n, 16) == 0u);
    /* every event once a round, however the steps fall */
    for (i = 0; i < 1000u; i++) {
        const float step = 0.013f + 0.0007f * (float)(i % 11u);
        uint32_t k;
        count = su_anim_events(&x->walk, at, at + step, SU_ANIM_LOOP, n, 16);
        for (k = 0; k < count; k++) {
            lefts += n[k] == left;
            rights += n[k] == right;
            ends += n[k] == end;
        }
        at += step;
        at -= at >= 1.0f ? 1.0f : 0.0f;
    }
    CHECK(lefts >= 16u && rights >= 16u && ends >= 16u && lefts - ends <= 1u && lefts - rights <= 1u && lefts <= 17u);
}

static void test_poses(const Fixture *x) {
    SuAssetJointPose rest[JOINTS], up[JOINTS], out[JOINTS];
    float mask[JOINTS], want[4];
    SuMat4f model[JOINTS];
    SuVec3f at, tip;
    SuQuatf rot;
    float scale;
    su_anim_rest(&x->rig, rest);
    su_anim_sample(&x->rig, &x->raise, 0.5f, 0, up);
    su_anim_blend(JOINTS, rest, up, 0.5f, NULL, out);
    turn(want, 0, 0, 1, PI / 4.0f);
    NEAR(out[ARM].rotation[2], want[2], 1e-3);
    NEAR(out[LEG].scale[0], 1.5, 1e-4);
    su_anim_mask(&x->rig, SPINE, mask);
    CHECK(mask[ARMATURE] == 0.0f && mask[HIPS] == 0.0f && mask[SPINE] == 1.0f && mask[ARM] == 1.0f && mask[LEG] == 0.0f);
    su_anim_blend(JOINTS, rest, up, 1.0f, mask, out);
    turn(want, 0, 0, 1, PI / 2.0f);
    NEAR(out[ARM].rotation[2], want[2], 1e-3);
    NEAR(out[LEG].scale[0], 1.0, 0.0);
    /* the raise on top of itself: twice the turn and twice the size */
    su_anim_add(JOINTS, up, rest, up, 1.0f, NULL, out);
    NEAR(fabsf(out[ARM].rotation[2]), 1.0, 1e-3);
    NEAR(out[LEG].scale[0], 4.0, 1e-3);
    NEAR(out[HIPS].translation[2], 100.0, 1e-3);
    su_anim_add(JOINTS, up, rest, up, 0.0f, NULL, out);
    NEAR(out[ARM].rotation[2], up[ARM].rotation[2], 1e-5);
    /* a sword in the hand: a point 50 cm out along the arm's x, straight ahead of it once the arm has turned */
    su_anim_model(&x->rig, up, model);
    su_anim_place(&model[ARM], &at, &rot, &scale);
    NEAR(scale, 0.01, 1e-6);
    tip.x = 50.0f * scale;
    tip.y = tip.z = 0.0f;
    tip = su_quatf_rotate(rot, tip);
    NEAR(at.x, 0.3, 1e-4);
    NEAR(at.y, 1.45, 1e-4);
    NEAR(tip.x, 0.0, 1e-3);
    NEAR(tip.y, 0.0, 1e-3);
    NEAR(tip.z, -0.5, 1e-3); /* the armature's +y */
    {
        const SuVec3f local = {50.0f, 0.0f, 0.0f};
        const SuVec3f same = su_mat4f_transform_point(model[ARM], local, NULL);
        NEAR(same.x, at.x + tip.x, 1e-4);
        NEAR(same.y, at.y + tip.y, 1e-4);
        NEAR(same.z, at.z + tip.z, 1e-4);
    }
}

static uint32_t count_events(const SuAnimPlayer *p, uint32_t hash) {
    uint32_t i, n = 0;
    for (i = 0; i < p->event_count; i++) {
        n += p->event[i].name_hash == hash;
    }
    return n;
}

static void test_player(const Fixture *x) {
    const float dt = 1.0f / 60.0f;
    SuAnimPlayer p;
    SuAssetJointPose pose[JOINTS];
    SuAssetClipView other = x->walk;
    SuAssetClipHeader wrong = *x->walk.header;
    float mask[JOINTS], way = 0.0f, last, big = 0.0f;
    uint32_t i, steps = 0;
    su_anim_player_init(&p, &x->rig);
    CHECK(su_anim_done(&p, 0) && su_anim_done(&p, 99));
    su_anim_update(&p, dt);
    su_anim_player_pose(&p, pose); /* nothing plays: the rest pose */
    NEAR(pose[HIPS].translation[2], 100.0, 0.0);
    wrong.skeleton++;
    other.header = &wrong;
    CHECK(su_anim_play(&p, 0, &other, 0.1f, 1.0f, 0) == SU_E_INVALID_ARGUMENT);
    CHECK(su_anim_play(&p, SU_ANIM_LAYERS, &x->walk, 0.1f, 1.0f, 0) == SU_E_INVALID_ARGUMENT);
    CHECK(su_anim_play(&p, 0, &x->walk, -0.1f, 1.0f, 0) == SU_E_INVALID_ARGUMENT);
    CHECK(su_anim_play(&p, 0, &x->walk, 0.1f, NAN, 0) == SU_E_INVALID_ARGUMENT);
    CHECK(su_anim_play(&p, 0, &x->walk, 0.1f, 1.0f, 0x100u) == SU_E_INVALID_ARGUMENT);
    CHECK(su_anim_layer(&p, 1, 1.5f, NULL, 0) == SU_E_INVALID_ARGUMENT);
    /* walking for five seconds, asked for in every frame */
    for (i = 0; i < 300u; i++) {
        CHECK(su_anim_play(&p, 0, &x->walk, 0.2f, 1.0f, SU_ANIM_LOOP | SU_ANIM_IN_PLACE) == SU_OK);
        su_anim_update(&p, dt);
        way += p.travel.z;
        steps += count_events(&p, name("right"));
        CHECK(p.layer[0].count == 1u);
    }
    NEAR(way, 6.0, 0.03);
    CHECK(steps == 5u && !su_anim_done(&p, 0));
    su_anim_player_pose(&p, pose);
    NEAR(pose[HIPS].translation[1], 0.0, 1e-3);
    /* fading to another clip: no joint jumps, and the travel fades with it */
    last = pose[ARM].rotation[2];
    CHECK(su_anim_play(&p, 0, &x->raise, 0.2f, 1.0f, 0) == SU_OK && p.layer[0].count == 2u);
    way = 0.0f;
    for (i = 0; i < 30u; i++) {
        su_anim_update(&p, dt);
        su_anim_player_pose(&p, pose);
        big = fmaxf(big, fabsf(fabsf(pose[ARM].rotation[2]) - fabsf(last)));
        last = pose[ARM].rotation[2];
        way += p.travel.z;
        CHECK(p.event_count == 0u); /* those of the fading clip do not count */
    }
    CHECK(big < 0.09f && way > 0.05f && way < 0.2f && p.layer[0].count == 1u);
    su_anim_update(&p, dt);
    CHECK(su_anim_done(&p, 0) && p.layer[0].count == 1u);
    su_anim_player_pose(&p, pose);
    NEAR(pose[LEG].scale[0], 2.0, 1e-3); /* stays at the end */
    CHECK(su_anim_play(&p, 0, &x->raise, 0.0f, 1.0f, 0) == SU_OK); /* asked for again: still over */
    CHECK(su_anim_done(&p, 0));
    CHECK(su_anim_play(&p, 0, &x->raise, 0.0f, 1.0f, SU_ANIM_RESTART) == SU_OK);
    su_anim_update(&p, 0.25f);
    su_anim_player_pose(&p, pose);
    NEAR(pose[LEG].scale[0], 1.5, 1e-3);
    CHECK(su_anim_play(&p, 0, &x->raise, 0.0f, 1.0f, SU_ANIM_RESTART) == SU_OK);
    su_anim_update(&p, 0.125f);
    su_anim_player_pose(&p, pose);
    NEAR(pose[LEG].scale[0], 1.25, 1e-3);
    CHECK(p.layer[0].count == 1u);
    /* backwards, from the end */
    CHECK(su_anim_play(&p, 0, &x->raise, 0.0f, -1.0f, SU_ANIM_RESTART) == SU_OK);
    su_anim_update(&p, 0.125f);
    su_anim_player_pose(&p, pose);
    NEAR(pose[LEG].scale[0], 1.75, 1e-3);
    su_anim_update(&p, 1.0f);
    CHECK(su_anim_done(&p, 0));
    /* the upper body raises an arm over the walk, then lets go of it by itself */
    su_anim_player_init(&p, &x->rig);
    su_anim_mask(&x->rig, SPINE, mask);
    CHECK(su_anim_layer(&p, 1, 1.0f, mask, 0) == SU_OK);
    CHECK(su_anim_play(&p, 0, &x->walk, 0.0f, 1.0f, SU_ANIM_LOOP) == SU_OK);
    CHECK(su_anim_play(&p, 1, &x->raise, 0.1f, 1.0f, 0) == SU_OK);
    big = 0.0f;
    for (i = 0; i < 40u; i++) {
        su_anim_update(&p, dt);
        su_anim_player_pose(&p, pose);
        big = fmaxf(big, fabsf(pose[ARM].rotation[2]));
        NEAR(pose[LEG].scale[0], 1.0, 0.0); /* not masked in */
    }
    CHECK(big > 0.4f && p.layer[1].count == 0u && su_anim_done(&p, 1));
    NEAR(pose[ARM].rotation[2], 0.0, 1e-3);
    CHECK(su_anim_play(&p, 1, &x->raise, 0.1f, 1.0f, SU_ANIM_HOLD) == SU_OK);
    for (i = 0; i < 120u; i++) {
        su_anim_update(&p, dt);
    }
    su_anim_player_pose(&p, pose);
    NEAR(pose[ARM].rotation[2], sinf(PI / 4.0f), 1e-3); /* held */
    su_anim_stop(&p, 1, 0.1f);
    for (i = 0; i < 10u; i++) {
        su_anim_update(&p, dt);
    }
    CHECK(p.layer[1].count == 0u);
    /* added on top instead: the walk's arm keeps turning under it */
    CHECK(su_anim_layer(&p, 2, 0.5f, NULL, 1) == SU_OK);
    CHECK(su_anim_play(&p, 2, &x->raise, 0.0f, 1.0f, SU_ANIM_HOLD) == SU_OK);
    su_anim_update(&p, 1.0f);
    su_anim_player_pose(&p, pose);
    NEAR(pose[LEG].scale[0], 1.5, 1e-3);
    /* more clips than a layer holds: the oldest goes, nothing breaks */
    su_anim_player_init(&p, &x->rig);
    for (i = 0; i < 20u; i++) {
        CHECK(su_anim_play(&p, 0, i % 2u == 0u ? &x->walk : &x->raise, 10.0f, 1.0f, SU_ANIM_LOOP) == SU_OK);
        su_anim_update(&p, dt);
        CHECK(p.layer[0].count <= SU_ANIM_FADES);
    }
    su_anim_player_pose(&p, pose);
    CHECK(isfinite(pose[ARM].rotation[3]));
    /* a long pause (the app was in the background), a time that is none, and stopping the body */
    su_anim_update(&p, 3600.0f);
    su_anim_update(&p, NAN);
    su_anim_update(&p, -1.0f);
    CHECK(p.layer[0].count == 1u && p.layer[0].play[0].seconds >= 0.0f && p.layer[0].play[0].seconds <= 1.0f);
    su_anim_stop(&p, 0, 0.0f);
    su_anim_update(&p, dt);
    su_anim_player_pose(&p, pose);
    CHECK(p.layer[0].count == 0u);
    NEAR(pose[LEG].scale[0], 1.0, 0.0);
}

int main(void) {
    Fixture x;
    test_refusals();
    if (open_fixture(&x)) {
        test_sampling(&x);
        test_events(&x);
        test_poses(&x);
        test_player(&x);
        test_corruption(&x);
    }
    close_fixture(&x);
    printf("test_anim: %ld checks, %ld failures\n", g_checks, g_fail);
    return g_fail == 0 ? 0 : 1;
}
