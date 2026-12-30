/* Sutekh on-screen controls (generation 1): thumb sticks, buttons and a camera area for touch screens, plus the usual
 * gestures and a pointer for menus.
 *
 * Controls read the touch contacts of an input sample (SuInputState.touches) and write what they mean back into the
 * same sample: sticks and buttons become a gamepad, the camera area becomes mouse motion, and a finger that touches no
 * control becomes the pointer with its left button. The input map (sutekh/input.h) and everything behind it, the
 * per-tick records, replays and the network, work as with a controller in the hand, and one game runs on all of them.
 *
 *   su_window_sample_input(window, &state);
 *   su_touch_update(&touch, &screen, ui_rects, ui_count, &state, 0);   // gamepad 0
 *   su_input_mapper_tick(&mapper, &state, tick, &record);
 *
 * Lengths of controls are in units: 1/160 inch on Android (density-independent pixels), whatever the screen's
 * resolution, turned into window coordinates by SuTouchScreen.scale. A finger tip covers about 48 units.
 *
 * Library: su_input (static, portable). No allocation. Presentation side: floating point, never simulation state. */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#ifndef SUTEKH_TOUCH_H
#define SUTEKH_TOUCH_H

#include "sutekh/input.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SU_TOUCH_MAX_CONTROLS 24u

/* SuTouchControl.kind */
#define SU_TOUCH_STICK 1u   /* a thumb stick: gives value and drives `stick` of the gamepad */
#define SU_TOUCH_BUTTON 2u  /* presses pad_buttons while held; with SU_TOUCH_AIM dragging it also gives value */
#define SU_TOUCH_LOOK 3u    /* an area without a look of its own: dragging in it is mouse motion (the camera) */

/* SuTouchControl.flags */
#define SU_TOUCH_FLOATING 0x1u  /* STICK: the stick appears under the finger, anywhere in `area` */
#define SU_TOUCH_FOLLOW 0x2u    /* STICK: a finger that moves past the edge pulls the stick along */
#define SU_TOUCH_AIM 0x4u       /* BUTTON: drag to aim (a skill shot): value and `stick` follow the finger, and the
                                 * update that reports `released` still has the last value */
#define SU_TOUCH_DISABLED 0x8u  /* not there: ignores touches (a skill not learned yet) */

/* SuTouchControl.corner: the corner of the safe area that x and y are measured from, towards the middle */
#define SU_TOUCH_LEFT_BOTTOM 0u
#define SU_TOUCH_RIGHT_BOTTOM 1u
#define SU_TOUCH_LEFT_TOP 2u
#define SU_TOUCH_RIGHT_TOP 3u

/* SuTouchControl.stick */
#define SU_TOUCH_NO_STICK 0u
#define SU_TOUCH_LEFT_STICK 1u
#define SU_TOUCH_RIGHT_STICK 2u

typedef struct SuTouchControl {
    uint32_t id;           /* unique, nonzero */
    uint32_t kind;
    uint32_t flags;
    uint32_t corner;
    float x, y;            /* centre, in units from the corner */
    float radius;          /* units. BUTTON: the size a finger must hit (8 more units still count). STICK and AIM: the
                            * way to full deflection */
    float area[4];         /* STICK with FLOATING, and LOOK: x, y, width, height as fractions of the window; touches that
                            * begin there and on no button belong to it */
    uint32_t pad_buttons;  /* BUTTON: SU_PAD_* */
    uint32_t stick;        /* STICK, AIM */
    float gain;            /* LOOK: mouse counts per unit of motion; 0 = 1 */
} SuTouchControl;

typedef struct SuTouchScreen {
    uint32_t width, height;            /* the window, in window coordinates */
    uint32_t safe_x, safe_y;           /* the part free of camera holes, round corners and system bars */
    uint32_t safe_width, safe_height;  /* 0: the whole window */
    float scale;                       /* window coordinates per unit (SuWindowEvents.display_scale); 0 = 1 */
} SuTouchScreen;

typedef struct SuTouchRect {
    float x, y, width, height;         /* window coordinates */
} SuTouchRect;

typedef struct SuTouchControlState {
    uint32_t touch;              /* SuInputTouch.id of the finger that holds it, or 0 */
    uint32_t down;               /* 1 while held */
    uint32_t pressed, released;  /* 1 only in the update in which it happened */
    uint32_t canceled;           /* with released: the system or su_touch_cancel ended it; do not act on it */
    float center_x, center_y;    /* where it is, in window coordinates (a floating stick: where the finger landed) */
    float knob_x, knob_y;        /* the stick's knob or the aim point; the centre at rest */
    float radius;                /* window coordinates */
    float value_x, value_y;      /* -1..1, length at most 1, +y up */
    uint64_t down_ns;            /* when it was last pressed */
} SuTouchControlState;

#define SU_TOUCH_SWIPE_LEFT 1u
#define SU_TOUCH_SWIPE_RIGHT 2u
#define SU_TOUCH_SWIPE_UP 3u
#define SU_TOUCH_SWIPE_DOWN 4u

/* What fingers on no control and on none of the ui rectangles did in this update. */
typedef struct SuTouchGesture {
    uint32_t tap;                /* 1: a short touch at x, y; 2: the second one there (a double tap) */
    uint32_t hold;               /* 1, once: a finger has rested at x, y for half a second (no tap follows) */
    uint32_t swipe;              /* SU_TOUCH_SWIPE_*: a quick stroke that ended now */
    float x, y;
    float drag_x, drag_y;        /* motion of a single finger past the tap distance, window coordinates */
    float pinch;                 /* two fingers: their distance now over their distance before; 1 without them */
    float pinch_x, pinch_y;      /* the point between them */
} SuTouchGesture;

typedef struct SuTouch {
    SuTouchControl control[SU_TOUCH_MAX_CONTROLS];
    SuTouchControlState state[SU_TOUCH_MAX_CONTROLS];
    uint32_t count;
    SuTouchGesture gesture;
    /* internal */
    float last_x[SU_TOUCH_MAX_CONTROLS], last_y[SU_TOUCH_MAX_CONTROLS];
    uint32_t cancel[SU_TOUCH_MAX_CONTROLS];
    double rem_x, rem_y;
    uint32_t ui[SU_INPUT_MAX_TOUCHES];      /* contacts that began on a ui rectangle */
    uint32_t pointer, pointer_phase;
    int32_t pointer_x, pointer_y;
    uint32_t free_touch, moved, held;       /* the single finger of tap, hold, swipe and drag */
    float free_x, free_y;
    float pinch_distance;
    uint32_t pinch_a, pinch_b;
    float tap_x, tap_y;
    uint64_t tap_ns;
    uint32_t packet;
    uint32_t last_seen;                     /* newest contact looked at */
} SuTouch;

/* Copies the controls; count 0 is allowed (pointer and gestures only). SU_E_INVALID_ARGUMENT for a zero or repeated id,
 * an unknown kind, corner, stick, flag or pad button, a size that is not finite and positive, or an area outside 0..1. */
SU_INPUT_API uint32_t su_touch_init(SuTouch *t, const SuTouchControl *controls, uint32_t count);

/* One sample: finds what every contact means and writes it into state.
 *   - sticks and buttons into state->pads[pad], which becomes connected; a real controller in that slot keeps working.
 *     A button stays pressed for at least 50 ms, so that a simulation of 20 ticks per second or more sees every tap;
 *   - LOOK motion into mouse_dx and mouse_dy;
 *   - the first finger on no control into pointer_x, pointer_y and the left mouse button, down and up in separate
 *     updates; after that pointer_inside is 0, since a touch screen has no hover.
 * A touch that begins inside one of the ui rectangles (menus, windows; NULL for none) goes to the pointer and never to a
 * control. pad SU_INPUT_MAX_PADS writes no gamepad. SU_E_INVALID_ARGUMENT for a missing argument or an empty window. */
SU_INPUT_API uint32_t su_touch_update(SuTouch *t, const SuTouchScreen *screen, const SuTouchRect *ui, uint32_t ui_count,
                                      SuInputState *state, uint32_t pad);

/* The state after the last update, or NULL for an unknown id. */
SU_INPUT_API const SuTouchControlState *su_touch_state(const SuTouch *t, uint32_t id);
/* Shows or hides a control (SU_TOUCH_DISABLED); hiding one that is held releases it as canceled in the next update. */
SU_INPUT_API uint32_t su_touch_enable(SuTouch *t, uint32_t id, int enabled);
/* The control will report its release as canceled (the player dragged a skill back onto its cancel mark). */
SU_INPUT_API uint32_t su_touch_cancel(SuTouch *t, uint32_t id, int cancel);

#ifdef __cplusplus
}
#endif

#endif
