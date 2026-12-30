/* Sutekh character animation (generation 1): plays the clips of a cooked pack (sutekh/asset.h) on its skeleton and makes
 * the joint matrices that the renderer draws skinned meshes with (SuRenderFrameDesc.skin_matrices).
 *
 *   su_asset_pak_skeleton(pak, su_asset_id("hero/skeleton"), &skeleton);
 *   su_asset_pak_clip(pak, su_asset_id("hero/anim/run"), &run);
 *   su_anim_rig_init(&rig, &skeleton);                       once per skeleton
 *   su_anim_player_init(&player, &rig);                      once per character
 *   every frame:
 *     su_anim_play(&player, 0, &run, 0.15f, 1.0f, SU_ANIM_LOOP | SU_ANIM_IN_PLACE);
 *     su_anim_update(&player, dt);                           moves time on; events and travel of this step
 *     n = su_anim_player_palette(&player, model, palette + used);
 *     object.skin_offset = used; object.skin_count = n; used += n;
 *
 * Two levels: SuAnimPlayer (layers, crossfades, events) is enough for most characters; the functions on poses below it
 * (sample, blend, add, model, palette) are what it is made of, for anything else. A pose is an array of joint_count
 * SuAssetJointPose, each relative to its parent.
 *
 * Presentation only: results are floats and differ in the last digits between machines. What decides a game (when a blow
 * lands, how far a dash goes) belongs in the simulation; take its numbers from the clips when the content is built.
 *
 * Nothing allocates. Rigs and clips point into the pack, which must stay open and in place; a player points to its rig.
 * Different players may be used on different threads at the same time.
 *
 * Library: su_anim (static, no Vulkan). */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#ifndef SUTEKH_ANIM_H
#define SUTEKH_ANIM_H

#include <stdint.h>

#include "sutekh/asset.h"
#include "sutekh/render.h"
#include "sutekh/status.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SU_ANIM_API_VERSION 1u

/* ---- skeletons and poses ---- */

typedef struct SuAnimRig {
    SuAssetSkeletonView skeleton;
    float root_frame[9];       /* column-major 3x3: from the space of the root joint's parent to model space */
    float root_inverse[9];
} SuAnimRig;

uint32_t su_anim_rig_init(SuAnimRig *rig, const SuAssetSkeletonView *skeleton);
/* The joint with this node name, or SU_ASSET_NO_JOINT. */
uint32_t su_anim_joint(const SuAnimRig *rig, const char *name);

#define SU_ANIM_LOOP 0x1u      /* time runs in a circle; otherwise it stops at the ends */
/* Takes the way the root joint (SuAssetSkeletonHeader.root) covers on the ground out of the pose: the figure stays over
 * its first step, and the game moves it. Up and down (y) and turns stay in the pose. */
#define SU_ANIM_IN_PLACE 0x2u

void su_anim_rest(const SuAnimRig *rig, SuAssetJointPose *pose);
/* The clip's pose at a time. The clip must be made for the rig's skeleton (su_anim_fits). */
void su_anim_sample(const SuAnimRig *rig, const SuAssetClipView *clip, float seconds, uint32_t flags, SuAssetJointPose *pose);
int su_anim_fits(const SuAnimRig *rig, const SuAssetClipView *clip);
/* How far the root travels on the ground while the clip plays from one time to another: x and z in model space, y = 0.
 * With SU_ANIM_LOOP, to may lie outside the clip, and every round counts. */
SuVec3f su_anim_travel(const SuAnimRig *rig, const SuAssetClipView *clip, float from, float to, uint32_t flags);
/* Names (SuAssetClipEvent.name_hash) of the events passed from one time to another, at most cap. The one at from counts,
 * the one at to does not, except at the end of the clip, so that steps in a row report each event once. */
uint32_t su_anim_events(const SuAssetClipView *clip, float from, float to, uint32_t flags, uint32_t *names, uint32_t cap);

/* out = a + (b - a) * weight * mask, joint by joint; turns take the shorter way. mask: one factor per joint, NULL = 1.
 * out may be a or b. */
void su_anim_blend(uint32_t joints, const SuAssetJointPose *a, const SuAssetJointPose *b, float weight, const float *mask,
                   SuAssetJointPose *out);
/* out = base with what leads from the pose from to the pose to on top: a flinch over whatever plays. out may be base. */
void su_anim_add(uint32_t joints, const SuAssetJointPose *base, const SuAssetJointPose *from, const SuAssetJointPose *to,
                 float weight, const float *mask, SuAssetJointPose *out);
/* mask[j] = 1 for the joint and all below it, 0 for the others (an upper body: the lowest spine joint). */
void su_anim_mask(const SuAnimRig *rig, uint32_t joint, float *mask);

/* One matrix per joint, from its space to model space. */
void su_anim_model(const SuAnimRig *rig, const SuAssetJointPose *pose, SuMat4f *model);
/* One matrix per bind, for SuRenderFrameDesc.skin_matrices. Returns their number (SuAssetSkeletonHeader.bind_count). */
uint32_t su_anim_palette(const SuAnimRig *rig, const SuMat4f *model, SuMat4f *palette);
/* Place, turn and mean size of a joint's matrix, to hang an object (SuRenderObject) or an effect on it. Outputs may be
 * NULL. */
void su_anim_place(const SuMat4f *joint, SuVec3f *pos, SuQuatf *rot, float *scale);

/* ---- a character ---- */

#define SU_ANIM_LAYERS 4u      /* layer 0 is the whole body, higher ones go over it */
#define SU_ANIM_FADES 4u       /* clips fading into each other on one layer */
#define SU_ANIM_EVENTS 16u     /* per update */

#define SU_ANIM_RESTART 0x4u   /* begin again even if this clip is the newest already */
#define SU_ANIM_HOLD 0x8u      /* layers 1..: keep the last pose of a clip that does not loop, instead of fading out */

typedef struct SuAnimPlay {
    SuAssetClipView clip;
    uint32_t flags;
    float seconds;             /* where in the clip */
    float speed;               /* 1 = as made, negative = backwards */
    float weight;              /* 0..1 over the older ones */
    float fade;                /* seconds from 0 to 1 */
} SuAnimPlay;

typedef struct SuAnimLayer {
    SuAnimPlay play[SU_ANIM_FADES]; /* oldest first */
    uint32_t count;
    float weight;              /* 0..1 */
    const float *mask;         /* per joint; NULL: all of them */
    int additive;              /* clips add how they differ from their own first pose */
    float presence;            /* 0..1: the layer as a whole fading in or out */
    float fade;
    int leaving;
} SuAnimLayer;

typedef struct SuAnimEvent {
    uint32_t name_hash;        /* (uint32_t)su_asset_id("step") */
    uint32_t layer;
} SuAnimEvent;

typedef struct SuAnimPlayer {
    const SuAnimRig *rig;
    SuAnimLayer layer[SU_ANIM_LAYERS];
    /* What the last update passed: */
    SuVec3f travel;            /* the way taken out by SU_ANIM_IN_PLACE on layer 0, in model space, to move the figure by */
    SuAnimEvent event[SU_ANIM_EVENTS]; /* of the newest clip on each layer */
    uint32_t event_count;
} SuAnimPlayer;

void su_anim_player_init(SuAnimPlayer *p, const SuAnimRig *rig);
/* How a layer goes over those below it. mask must stay valid. After su_anim_player_init: weight 1, no mask, not additive. */
uint32_t su_anim_layer(SuAnimPlayer *p, uint32_t layer, float weight, const float *mask, int additive);
/* Fades the clip in over fade_s seconds. When it is already the newest on its layer, it goes on (or stays at its end), with
 * the new speed and flags, so this may be called every frame; SU_ANIM_RESTART makes it begin again. A clip that does not
 * loop stays at its end on layer 0; on higher layers the layer fades out over the last fade_s seconds. */
uint32_t su_anim_play(SuAnimPlayer *p, uint32_t layer, const SuAssetClipView *clip, float fade_s, float speed, uint32_t flags);
/* Fades a layer out. Layer 0 fades to the skeleton's rest pose. */
void su_anim_stop(SuAnimPlayer *p, uint32_t layer, float fade_s);
/* 1 when nothing plays on the layer, or its newest clip does not loop and has reached its end. */
int su_anim_done(const SuAnimPlayer *p, uint32_t layer);
void su_anim_update(SuAnimPlayer *p, float dt_s);
void su_anim_player_pose(const SuAnimPlayer *p, SuAssetJointPose *pose);
/* Pose, model matrices (joint_count of them; NULL when not wanted) and palette in one go. */
uint32_t su_anim_player_palette(const SuAnimPlayer *p, SuMat4f *model, SuMat4f *palette);

#ifdef __cplusplus
}
#endif

#endif /* SUTEKH_ANIM_H */
