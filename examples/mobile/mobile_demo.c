/* A small action game for phones, and the example of everything an app needs around the simulation: window and life cycle
 * (sutekh/window.h), on-screen controls (sutekh/touch.h), the renderer's tile pass and render scale (sutekh/render.h),
 * animated characters from packaged files (sutekh/anim.h), sound, saved progress, device state and frame pacing
 * (sutekh/app.h). The same source runs on a desktop, with the mouse as a finger, WASD and a controller.
 *
 * Left thumb: a stick that appears under it. Right side: attack, dash, a thrown blast that is aimed by dragging; dragging
 * elsewhere turns the camera. Back pauses, Back again leaves.
 *
 *   mobile_demo                               play
 *   mobile_demo --offscreen FILE.ppm [--frames N] [--size WxH] [--models]
 *                                             plays itself with scripted fingers, checks what must have happened, and
 *                                             writes the last frame; exit 77 without a Vulkan device. --models: fails
 *                                             when the packaged models are missing
 *
 * The models come from make_models.py and asset_cook. Without them (a build without the glTF importer) the figures are
 * simple shapes.
 *
 * A packaged file notice.txt that holds an https:// address makes the game ask there for one line of text and show it
 * under the score (sutekh/http.h). There is none by default, and then nothing is asked.
 *
 * Android: tools/android_package.py makes the installable package (docs/MOBILE.md). */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sutekh/anim.h"
#include "sutekh/app.h"
#include "sutekh/audio.h"
#include "sutekh/clock.h"
#include "sutekh/http.h"
#include "sutekh/input.h"
#include "sutekh/render.h"
#include "sutekh/touch.h"
#include "sutekh/window.h"

#define TICKS 60u
#define DT (1.0f / (float)TICKS)
#define ARENA 14.0f
#define FOES 24u
#define SPARKS 160u
#define HUD_VERTICES 24576u
#define PI 3.14159265f

enum { STICK = 1, ATTACK, DASH, BLAST, LOOK };
enum { HERO, IMP, ARENA_MODEL, MODELS };
enum { IDLE, RUN, SLASH_A, SLASH_B, THROW, SPRINT, HURT, FALL, HERO_CLIPS };
enum { IMP_RUN, IMP_WAIT, IMP_HURT, IMP_CLIPS };

static const SuTouchControl CONTROLS[] = {
    {STICK, SU_TOUCH_STICK, SU_TOUCH_FLOATING | SU_TOUCH_FOLLOW, SU_TOUCH_LEFT_BOTTOM, 96, 96, 56, {0, 0.25f, 0.45f, 0.75f}, 0,
     SU_TOUCH_LEFT_STICK, 0},
    {ATTACK, SU_TOUCH_BUTTON, 0, SU_TOUCH_RIGHT_BOTTOM, 76, 72, 44, {0}, SU_PAD_A, 0, 0},
    {DASH, SU_TOUCH_BUTTON, 0, SU_TOUCH_RIGHT_BOTTOM, 168, 48, 28, {0}, SU_PAD_B, 0, 0},
    {BLAST, SU_TOUCH_BUTTON, SU_TOUCH_AIM, SU_TOUCH_RIGHT_BOTTOM, 150, 128, 30, {0}, SU_PAD_X, SU_TOUCH_RIGHT_STICK, 0},
    {LOOK, SU_TOUCH_LOOK, 0, 0, 0, 0, 1, {0.45f, 0, 0.55f, 1}, 0, 0, 0},
};

typedef struct Save { /* written as it is: fixed-size fields only */
    uint32_t version;
    uint32_t best;
    uint32_t games;
    uint32_t reserved;
} Save;

typedef struct Foe {
    float x, z, vx, vz;
    float health;          /* 0: not there */
    float hurt, wait;
} Foe;

typedef struct Spark {
    SuVec3f pos, vel;
    float life, size;
    float color[3];
} Spark;

typedef struct Game {
    float x, z, vx, vz, facing;
    float health, swing, dash, dash_wait, blast_wait, hurt, over;
    float blast_x, blast_z, blast_vx, blast_vz, blast_life;
    float camera_yaw, shake;
    Foe foe[FOES];
    Spark spark[SPARKS];
    uint32_t next_spark, score, wave, seed;
    uint32_t swings, dashes, blasts, felled; /* for the self-check */
    double walked;
} Game;

typedef struct Commands {
    float move_x, move_y;       /* relative to the camera, +y away from it */
    float aim_x, aim_y;
    float turn;
    int attack, dash, blast;
} Commands;

typedef struct Model {
    SuAppAsset file;
    SuAssetPak *pak;
    SuRenderPak gpu;
    SuAnimRig rig;         /* figures only */
} Model;

static struct {
    SuApp *app;
    SuWindow *window;
    SuRenderer *renderer;
    SuAudioMixer *mixer;
    SuAudioDevice *audio;
    SuAudioClip *hit, *blast, *hurt, *step;
    SuTouch touch;
    SuInputState input;
    Game game;
    Save save;
    SuAppDevice device;
    SuRenderInstance shapes[FOES * 3u + SPARKS + 64u];
    uint32_t shape_count;
    Model model[MODELS];
    int models;                /* all of them are there */
    SuAssetClipView hero_clip[HERO_CLIPS], imp_clip[IMP_CLIPS];
    SuAnimPlayer hero, imp[FOES];
    float imp_hurt[FOES], hero_hurt; /* as of the last frame, to see new hits */
    float imp_yaw[FOES], hero_yaw;
    float body[SU_ASSET_MAX_JOINTS], stride; /* what a blow takes from the run: all of it above the hips */
    uint32_t swings, blasts, steps;
    SuRenderObject objects[FOES + 2u];
    SuMat4f palette[1024];
    SuHudVertex hud_vertices[HUD_VERTICES];
    uint32_t paused, buzz;
    float render_scale, frame_ms;
    uint32_t slow_frames, quick_frames, patience;
    SuHttp *http;
    char notice[64];
} g;

/* ---------- the game: 60 ticks per second, no clock, no input device ---------- */

static float chance(Game *s) {
    s->seed ^= s->seed << 13;
    s->seed ^= s->seed >> 17;
    s->seed ^= s->seed << 5;
    return (float)(s->seed >> 8) / 16777216.0f;
}

static void sound(const SuAudioClip *clip, float gain, float pitch) {
    SuAudioVoiceDesc d = {0};
    if (g.mixer == NULL || clip == NULL) {
        return;
    }
    d.clip = clip;
    d.gain = gain;
    d.pitch = pitch;
    (void)su_audio_play(g.mixer, &d, NULL);
}

static void burst(Game *s, float x, float y, float z, uint32_t count, float r, float gr, float b) {
    while (count-- > 0u) {
        Spark *p = &s->spark[s->next_spark++ % SPARKS];
        const float a = chance(s) * 2.0f * PI, v = 2.0f + 5.0f * chance(s);
        p->pos.x = x;
        p->pos.y = y;
        p->pos.z = z;
        p->vel.x = cosf(a) * v;
        p->vel.y = 1.0f + 5.0f * chance(s);
        p->vel.z = sinf(a) * v;
        p->life = 0.35f + 0.4f * chance(s);
        p->size = 0.08f + 0.12f * chance(s);
        p->color[0] = r;
        p->color[1] = gr;
        p->color[2] = b;
    }
}

static void next_wave(Game *s) {
    uint32_t i, count;
    s->wave++;
    count = 3u + s->wave * 2u;
    count = count < FOES ? count : FOES;
    for (i = 0; i < count; i++) {
        const float a = 2.0f * PI * ((float)i + chance(s)) / (float)count;
        memset(&s->foe[i], 0, sizeof s->foe[i]);
        s->foe[i].x = cosf(a) * (ARENA - 1.5f);
        s->foe[i].z = sinf(a) * (ARENA - 1.5f);
        s->foe[i].health = 1.0f + 0.25f * (float)(s->wave - 1u);
        s->foe[i].wait = 0.5f + chance(s);
    }
}

static void new_game(Game *s, uint32_t seed) {
    memset(s, 0, sizeof *s);
    s->seed = seed | 1u;
    s->health = 1.0f;
    s->facing = PI;
    next_wave(s);
}

static void strike(Game *s, Foe *f, float amount, float dx, float dz) {
    f->health -= amount;
    f->hurt = 0.18f;
    f->vx += dx * 9.0f;
    f->vz += dz * 9.0f;
    burst(s, f->x, 0.8f, f->z, f->health > 0.0f ? 6u : 18u, 3.0f, 1.2f, 0.3f);
    sound(g.hit, 0.35f, 0.9f + 0.3f * chance(s));
    if (f->health <= 0.0f) {
        f->health = 0.0f;
        s->felled++;
        s->score += 10u * s->wave;
    }
}

static void tick(Game *s, const Commands *c) {
    const float sy = sinf(s->camera_yaw), cy = cosf(s->camera_yaw);
    float want_x, want_z, len, d;
    uint32_t i, k, left = 0;
    for (i = 0; i < SPARKS; i++) {
        Spark *p = &s->spark[i];
        if (p->life > 0.0f) {
            p->life -= DT;
            p->vel.y -= 14.0f * DT;
            p->pos.x += p->vel.x * DT;
            p->pos.y += p->vel.y * DT;
            p->pos.z += p->vel.z * DT;
            if (p->pos.y < 0.05f) {
                p->pos.y = 0.05f;
                p->vel.y *= -0.4f;
            }
        }
    }
    s->shake *= 0.9f;
    s->camera_yaw += c->turn;
    if (s->health <= 0.0f) {
        s->over += DT;
        return;
    }
    /* the camera looks along (-sin yaw, -cos yaw) */
    want_x = c->move_x * cy - c->move_y * sy;
    want_z = -c->move_x * sy - c->move_y * cy;
    len = sqrtf(want_x * want_x + want_z * want_z);
    if (len > 0.05f) {
        s->facing = atan2f(want_x, want_z);
    }
    if (c->dash && s->dash_wait <= 0.0f) {
        s->dash = 0.16f;
        s->dash_wait = 1.2f;
        s->dashes++;
        burst(s, s->x, 0.3f, s->z, 8, 0.4f, 0.8f, 2.5f);
    }
    if (s->dash > 0.0f) {
        s->dash -= DT;
        s->vx = sinf(s->facing) * 22.0f;
        s->vz = cosf(s->facing) * 22.0f;
    } else {
        s->vx += (want_x * 6.5f - s->vx) * 0.25f;
        s->vz += (want_z * 6.5f - s->vz) * 0.25f;
    }
    s->x += s->vx * DT;
    s->z += s->vz * DT;
    s->walked += sqrt((double)(s->vx * s->vx + s->vz * s->vz)) * DT;
    len = sqrtf(s->x * s->x + s->z * s->z);
    if (len > ARENA - 0.6f) {
        s->x *= (ARENA - 0.6f) / len;
        s->z *= (ARENA - 0.6f) / len;
    }
    s->dash_wait -= DT;
    s->blast_wait -= DT;
    s->hurt -= DT;
    if (s->swing > 0.0f) {
        s->swing -= DT;
    } else if (c->attack) {
        s->swing = 0.28f;
        s->swings++;
        for (i = 0; i < FOES; i++) { /* everything in front, within reach */
            Foe *f = &s->foe[i];
            const float dx = f->x - s->x, dz = f->z - s->z;
            d = sqrtf(dx * dx + dz * dz);
            if (f->health > 0.0f && d < 2.6f && (d < 0.9f || (dx * sinf(s->facing) + dz * cosf(s->facing)) / d > 0.2f)) {
                strike(s, f, 0.6f, dx / (d + 0.01f), dz / (d + 0.01f));
            }
        }
    }
    if (c->blast && s->blast_wait <= 0.0f) {
        float ax = c->aim_x * cy - c->aim_y * sy, az = -c->aim_x * sy - c->aim_y * cy;
        d = sqrtf(ax * ax + az * az);
        if (d < 0.3f) { /* a tap: straight ahead */
            ax = sinf(s->facing);
            az = cosf(s->facing);
            d = 1.0f;
        }
        s->facing = atan2f(ax, az);
        s->blast_x = s->x;
        s->blast_z = s->z;
        s->blast_vx = ax / d * 15.0f;
        s->blast_vz = az / d * 15.0f;
        s->blast_life = 0.8f;
        s->blast_wait = 2.5f;
        s->blasts++;
        sound(g.blast, 0.3f, 1.0f);
    }
    if (s->blast_life > 0.0f) {
        s->blast_life -= DT;
        s->blast_x += s->blast_vx * DT;
        s->blast_z += s->blast_vz * DT;
        for (i = 0; i < FOES; i++) {
            Foe *f = &s->foe[i];
            const float dx = f->x - s->blast_x, dz = f->z - s->blast_z;
            if (f->health > 0.0f && f->hurt <= 0.0f && dx * dx + dz * dz < 1.7f) {
                strike(s, f, 1.0f, dx, dz);
                s->shake = 0.25f;
            }
        }
    }
    for (i = 0; i < FOES; i++) {
        Foe *f = &s->foe[i];
        float dx, dz;
        if (f->health <= 0.0f) {
            continue;
        }
        left++;
        f->hurt -= DT;
        f->wait -= DT;
        dx = s->x - f->x;
        dz = s->z - f->z;
        d = sqrtf(dx * dx + dz * dz) + 0.001f;
        if (f->hurt <= 0.0f) {
            const float v = f->wait > 0.0f ? 0.0f : 2.4f + 0.2f * (float)s->wave;
            f->vx += (dx / d * v - f->vx) * 0.15f;
            f->vz += (dz / d * v - f->vz) * 0.15f;
        }
        for (k = 0; k < i; k++) { /* not inside each other */
            Foe *o = &s->foe[k];
            const float ox = f->x - o->x, oz = f->z - o->z, q = ox * ox + oz * oz;
            if (o->health > 0.0f && q < 1.0f) {
                f->vx += ox * 0.8f;
                f->vz += oz * 0.8f;
                o->vx -= ox * 0.8f;
                o->vz -= oz * 0.8f;
            }
        }
        f->x += f->vx * DT;
        f->z += f->vz * DT;
        if (d < 1.05f && s->hurt <= 0.0f && s->dash <= 0.0f) {
            s->health -= 0.12f;
            s->hurt = 0.7f;
            s->shake = 0.4f;
            f->wait = 0.8f;
            g.buzz = 1;
            burst(s, s->x, 1.0f, s->z, 10, 2.5f, 0.1f, 0.1f);
            sound(g.hurt, 0.4f, 1.0f);
            if (s->health <= 0.0f) {
                s->health = 0.0f;
                burst(s, s->x, 0.8f, s->z, 60, 0.4f, 0.8f, 2.5f);
            }
        }
    }
    if (left == 0u) {
        s->health = s->health + 0.25f < 1.0f ? s->health + 0.25f : 1.0f;
        next_wave(s);
    }
}

/* ---------- the figures ---------- */

static int open_model(Model *m, const char *name) {
    char path[64], message[256] = "";
    SuAssetSkeletonView skeleton;
    uint32_t st;
    snprintf(path, sizeof path, "%s.supak", name);
    st = su_app_asset_open(g.app, path, &m->file);
    if (st == SU_OK) { /* used in place when the package keeps it aligned, as android_package.py does */
        st = su_asset_pak_open(m->file.bytes, m->file.len, ((uintptr_t)m->file.bytes & 15u) == 0u ? SU_ASSET_PAK_BORROW : 0u, &m->pak, message);
    }
    if (st == SU_OK) {
        st = su_render_upload_pak(g.renderer, m->pak, 0, &m->gpu);
    }
    if (st != SU_OK) {
        su_app_log(g.app, SU_APP_LOG_WARN, "%s: %s %s", path, su_status_name(st), message);
        return 0;
    }
    snprintf(path, sizeof path, "%s/skeleton", name);
    return su_asset_pak_skeleton(m->pak, su_asset_id(path), &skeleton) != SU_OK || su_anim_rig_init(&m->rig, &skeleton) == SU_OK;
}

static int open_clips(const Model *m, const char *name, const char *const *clips, uint32_t count, SuAssetClipView *out) {
    char id[64];
    uint32_t i;
    for (i = 0; i < count; i++) {
        snprintf(id, sizeof id, "%s/anim/%s", name, clips[i]);
        if (su_asset_pak_clip(m->pak, su_asset_id(id), &out[i]) != SU_OK) {
            su_app_log(g.app, SU_APP_LOG_WARN, "there is no clip %s", id);
            return 0;
        }
    }
    return 1;
}

static void load_models(void) {
    static const char *const hero[HERO_CLIPS] = {"idle", "run", "slash_a", "slash_b", "throw", "dash", "hurt", "fall"};
    static const char *const imp[IMP_CLIPS] = {"run", "wait", "hurt"};
    uint32_t i;
    g.models = open_model(&g.model[HERO], "hero") && open_model(&g.model[IMP], "imp") && open_model(&g.model[ARENA_MODEL], "arena") &&
               open_clips(&g.model[HERO], "hero", hero, HERO_CLIPS, g.hero_clip) &&
               open_clips(&g.model[IMP], "imp", imp, IMP_CLIPS, g.imp_clip);
    if (!g.models) {
        su_app_log(g.app, SU_APP_LOG_WARN, "no models: simple shapes instead");
        return;
    }
    su_anim_player_init(&g.hero, &g.model[HERO].rig);
    (void)su_anim_layer(&g.hero, 1, 1.0f, g.body, 0);
    (void)su_anim_layer(&g.hero, 2, 1.0f, NULL, 1);
    for (i = 0; i < FOES; i++) {
        su_anim_player_init(&g.imp[i], &g.model[IMP].rig);
        (void)su_anim_layer(&g.imp[i], 1, 1.0f, NULL, 1);
    }
}

static void close_models(void) {
    uint32_t i;
    for (i = 0; i < MODELS; i++) {
        if (g.renderer != NULL) {
            su_render_pak_release(g.renderer, &g.model[i].gpu);
        }
    }
    su_render_destroy(g.renderer); /* it may still read from the packs */
    g.renderer = NULL;
    for (i = 0; i < MODELS; i++) {
        su_asset_pak_close(g.model[i].pak);
        su_app_asset_close(&g.model[i].file);
    }
}

/* Turns smoothly towards an angle, the shorter way. */
static float turn_to(float yaw, float target, float dt) {
    const float way = remainderf(target - yaw, 2.0f * PI);
    return yaw + way * (1.0f - expf(-18.0f * dt));
}

/* Chooses clips from what the game does, and moves them on. The game never asks the figures anything. */
static void animate(float dt) {
    const Game *s = &g.game;
    const float speed = sqrtf(s->vx * s->vx + s->vz * s->vz);
    const uint32_t step = (uint32_t)su_asset_id("step");
    uint32_t i;
    g.hero_yaw = turn_to(g.hero_yaw, s->facing, dt);
    if (s->health <= 0.0f) {
        (void)su_anim_play(&g.hero, 0, &g.hero_clip[FALL], 0.1f, 1.0f, 0);
        su_anim_stop(&g.hero, 1, 0.1f);
    } else if (s->dash > 0.0f) {
        (void)su_anim_play(&g.hero, 0, &g.hero_clip[SPRINT], 0.05f, 1.0f, 0);
    } else if (speed > 0.6f) {
        (void)su_anim_play(&g.hero, 0, &g.hero_clip[RUN], 0.15f, 0.25f + speed / 7.0f, SU_ANIM_LOOP);
    } else {
        (void)su_anim_play(&g.hero, 0, &g.hero_clip[IDLE], 0.2f, 1.0f, SU_ANIM_LOOP);
    }
    if (s->swings != g.swings) {
        (void)su_anim_play(&g.hero, 1, &g.hero_clip[s->swings % 2u == 0u ? SLASH_A : SLASH_B], 0.07f, 1.5f, SU_ANIM_RESTART);
    } else if (s->blasts != g.blasts) {
        (void)su_anim_play(&g.hero, 1, &g.hero_clip[THROW], 0.07f, 1.2f, SU_ANIM_RESTART);
    }
    if (s->hurt > g.hero_hurt) {
        (void)su_anim_play(&g.hero, 2, &g.hero_clip[HURT], 0.02f, 1.0f, SU_ANIM_RESTART);
    }
    g.swings = s->swings;
    g.blasts = s->blasts;
    g.hero_hurt = s->hurt;
    /* running legs keep running under a blow; standing ones step into it */
    g.stride += ((speed > 2.0f ? 0.0f : 1.0f) - g.stride) * (1.0f - expf(-12.0f * dt));
    su_anim_mask(&g.model[HERO].rig, su_anim_joint(&g.model[HERO].rig, "spine"), g.body);
    for (i = 0; i < g.model[HERO].rig.skeleton.header->joint_count; i++) {
        g.body[i] = fmaxf(g.body[i], g.stride);
    }
    su_anim_update(&g.hero, dt);
    for (i = 0; i < g.hero.event_count; i++) {
        if (g.hero.event[i].name_hash == step && g.hero.event[i].layer == 0u) {
            g.steps++;
            sound(g.step, 0.10f, 0.9f + 0.2f * (float)(g.steps % 2u));
        }
    }
    for (i = 0; i < FOES; i++) {
        const Foe *e = &s->foe[i];
        const int still = e->wait > 0.0f;
        const float pace = sqrtf(e->vx * e->vx + e->vz * e->vz);
        if (e->health <= 0.0f) {
            su_anim_stop(&g.imp[i], 0, 0.0f);
            su_anim_stop(&g.imp[i], 1, 0.0f);
            g.imp_yaw[i] = atan2f(s->x - e->x, s->z - e->z);
        } else {
            (void)su_anim_play(&g.imp[i], 0, &g.imp_clip[still ? IMP_WAIT : IMP_RUN], 0.15f, still ? 0.8f + 0.03f * (float)i : 0.5f + pace * 0.25f, SU_ANIM_LOOP);
            if (e->hurt > g.imp_hurt[i]) {
                (void)su_anim_play(&g.imp[i], 1, &g.imp_clip[IMP_HURT], 0.02f, 1.0f, SU_ANIM_RESTART);
            }
            g.imp_yaw[i] = turn_to(g.imp_yaw[i], atan2f(s->x - e->x, s->z - e->z), dt);
        }
        g.imp_hurt[i] = e->hurt;
        su_anim_update(&g.imp[i], dt);
    }
}

/* ---------- drawing ---------- */

/* Adds a model to the frame, posed by its player. */
static void put(SuRenderFrameDesc *f, const Model *m, const SuAnimPlayer *player, float x, float z, float yaw, float scale, float flash) {
    SuRenderObject *o = &g.objects[f->object_count];
    const SuVec3f up = {0, 1, 0};
    if (f->object_count == sizeof g.objects / sizeof g.objects[0]) {
        return;
    }
    memset(o, 0, sizeof *o);
    if (player != NULL) {
        if (f->skin_matrix_count + m->rig.skeleton.header->bind_count > sizeof g.palette / sizeof g.palette[0]) {
            return;
        }
        o->skin_offset = f->skin_matrix_count;
        o->skin_count = su_anim_player_palette(player, NULL, g.palette + f->skin_matrix_count);
        f->skin_matrix_count += o->skin_count;
    }
    o->pos = su_wpos((double)x, 0.0, (double)z);
    o->rot = su_quatf_axis_angle(up, yaw);
    o->scale = scale;
    o->tint[0] = 1.0f + 3.0f * flash;
    o->tint[1] = o->tint[2] = 1.0f + flash;
    o->tint[3] = 1.0f;
    o->emissive = 1.0f;
    o->model = m->gpu.model;
    f->object_count++;
}

static void shape(uint32_t mesh, float x, float y, float z, float scale, SuQuatf rot, float r, float gr, float b) {
    SuRenderInstance *p;
    if (g.shape_count == sizeof g.shapes / sizeof g.shapes[0]) {
        return;
    }
    p = &g.shapes[g.shape_count++];
    memset(p, 0, sizeof *p);
    p->pos[0] = x;
    p->pos[1] = y;
    p->pos[2] = z;
    p->scale = scale;
    p->rot[0] = rot.x;
    p->rot[1] = rot.y;
    p->rot[2] = rot.z;
    p->rot[3] = rot.w;
    p->color[0] = r;
    p->color[1] = gr;
    p->color[2] = b;
    p->color[3] = 1.0f;
    p->mesh = mesh;
}

static SuQuatf turned(float yaw) {
    SuVec3f up = {0, 1, 0};
    return su_quatf_axis_angle(up, yaw);
}

static void ring(SuHud *h, float x, float y, float radius, float thickness, uint32_t color, float part) {
    const uint32_t steps = 40;
    uint32_t i;
    for (i = 0; i < steps && (float)i < part * (float)steps; i++) {
        const float a = 2.0f * PI * (float)i / (float)steps, b = 2.0f * PI * (float)(i + 1u) / (float)steps;
        su_hud_line(h, x + sinf(a) * radius, y - cosf(a) * radius, x + sinf(b) * radius, y - cosf(b) * radius, thickness, color);
    }
}

static void disc(SuHud *h, float x, float y, float radius, uint32_t color) {
    const uint32_t rows = 40;
    uint32_t i;
    for (i = 0; i < rows; i++) {
        const float y0 = -1.0f + 2.0f * (float)i / (float)rows, m = y0 + 1.0f / (float)rows, w = sqrtf(1.0f - m * m) * radius;
        su_hud_rect(h, x - w, y + y0 * radius, 2.0f * w, 2.0f * radius / (float)rows, color);
    }
}

static void centered(SuHud *h, float x, float y, float scale, uint32_t color, const char *text) {
    float w, t;
    su_hud_measure(text, scale, &w, &t);
    (void)su_hud_text(h, x - w * 0.5f, y - t * 0.5f, scale, color, text);
}

static void to_the_left(SuHud *h, float x, float y, float scale, uint32_t color, const char *text) {
    float w, t;
    su_hud_measure(text, scale, &w, &t);
    (void)su_hud_text(h, x - w, y, scale, color, text);
}

static void button(SuHud *h, uint32_t id, const char *label, float ready, float px) {
    const SuTouchControlState *c = su_touch_state(&g.touch, id);
    const float x = c->center_x * px, y = c->center_y * px, r = c->radius * px;
    disc(h, x, y, r, c->down ? 0x90F0C080u : 0x50F0E0D0u);
    ring(h, x, y, r, r * 0.07f, ready >= 1.0f ? 0xE0FFFFFFu : 0xA0C0C0C0u, ready);
    centered(h, x, y, r / 16.0f, ready >= 1.0f ? 0xFFFFFFFFu : 0x90FFFFFFu, label);
    if (id == BLAST && c->down) {
        ring(h, c->knob_x * px, c->knob_y * px, r * 0.4f, r * 0.1f, 0xE040C0FFu, 1.0f);
    }
}

/* px: pixels per window coordinate; unit: pixels per 1/160 inch */
static void draw_hud(SuHud *h, const SuTouchScreen *screen, float px, float unit) {
    const Game *s = &g.game;
    const SuTouchControlState *stick = su_touch_state(&g.touch, STICK);
    const float left = (float)screen->safe_x * px, top = (float)screen->safe_y * px;
    const float right = left + (float)screen->safe_width * px, middle = h->width * 0.5f;
    const float text = unit * 1.6f;
    char line[96];
    if (stick->down) {
        disc(h, stick->center_x * px, stick->center_y * px, stick->radius * px, 0x30FFFFFFu);
        ring(h, stick->center_x * px, stick->center_y * px, stick->radius * px, 2.0f * unit, 0xA0FFFFFFu, 1.0f);
        disc(h, stick->knob_x * px, stick->knob_y * px, 22.0f * unit, 0xB0FFFFFFu);
    } else {
        ring(h, stick->center_x * px, stick->center_y * px, stick->radius * px, 2.0f * unit, 0x50FFFFFFu, 1.0f);
        disc(h, stick->center_x * px, stick->center_y * px, 22.0f * unit, 0x40FFFFFFu);
    }
    button(h, ATTACK, "ATK", 1.0f, px);
    button(h, DASH, "DASH", 1.0f - fmaxf(s->dash_wait, 0.0f) / 1.2f, px);
    button(h, BLAST, "BLAST", 1.0f - fmaxf(s->blast_wait, 0.0f) / 2.5f, px);
    su_hud_rect(h, left + 12 * unit, top + 12 * unit, 204 * unit, 16 * unit, 0xA0101010u);
    su_hud_rect(h, left + 14 * unit, top + 14 * unit, 200 * unit * s->health, 12 * unit, s->hurt > 0.0f ? 0xFF6060FFu : 0xFF50C850u);
    (void)su_hud_textf(h, left + 14 * unit, top + 34 * unit, text, 0xFFFFFFFFu, "Score %u   Best %u", s->score, g.save.best);
    snprintf(line, sizeof line, "Wave %u", s->wave);
    to_the_left(h, right - 12 * unit, top + 12 * unit, text, 0xFFFFFFFFu, line);
    snprintf(line, sizeof line, "%.1f ms  scale %.2f  heat %u  battery %d%%", (double)g.frame_ms, (double)g.render_scale,
             g.device.thermal, g.device.battery_percent);
    to_the_left(h, right - 12 * unit, top + 30 * unit, unit, 0xC0FFFFFFu, line);
    if (g.notice[0] != '\0') {
        (void)su_hud_text(h, left + 14 * unit, top + 54 * unit, unit, 0xC0FFFFFFu, g.notice);
    }
    if (g.paused || s->health <= 0.0f) {
        su_hud_rect(h, 0, 0, h->width, h->height, 0x90000000u);
        centered(h, middle, h->height * 0.38f, unit * 5.0f, 0xFFFFFFFFu, g.paused ? "PAUSED" : "DEFEATED");
        centered(h, middle, h->height * 0.55f, unit * 2.0f, 0xFFE0E0E0u,
                 g.paused ? "tap to go on, Back to leave" : "tap to try again");
    }
}

/* The game without models. */
static void simple_figures(const Game *s) {
    const float fast = s->swing > 0.0f ? s->swing / 0.28f : 0.0f, stride = sinf((float)s->walked * 4.0f) * 0.12f;
    uint32_t i;
    shape(SU_MESH_BOX, 0, -30.0f, 0, 60.0f, turned(0), 0.09f, 0.10f, 0.13f);
    for (i = 0; i < 24u; i++) {
        const float a = 2.0f * PI * (float)i / 24.0f;
        shape(SU_MESH_BOX, cosf(a) * (ARENA + 0.8f), 0.4f, sinf(a) * (ARENA + 0.8f), i % 3u == 0u ? 1.6f : 0.9f, turned(-a), 0.22f,
              0.20f, 0.26f);
    }
    if (s->health > 0.0f) {
        const float red = s->hurt > 0.4f ? 1.5f : 0.0f, sf = sinf(s->facing), cf = cosf(s->facing);
        const float arm = fast * 2.4f - 1.2f; /* the blade sweeps from one side to the other */
        const float bx = sinf(s->facing + arm), bz = cosf(s->facing + arm);
        shape(SU_MESH_BOX, s->x, 0.75f, s->z, 0.7f, turned(s->facing), 0.10f + red, 0.25f, 0.75f);
        shape(SU_MESH_SPHERE, s->x, 1.4f, s->z, 0.6f, turned(s->facing), 0.85f + red, 0.62f, 0.48f);
        shape(SU_MESH_BOX, s->x + cf * 0.18f + sf * stride, 0.2f, s->z - sf * 0.18f + cf * stride, 0.28f, turned(s->facing), 0.08f, 0.08f, 0.1f);
        shape(SU_MESH_BOX, s->x - cf * 0.18f - sf * stride, 0.2f, s->z + sf * 0.18f - cf * stride, 0.28f, turned(s->facing), 0.08f, 0.08f, 0.1f);
        for (i = 0; i < 6u; i++) {
            const float r = 0.6f + 0.24f * (float)i;
            shape(SU_MESH_BOX, s->x + bx * r, 0.85f, s->z + bz * r, 0.2f, turned(s->facing + arm), 0.8f, 0.85f, 0.9f);
        }
    }
    for (i = 0; i < FOES; i++) {
        const Foe *e = &s->foe[i];
        const float white = e->hurt > 0.0f ? 2.0f : 0.0f, hop = fabsf(sinf((e->x + e->z) * 2.0f)) * 0.15f;
        if (e->health > 0.0f) {
            const float yaw = atan2f(s->x - e->x, s->z - e->z);
            shape(SU_MESH_SPHERE, e->x, 0.5f + hop, e->z, 1.0f, turned(yaw), 0.65f + white, 0.12f + white, 0.10f + white);
            shape(SU_MESH_SPHERE, e->x + sinf(yaw + 0.35f) * 0.42f, 0.65f + hop, e->z + cosf(yaw + 0.35f) * 0.42f, 0.2f, turned(yaw), 1, 0.9f, 0.4f);
            shape(SU_MESH_SPHERE, e->x + sinf(yaw - 0.35f) * 0.42f, 0.65f + hop, e->z + cosf(yaw - 0.35f) * 0.42f, 0.2f, turned(yaw), 1, 0.9f, 0.4f);
        }
    }
}

static uint32_t draw(uint32_t width, uint32_t height, const SuTouchScreen *screen, float px, float dt) {
    static SuRenderFrameDesc f; /* large */
    static SuFxVertex glow[2048];
    const Game *s = &g.game;
    const SuVec3f right = {1, 0, 0}, up = {0, 1, 0};
    SuQuatf look;
    SuFxBuffer fx;
    SuHud hud;
    uint32_t i;
    float bump = s->shake * sinf((float)s->next_spark * 1.7f + s->shake * 60.0f);
    g.shape_count = 0;
    if (g.models) {
        animate(dt);
    } else {
        simple_figures(s);
    }
    memset(&f, 0, sizeof f);
    f.struct_size = sizeof f;
    if (g.models) {
        put(&f, &g.model[ARENA_MODEL], NULL, 0, 0, 0, 1.0f, 0.0f);
        put(&f, &g.model[HERO], &g.hero, s->x, s->z, g.hero_yaw, 1.0f, s->hurt > 0.5f ? 1.0f : 0.0f);
        for (i = 0; i < FOES; i++) {
            if (s->foe[i].health > 0.0f) {
                put(&f, &g.model[IMP], &g.imp[i], s->foe[i].x, s->foe[i].z, g.imp_yaw[i], 1.0f, s->foe[i].hurt > 0.08f ? 1.0f : 0.0f);
            }
        }
        f.objects = g.objects;
        f.skin_matrices = f.skin_matrix_count > 0u ? g.palette : NULL;
        f.shadow.flags = SU_SHADOW_ON;
        f.shadow.size = 1024;
        f.shadow.distance = 24.0f;
        f.shadow.strength = 0.8f;
    }
    look = su_quatf_mul(su_quatf_axis_angle(up, s->camera_yaw), su_quatf_axis_angle(right, -0.75f));
    f.camera.rot = look;
    f.camera.pos = su_wpos((double)s->x + 8.0 * sin((double)s->camera_yaw) + (double)bump, 8.2, (double)s->z + 8.0 * cos((double)s->camera_yaw));
    f.camera.fov_y = 0.78f;
    f.camera.near_z = 0.1f;
    f.light.sun_dir.x = -0.45f;
    f.light.sun_dir.y = -0.75f;
    f.light.sun_dir.z = -0.48f;
    f.light.up = up;
    f.light.sun_intensity = g.models ? 3.2f : 1.6f;
    f.light.sun_color.x = 1.0f;
    f.light.sun_color.y = 0.9f;
    f.light.sun_color.z = 0.75f;
    f.light.sky_zenith.x = 0.05f;
    f.light.sky_zenith.y = 0.08f;
    f.light.sky_zenith.z = 0.2f;
    f.light.sky_horizon.x = 0.3f;
    f.light.sky_horizon.y = 0.25f;
    f.light.sky_horizon.z = 0.4f;
    f.light.sky_nadir = f.light.sky_zenith;
    f.light.ambient = g.models ? 1.1f : 0.55f;
    f.light.exposure = 1.0f;
    f.post.flags = SU_POST_BLOOM;
    f.post.bloom_threshold = 1.2f;
    f.post.bloom_intensity = 0.35f;
    f.post.bloom_levels = 4;
    f.debug_instances = g.shapes;
    f.debug_instance_count = g.shape_count;
    memset(&fx, 0, sizeof fx);
    fx.v = glow;
    fx.cap = sizeof glow / sizeof glow[0];
    {
        const SuMat4f view = su_render_camera_view(&f.camera);
        for (i = 0; i < SPARKS + 1u; i++) {
            SuWorldPos at;
            float color[4], size;
            if (i < SPARKS) {
                const Spark *p = &s->spark[i];
                if (p->life <= 0.0f) {
                    continue;
                }
                at = su_wpos((double)p->pos.x, (double)p->pos.y, (double)p->pos.z);
                size = p->size * 2.0f;
                memcpy(color, p->color, sizeof p->color);
                color[3] = p->life < 0.3f ? p->life / 0.3f : 1.0f;
            } else {
                if (s->blast_life <= 0.0f) {
                    continue;
                }
                at = su_wpos((double)s->blast_x, 0.9, (double)s->blast_z);
                size = 1.4f;
                color[0] = 1.0f;
                color[1] = 2.5f;
                color[2] = 5.0f;
                color[3] = 1.0f;
            }
            su_fx_billboard(&fx, su_wpos_delta(at, f.camera.pos), size, 0.0f, color, view);
        }
    }
    f.fx = glow;
    f.fx_vertex_count = fx.count;
    su_hud_begin(&hud, g.hud_vertices, HUD_VERTICES, width, height);
    draw_hud(&hud, screen, px, screen->scale * px);
    f.hud = g.hud_vertices;
    f.hud_vertex_count = hud.count;
    return su_render_frame_ex(g.renderer, &f);
}

/* ---------- input ---------- */

/* A desktop's mouse is the first finger. */
static void mouse_as_finger(SuInputState *in) {
    static uint32_t held, serial = 1000000u;
    static int32_t from_x, from_y;
    const uint32_t down = in->mouse_buttons & SU_INPUT_MOUSE_LEFT;
    SuInputTouch *t = &in->touches[0];
    if (t->id != 0u || (!down && !held)) {
        return;
    }
    if (!held) {
        serial++;
        from_x = in->pointer_x;
        from_y = in->pointer_y;
    }
    t->id = serial;
    t->flags = (down ? SU_TOUCH_DOWN : SU_TOUCH_ENDED) | (!held ? SU_TOUCH_BEGAN : 0u);
    t->x = in->pointer_x;
    t->y = in->pointer_y;
    t->start_x = from_x;
    t->start_y = from_y;
    t->start_ns = t->changed_ns = in->sample_ns;
    held = down;
}

static float axis(int16_t v) {
    return fabsf((float)v) < 5000.0f ? 0.0f : (float)v / 32767.0f;
}

static Commands read_commands(void) {
    const SuInputPad *p = &g.input.pads[0];
    const SuTouchControlState *blast = su_touch_state(&g.touch, BLAST);
    static uint32_t before;
    Commands c = {0};
    c.move_x = axis(p->lx) + (float)(su_input_key_down(&g.input, 0x07) - su_input_key_down(&g.input, 0x04)); /* D, A */
    c.move_y = axis(p->ly) + (float)(su_input_key_down(&g.input, 0x1A) - su_input_key_down(&g.input, 0x16)); /* W, S */
    c.attack = (p->buttons & SU_PAD_A) != 0u || su_input_key_down(&g.input, 0x0D); /* J */
    c.dash = (p->buttons & ~before & SU_PAD_B) != 0u || su_input_key_down(&g.input, 0x2C); /* space */
    /* thrown when the finger lets go, or at once with a controller or key */
    c.blast = (blast->released && !blast->canceled) || (!blast->down && !blast->released && (p->buttons & ~before & SU_PAD_X) != 0u) ||
              su_input_key_down(&g.input, 0x0E); /* K */
    c.aim_x = blast->released ? blast->value_x : axis(p->rx);
    c.aim_y = blast->released ? blast->value_y : axis(p->ry);
    c.turn = -(float)g.input.mouse_dx * 0.005f;
    before = p->buttons;
    return c;
}

/* Runs the ticks that are due. The one-time commands belong to the first of them. */
static void play(uint32_t ticks, Commands c) {
    uint32_t i;
    if (g.paused || g.game.health <= 0.0f) {
        if (g.touch.gesture.tap != 0u || g.input.pads[0].buttons & SU_PAD_START) {
            if (!g.paused && g.game.over > 0.6f) {
                new_game(&g.game, g.game.seed);
                g.save.games++;
            }
            g.paused = 0;
        }
    }
    c.turn /= ticks != 0u ? (float)ticks : 1.0f;
    for (i = 0; i < ticks && !g.paused; i++) {
        const float health = g.game.health;
        tick(&g.game, &c);
        c.dash = c.blast = 0;
        if (g.game.score > g.save.best) {
            g.save.best = g.game.score;
        }
        if (health > 0.0f && g.game.health <= 0.0f) {
            (void)su_app_save(g.app, "progress.bin", &g.save, sizeof g.save);
        }
    }
}

/* ---------- running ---------- */

static void load_progress(void) {
    void *p;
    size_t n;
    if (su_app_load(g.app, "progress.bin", sizeof(Save), &p, &n) == SU_OK) {
        if (n == sizeof(Save) && ((const Save *)p)->version == 1u) {
            memcpy(&g.save, p, sizeof(Save));
        }
        su_app_free(p);
    }
    g.save.version = 1;
    su_app_log(g.app, SU_APP_LOG_INFO, "progress: best %u after %u games", g.save.best, g.save.games);
}

static void setup_audio(int device) {
    SuAudioMixerDesc md = {0};
    SuAudioDeviceInfo info;
    char message[256];
    md.struct_size = sizeof md;
    md.sample_rate = 48000;
    if (su_audio_mixer_create(&md, &g.mixer) != SU_OK) {
        return;
    }
    (void)su_audio_clip_tone(SU_AUDIO_WAVE_NOISE, 400.0f, 0.08f, 48000, 0, &g.hit);
    (void)su_audio_clip_tone(SU_AUDIO_WAVE_SAW, 110.0f, 0.35f, 48000, 0, &g.blast);
    (void)su_audio_clip_tone(SU_AUDIO_WAVE_SQUARE, 90.0f, 0.15f, 48000, 0, &g.hurt);
    (void)su_audio_clip_tone(SU_AUDIO_WAVE_NOISE, 200.0f, 0.04f, 48000, 0, &g.step);
    if (device) {
        if (su_audio_device_open(g.mixer, &g.audio, &info, message) == SU_OK) {
            su_app_log(g.app, SU_APP_LOG_INFO, "sound: %s, %u Hz", info.name, info.sample_rate);
        } else {
            su_app_log(g.app, SU_APP_LOG_WARN, "no sound: %s", message);
        }
    }
}

/* Lowers the scene's resolution when frames come late because of the GPU, or the phone is hot, and tries a higher one
 * after a good while, later each time it did not last. The GPU's time alone says little: a phone lowers the GPU's clock
 * until a frame just fits, so an easy scene can seem to fill the whole frame. */
static void keep_pace(float budget_ms) {
    const int late = g.frame_ms > budget_ms * 1.1f;
    SuRenderStats st;
    memset(&st, 0, sizeof st);
    if (su_render_stats(g.renderer, &st) != SU_OK) {
        return;
    }
    g.slow_frames = (late && st.gpu_ms > budget_ms * 0.8f) || g.device.thermal >= 2u ? g.slow_frames + 1u : 0u;
    g.quick_frames = !late && g.device.thermal == 0u ? g.quick_frames + 1u : 0u;
    if (g.slow_frames > 45u && g.render_scale > 0.5f) {
        g.render_scale -= 0.125f;
        g.patience = g.patience < 18000u ? g.patience * 2u : 36000u;
    } else if (g.quick_frames > g.patience && g.render_scale < 1.0f) {
        g.render_scale += 0.125f;
    } else {
        return;
    }
    g.slow_frames = g.quick_frames = 0u;
    (void)su_render_set_scale(g.renderer, g.render_scale);
    su_app_log(g.app, SU_APP_LOG_INFO, "render scale %.3f (GPU %.1f ms)", (double)g.render_scale, (double)st.gpu_ms);
}

/* The line of text from the address in notice.txt. */
static void ask_for_notice(void) {
    SuAppAsset file;
    SuHttpRequest r = {0};
    char url[256], message[256];
    size_t n;
    uint64_t id;
    if (su_app_asset_open(g.app, "notice.txt", &file) != SU_OK) {
        return;
    }
    n = file.len < sizeof url - 1u ? file.len : sizeof url - 1u;
    memcpy(url, file.bytes, n);
    url[n] = '\0';
    url[strcspn(url, " \r\n")] = '\0';
    su_app_asset_close(&file);
    r.struct_size = sizeof r;
    r.url = url;
    r.max_response = 65536;
    if (su_http_create(&g.http, message) != SU_OK) {
        su_app_log(g.app, SU_APP_LOG_WARN, "no HTTPS: %s", message);
    } else if (su_http_start(g.http, &r, &id) != SU_OK) {
        su_app_log(g.app, SU_APP_LOG_WARN, "notice.txt does not hold a usable address");
    }
}

static void take_notice(void) {
    SuHttpResult r;
    size_t i;
    while (g.http != NULL && su_http_poll(g.http, &r)) {
        su_app_log(g.app, SU_APP_LOG_INFO, "notice: %s, HTTP %u, %zu bytes of %s %s", su_status_name(r.status), r.http_status, r.body_len,
                   r.content_type, r.message);
        if (r.status == SU_OK && r.http_status == 200u) {
            for (i = 0; i < sizeof g.notice - 1u && i < r.body_len && r.body[i] >= 32u && r.body[i] < 127u; i++) {
                g.notice[i] = (char)r.body[i];
            }
        }
        su_http_result_free(&r);
    }
}

static int run_window(void) {
    SuWindowDesc wd = {0};
    SuRenderDesc rd = {0};
    SuRenderDeviceInfo gpu;
    SuWindowInfo info;
    SuWindowEvents ev;
    SuHostClock clock;
    char message[256], cache[1100];
    uint64_t before = 0, now, frames = 0, device_due = 0;
    SuAppPacer pacer = {0};
    uint32_t st;
    wd.struct_size = sizeof wd;
    wd.flags = SU_WINDOW_RESIZABLE | SU_WINDOW_LANDSCAPE;
#if defined(__ANDROID__)
    wd.flags |= SU_WINDOW_FULLSCREEN; /* no system bars over the game */
#endif
    wd.title = "Sutekh mobile demo";
    wd.width = 1280;
    wd.height = 590;
    if (su_window_create(&wd, &g.window, message) != SU_OK) {
        su_app_log(g.app, SU_APP_LOG_ERROR, "no window: %s", message);
        return 77;
    }
    rd.struct_size = sizeof rd;
    rd.flags = SU_RENDER_FLAG_TILE_PASS;
    rd.device_index = -1;
    snprintf(cache, sizeof cache, "%spipelines.bin", su_app_cache_dir(g.app));
    rd.pipeline_cache_path = cache;
    (void)su_window_render_desc(g.window, &rd);
    if (su_render_create(&rd, &g.renderer, message) != SU_OK) {
        su_app_log(g.app, SU_APP_LOG_ERROR, "no renderer: %s", message);
        return 77;
    }
    load_models();
    (void)su_render_device(g.renderer, &gpu);
    memset(&info, 0, sizeof info);
    (void)su_window_info(g.window, &info);
    su_app_log(g.app, SU_APP_LOG_INFO, "drawing with %s on %s, display %.0f Hz", gpu.name, info.video_driver, (double)info.refresh_rate);
    (void)su_window_set_frame_rate(g.window, 60.0f);
    (void)su_host_clock_init(&clock, TICKS, 8);
    for (;;) {
        SuTouchScreen screen;
        uint32_t ticks;
        (void)su_window_poll(g.window, &ev);
        if (ev.suspended) {
            /* the last moment that is certain to come */
            st = su_app_save(g.app, "progress.bin", &g.save, sizeof g.save);
            su_app_log(g.app, SU_APP_LOG_INFO, "to the background after %llu frames; saved: %s", (unsigned long long)frames, su_status_name(st));
            g.paused = 1;
        }
        if (ev.resumed) {
            su_app_log(g.app, SU_APP_LOG_INFO, "back on the screen");
            before = 0;
        }
        if (ev.low_memory) {
            su_app_log(g.app, SU_APP_LOG_WARN, "the system is short of memory");
        }
        if (ev.back != 0u) {
            if (g.paused) {
                break;
            }
            g.paused = 1;
        }
        if (ev.close_requested) {
            break;
        }
        st = su_window_follow(g.window, &ev, g.renderer);
        if (ev.surface_ready || ev.resized) {
            su_app_log(g.app, SU_APP_LOG_INFO, "surface %u x %u, safe %u,%u %u x %u, scale %.2f: %s", ev.width, ev.height, ev.safe_x,
                       ev.safe_y, ev.safe_width, ev.safe_height, (double)ev.display_scale, su_status_name(st));
        }
        (void)su_window_sample_input(g.window, &g.input);
        now = g.input.sample_ns;
        if (now >= device_due) {
            (void)su_app_device(g.app, &g.device);
            device_due = now + UINT64_C(10000000000);
        }
        if (st != SU_OK) {
            su_app_pace(&pacer, 20.0); /* nothing to draw to */
            continue;
        }
        memset(&screen, 0, sizeof screen);
        screen.width = (uint32_t)((float)ev.width / ev.pixel_density);
        screen.height = (uint32_t)((float)ev.height / ev.pixel_density);
        screen.safe_x = ev.safe_x;
        screen.safe_y = ev.safe_y;
        screen.safe_width = ev.safe_width;
        screen.safe_height = ev.safe_height;
        screen.scale = ev.display_scale;
        mouse_as_finger(&g.input);
        (void)su_touch_update(&g.touch, &screen, NULL, 0, &g.input, 0);
        ticks = before != 0u ? su_host_clock_advance(&clock, now - before, NULL) : 0u;
        if (before != 0u && !g.paused) {
            g.frame_ms += ((float)(now - before) / 1e6f - g.frame_ms) * 0.05f;
        }
        before = now;
        play(ticks, read_commands());
        if (g.buzz) {
            (void)su_window_vibrate(g.window, 0.6f, 60);
            (void)su_window_pad_rumble(g.window, 0, 0.5f, 0.3f, 120);
            g.buzz = 0;
        }
        if (g.mixer != NULL) {
            su_audio_update(g.mixer);
        }
        st = draw(ev.width, ev.height, &screen, ev.pixel_density, g.paused ? 0.0f : (float)ticks * DT);
        if (st != SU_OK && st != SU_E_RESOURCE_LIMIT) {
            su_app_log(g.app, SU_APP_LOG_ERROR, "frame: %s (%s)", su_status_name(st), su_render_last_error(g.renderer));
            break;
        }
        frames++;
        take_notice();
        if (!g.paused) {
            keep_pace(1000.0f / (g.device.power_save ? 30.0f : 60.0f));
        }
        if (g.device.power_save || g.paused) {
            su_app_pace(&pacer, 30.0);
        }
        if (frames % 600u == 0u) {
            su_app_log(g.app, SU_APP_LOG_INFO, "frame %llu: %.1f ms, wave %u, score %u", (unsigned long long)frames, (double)g.frame_ms,
                       g.game.wave, g.game.score);
        }
    }
    (void)su_app_save(g.app, "progress.bin", &g.save, sizeof g.save);
    su_app_log(g.app, SU_APP_LOG_INFO, "leaving after %llu frames", (unsigned long long)frames);
    return 0;
}

/* ---------- playing itself ---------- */

static void finger(uint32_t device, uint32_t code, float x, float y, uint64_t ns) {
    SuInputEvent e = {0};
    e.type = SU_INPUT_EV_TOUCH;
    e.device = device;
    e.code = code;
    e.x = (int32_t)lrintf(x);
    e.y = (int32_t)lrintf(y);
    e.time_ns = ns;
    (void)su_input_state_apply(&g.input, &e);
}

static int run_offscreen(const char *path, uint32_t frames, uint32_t width, uint32_t height, int need_models) {
    SuRenderDesc rd = {0};
    SuTouchScreen screen = {0};
    SuInputState live;
    char message[256];
    uint8_t *image;
    uint64_t ns = 1000000000u;
    uint32_t i, tick_no = 0;
    const float unit = (float)height / 400.0f;
    int down = 0, bad = 0;
    rd.struct_size = sizeof rd;
    rd.flags = SU_RENDER_FLAG_TILE_PASS;
    rd.width = width;
    rd.height = height;
    rd.device_index = -1;
    if (su_render_create(&rd, &g.renderer, message) != SU_OK) {
        printf("SKIP: no renderer: %s\n", message);
        return 77;
    }
    load_models();
    screen.width = screen.safe_width = width;
    screen.height = screen.safe_height = height;
    screen.scale = unit;
    memset(&live, 0, sizeof live);
    for (i = 0; i < frames; i++, tick_no++) {
        /* walk in changing directions; hit; every 2 s dash; every 3 s aim a blast; now and then look around */
        const float a = (float)i * 0.021f, sx = 0.2f * (float)width, sy = 0.7f * (float)height;
        const float bx = (float)width - 76.0f * unit, by = (float)height - 72.0f * unit;
        ns += 1000000000u / TICKS;
        g.input = live;
        finger(0, down ? SU_INPUT_TOUCH_MOVE : SU_INPUT_TOUCH_DOWN, sx + (down ? cosf(a) * 60.0f * unit : 0.0f), sy + (down ? sinf(a) * 60.0f * unit : 0.0f), ns);
        down = 1;
        if (i % 24u == 6u || i % 24u == 12u) {
            finger(1, i % 24u == 6u ? SU_INPUT_TOUCH_DOWN : SU_INPUT_TOUCH_UP, bx, by, ns);
        }
        if (i % 120u == 30u || i % 120u == 34u) {
            finger(2, i % 120u == 30u ? SU_INPUT_TOUCH_DOWN : SU_INPUT_TOUCH_UP, (float)width - 168.0f * unit, (float)height - 48.0f * unit, ns);
        }
        if (i % 180u >= 60u && i % 180u <= 80u) {
            const float k = (float)(i % 180u - 60u) / 20.0f;
            finger(3, i % 180u == 60u ? SU_INPUT_TOUCH_DOWN : i % 180u == 80u ? SU_INPUT_TOUCH_UP : SU_INPUT_TOUCH_MOVE,
                   (float)width - (150.0f + 28.0f * k) * unit, (float)height - (128.0f + 10.0f * k) * unit, ns);
        }
        if (i % 200u >= 100u && i % 200u <= 130u) {
            finger(4, i % 200u == 100u ? SU_INPUT_TOUCH_DOWN : i % 200u == 130u ? SU_INPUT_TOUCH_UP : SU_INPUT_TOUCH_MOVE,
                   0.6f * (float)width + (float)(i % 200u - 100u) * 2.0f * unit, 0.3f * (float)height, ns);
        }
        live = g.input;
        (void)su_input_state_take(&live, ns, &g.input);
        (void)su_touch_update(&g.touch, &screen, NULL, 0, &g.input, 0);
        play(1, read_commands());
        if (g.game.health <= 0.0f) {
            g.game.health = 1.0f; /* the script has no eyes */
        }
        g.buzz = 0;
        if (draw(width, height, &screen, 1.0f, DT) != SU_OK) {
            printf("frame %u: %s\n", i, su_render_last_error(g.renderer));
            return 1;
        }
    }
    printf("%u frames: walked %.0f, %u swings, %u dashes, %u blasts, %u felled, wave %u, score %u, turned %.2f\n", frames,
           g.game.walked, g.game.swings, g.game.dashes, g.game.blasts, g.game.felled, g.game.wave, g.game.score, (double)g.game.camera_yaw);
    if (frames >= 600u) {
        bad = g.game.walked < 20.0 || g.game.swings < frames / 40u || g.game.dashes < 3u || g.game.blasts < 3u || g.game.felled == 0u ||
              g.game.camera_yaw == 0.0f;
        if (bad) {
            printf("FAIL: the scripted fingers did not do what they should\n");
        }
    }
    if (g.models) {
        for (i = 0; i < MODELS; i++) {
            if (su_render_pak_state(g.renderer, &g.model[i].gpu) != SU_RENDER_STATE_READY) {
                printf("FAIL: model %u did not reach the GPU: %s\n", i, su_render_last_error(g.renderer));
                bad = 1;
            }
        }
        printf("%u footsteps\n", g.steps);
        if (frames >= 600u && (g.steps < frames / 40u || g.steps > frames / 6u)) {
            printf("FAIL: the hero's feet do not keep time\n");
            bad = 1;
        }
    } else if (need_models) {
        printf("FAIL: the models are missing\n");
        bad = 1;
    }
    image = malloc((size_t)width * height * 4u);
    if (image == NULL || su_render_readback(g.renderer, image, (size_t)width * height * 4u) != SU_OK ||
        su_render_write_ppm(path, image, width, height) != SU_OK) {
        printf("FAIL: the picture could not be written\n");
        bad = 1;
    }
    free(image);
    return bad;
}

SU_APP_MAIN(argc, argv) {
    const char *offscreen = NULL;
    unsigned frames = 900, width = 1200, height = 540;
    SuAppDesc ad = {0};
    char message[256];
    int i, code, need_models = 0;
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--offscreen") == 0 && i + 1 < argc) {
            offscreen = argv[++i];
        } else if (strcmp(argv[i], "--models") == 0) {
            need_models = 1;
        } else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc && sscanf(argv[i + 1], "%u", &frames) == 1) {
            i++;
        } else if (strcmp(argv[i], "--size") == 0 && i + 1 < argc && sscanf(argv[i + 1], "%ux%u", &width, &height) == 2) {
            i++;
        } else {
            fprintf(stderr, "usage: mobile_demo [--offscreen FILE.ppm [--frames N] [--size WxH] [--models]]\n");
            return 2;
        }
    }
    memset(&g, 0, sizeof g); /* Android can start the program again in the same process */
    ad.struct_size = sizeof ad;
    ad.organisation = "Sutekh";
    ad.name = "mobile-demo";
    ad.flags = SU_APP_LOG_STDIO;
#if defined(SU_DEMO_ASSETS)
    ad.asset_dir = SU_DEMO_ASSETS; /* where the build put them */
#endif
    if (su_app_create(&ad, &g.app, message) != SU_OK) {
        fprintf(stderr, "mobile_demo: %s\n", message);
        return 1;
    }
    g.render_scale = 1.0f;
    g.patience = 600u;
    (void)su_app_device(g.app, &g.device);
    su_app_log(g.app, SU_APP_LOG_INFO, "%s, %s, %s, %u CPUs, %llu MiB, battery %d%%, heat %u, network %u", g.device.model, g.device.os,
               g.device.locale, g.device.cpu_count, (unsigned long long)(g.device.memory_total >> 20), g.device.battery_percent,
               g.device.thermal, g.device.network);
    if (su_touch_init(&g.touch, CONTROLS, sizeof CONTROLS / sizeof CONTROLS[0]) != SU_OK) {
        su_app_log(g.app, SU_APP_LOG_ERROR, "the controls are not valid");
        return 1;
    }
    new_game(&g.game, 20260101u);
    if (offscreen != NULL) {
        code = run_offscreen(offscreen, frames, width, height, need_models);
    } else {
        load_progress();
        setup_audio(1);
        ask_for_notice();
        code = run_window();
    }
    su_http_destroy(g.http);
    su_audio_device_close(g.audio);
    su_audio_mixer_destroy(g.mixer);
    su_audio_clip_free(g.hit);
    su_audio_clip_free(g.blast);
    su_audio_clip_free(g.hurt);
    su_audio_clip_free(g.step);
    close_models();
    su_window_destroy(g.window);
    su_app_destroy(g.app);
    return code;
}
