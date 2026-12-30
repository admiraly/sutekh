/* SDL3 event translation of the Linux window backend (src/platform/window_sdl3.c, su_window_sdl3_translate) with
 * synthetic SDL events built from the pinned SDL3 headers: no SDL library and no display are needed. Covers keys
 * (SDL scancodes are HID usages), mouse motion and wheel with carried fractions (nothing lost or invented), the
 * physical wheel direction under "natural" scrolling, mouse buttons, focus, gamepad slot assignment and removal,
 * the stick y flip to XInput's +up, trigger scaling, unmapped buttons; and that a state built from SDL events
 * gives the same record as the equivalent Win32 state through the shipped default map.
 *
 * Usage: test_window_events   (run from the repository root: it reads examples/input/default_map.json) */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#define _POSIX_C_SOURCE 200809L
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_events.h>

#include "platform/su_window_sdl3_int.h"
#include "sutekh/window.h"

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

static SuSdlTranslate g_t;
static SuInputEvent g_out[SU_SDL_MAX_EVENTS_PER_SDL_EVENT];

static uint32_t tr(const SDL_Event *e) {
    return su_window_sdl3_translate(&g_t, e, 42u, g_out, NULL);
}

static SDL_Event key(SDL_Scancode sc, int down) {
    SDL_Event e;
    memset(&e, 0, sizeof e);
    e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    e.key.scancode = sc;
    e.key.down = down != 0;
    return e;
}

static SDL_Event mmove_abs(float px, float py, float xrel, float yrel) {
    SDL_Event e;
    memset(&e, 0, sizeof e);
    e.type = SDL_EVENT_MOUSE_MOTION;
    e.motion.x = px;
    e.motion.y = py;
    e.motion.xrel = xrel;
    e.motion.yrel = yrel;
    return e;
}

static SDL_Event mmove(float x, float y) {
    return mmove_abs(0.0f, 0.0f, x, y);
}

static SDL_Event wheel(float y, int flipped) {
    SDL_Event e;
    memset(&e, 0, sizeof e);
    e.type = SDL_EVENT_MOUSE_WHEEL;
    e.wheel.y = y;
    e.wheel.direction = flipped ? SDL_MOUSEWHEEL_FLIPPED : SDL_MOUSEWHEEL_NORMAL;
    return e;
}

static SDL_Event pad_dev(Uint32 type, SDL_JoystickID id) {
    SDL_Event e;
    memset(&e, 0, sizeof e);
    e.type = type;
    e.gdevice.which = id;
    return e;
}

static SDL_Event pad_axis(SDL_JoystickID id, SDL_GamepadAxis axis, Sint16 v) {
    SDL_Event e;
    memset(&e, 0, sizeof e);
    e.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
    e.gaxis.which = id;
    e.gaxis.axis = (Uint8)axis;
    e.gaxis.value = v;
    return e;
}

static SDL_Event pad_button(SDL_JoystickID id, SDL_GamepadButton b, int down) {
    SDL_Event e;
    memset(&e, 0, sizeof e);
    e.type = down ? SDL_EVENT_GAMEPAD_BUTTON_DOWN : SDL_EVENT_GAMEPAD_BUTTON_UP;
    e.gbutton.which = id;
    e.gbutton.button = (Uint8)b;
    e.gbutton.down = down != 0;
    return e;
}

static void test_keys_mouse(void) {
    SDL_Event e;
    int64_t sum = 0;
    uint32_t i;
    memset(&g_t, 0, sizeof g_t);
    e = key(SDL_SCANCODE_W, 1);
    CHECK(tr(&e) == 1u && g_out[0].type == SU_INPUT_EV_KEY && g_out[0].code == 0x1Au && g_out[0].value == 1 &&
          g_out[0].time_ns == 42u);
    CHECK(su_input_key_from_hid(g_out[0].code) == SU_KEY_W);
    e = key(SDL_SCANCODE_RALT, 0);
    CHECK(tr(&e) == 1u && su_input_key_from_hid(g_out[0].code) == SU_KEY_RALT && g_out[0].value == 0);

    /* fractions carry: 0.25 x 3 -> POS only, then POS + MOTION(1, 0) at the fourth */
    e = mmove(0.25f, 0.0f);
    CHECK(tr(&e) == 1u && g_out[0].type == SU_INPUT_EV_MOUSE_POS && g_out[0].value == 1);
    CHECK(tr(&e) == 1u && g_out[0].type == SU_INPUT_EV_MOUSE_POS);
    CHECK(tr(&e) == 1u && g_out[0].type == SU_INPUT_EV_MOUSE_POS);
    CHECK(tr(&e) == 2u && g_out[0].type == SU_INPUT_EV_MOUSE_POS && g_out[1].type == SU_INPUT_EV_MOUSE_MOTION &&
          g_out[1].x == 1 && g_out[1].y == 0);
    e = mmove(-0.5f, 3.0f); /* truncated: 0, remainder -0.5 */
    CHECK(tr(&e) == 2u && g_out[1].type == SU_INPUT_EV_MOUSE_MOTION && g_out[1].x == 0 && g_out[1].y == 3);
    e = mmove(-0.75f, 0.0f); /* -1.25: -1, remainder -0.25 */
    CHECK(tr(&e) == 2u && g_out[1].type == SU_INPUT_EV_MOUSE_MOTION && g_out[1].x == -1 && g_out[1].y == 0);
    e = mmove(0.25f, 0.0f); /* back to 0: POS only */
    CHECK(tr(&e) == 1u && g_out[0].type == SU_INPUT_EV_MOUSE_POS);
    /* conservation over many exact binary fractions: emitted + carried remainder = sum of inputs, exactly */
    memset(&g_t, 0, sizeof g_t);
    for (i = 0; i < 1000u; i++) {
        float v = (float)((int)(i % 7u) - 3) * 0.375f; /* -1.125 .. 1.125 */
        uint32_t m;
        e = mmove(v, 0.0f);
        m = tr(&e);
        if (m == 2u) {
            sum += g_out[1].x;
        } else {
            CHECK(m == 1u && g_out[0].type == SU_INPUT_EV_MOUSE_POS);
        }
    }
    {
        double total = 0.0;
        for (i = 0; i < 1000u; i++) {
            total += (double)((int)(i % 7u) - 3) * 0.375;
        }
        CHECK(total - (double)sum == g_t.rem_x && g_t.rem_x > -1.0 && g_t.rem_x < 1.0);
    }

    /* absolute pointer coordinates: rounding, clamping, enter/leave */
    memset(&g_t, 0, sizeof g_t);
    memset(&e, 0, sizeof e);
    e.type = SDL_EVENT_WINDOW_MOUSE_ENTER;
    CHECK(tr(&e) == 0u); /* no fabricated valid (0, 0) on first enter */
    e.type = SDL_EVENT_WINDOW_MOUSE_LEAVE;
    CHECK(tr(&e) == 1u && g_out[0].value == 0);
    e = mmove_abs(123.6f, -12.4f, 0.0f, 0.0f);
    CHECK(tr(&e) == 1u && g_out[0].type == SU_INPUT_EV_MOUSE_POS && g_out[0].value == 1 && g_out[0].x == 124 &&
          g_out[0].y == -12);
    memset(&e, 0, sizeof e);
    e.type = SDL_EVENT_WINDOW_MOUSE_LEAVE;
    CHECK(tr(&e) == 1u && g_out[0].type == SU_INPUT_EV_MOUSE_POS && g_out[0].value == 0 && g_out[0].x == 124 &&
          g_out[0].y == -12);
    e.type = SDL_EVENT_WINDOW_MOUSE_ENTER;
    CHECK(tr(&e) == 1u && g_out[0].type == SU_INPUT_EV_MOUSE_POS && g_out[0].value == 1 && g_out[0].x == 124 &&
          g_out[0].y == -12);
    e = mmove_abs(NAN, INFINITY, 0.0f, 0.0f);
    CHECK(tr(&e) == 1u && g_out[0].type == SU_INPUT_EV_MOUSE_POS && g_out[0].x == 0 && g_out[0].y == 0);
    e = mmove_abs(1e20f, -1e20f, 0.0f, 0.0f);
    CHECK(tr(&e) == 1u && g_out[0].type == SU_INPUT_EV_MOUSE_POS && g_out[0].x == INT32_MAX &&
          g_out[0].y == INT32_MIN);

    /* Auto-captured drags can deliver motion beyond the logical client bounds. */
    g_t.window_width = 320;
    g_t.window_height = 200;
    e = mmove_abs(-0.1f, 50.0f, -1.0f, 0.0f);
    CHECK(tr(&e) == 2u && g_out[0].value == 0 && g_out[1].x == -1);
    e = mmove_abs(320.0f, 50.0f, 0.0f, 0.0f);
    CHECK(tr(&e) == 1u && g_out[0].value == 0);
    e = mmove_abs(319.9f, 199.9f, 0.0f, 0.0f);
    CHECK(tr(&e) == 1u && g_out[0].value == 1);

    /* wheel: 120 per notch, physical direction */
    memset(&g_t, 0, sizeof g_t);
    e = wheel(1.0f, 0);
    CHECK(tr(&e) == 1u && g_out[0].type == SU_INPUT_EV_WHEEL && g_out[0].value == 120);
    e = wheel(1.0f, 1);
    CHECK(tr(&e) == 1u && g_out[0].value == -120);
    e = wheel(0.5f, 0);
    CHECK(tr(&e) == 1u && g_out[0].value == 60);
    e = wheel(0.004f, 0); /* 0.48 of a 120th: carried */
    CHECK(tr(&e) == 0u);
    e = wheel(0.005f, 0); /* 0.48 + 0.6 = 1.08 */
    CHECK(tr(&e) == 1u && g_out[0].value == 1);

    /* buttons */
    memset(&e, 0, sizeof e);
    e.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    e.button.button = SDL_BUTTON_X2;
    e.button.down = true;
    CHECK(tr(&e) == 1u && g_out[0].type == SU_INPUT_EV_MOUSE_BUTTON && g_out[0].code == SU_INPUT_MOUSE_X2 &&
          g_out[0].value == 1);
    e.button.button = SDL_BUTTON_MIDDLE;
    e.type = SDL_EVENT_MOUSE_BUTTON_UP;
    e.button.down = false;
    CHECK(tr(&e) == 1u && g_out[0].code == SU_INPUT_MOUSE_MIDDLE && g_out[0].value == 0);
    e.button.button = 9;
    CHECK(tr(&e) == 0u);

    /* focus */
    memset(&e, 0, sizeof e);
    e.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    CHECK(tr(&e) == 1u && g_out[0].type == SU_INPUT_EV_FOCUS && g_out[0].value == 0);
    e.type = SDL_EVENT_WINDOW_FOCUS_GAINED;
    CHECK(tr(&e) == 1u && g_out[0].value == 1);
    /* events without input meaning */
    e.type = SDL_EVENT_WINDOW_RESIZED;
    CHECK(tr(&e) == 0u);
    CHECK(su_window_sdl3_translate(NULL, &e, 0, g_out, NULL) == 0u);
}

static SDL_Event finger(Uint32 type, SDL_FingerID id, float x, float y) {
    SDL_Event e;
    memset(&e, 0, sizeof e);
    e.type = type;
    e.tfinger.fingerID = id;
    e.tfinger.x = x;
    e.tfinger.y = y;
    return e;
}

static void test_fingers(void) {
    SDL_Event e;
    SuInputState st;
    uint32_t i;
    memset(&g_t, 0, sizeof g_t);
    g_t.window_width = 2400;
    g_t.window_height = 1080;
    /* window coordinates, and the number stays the finger's while it is down */
    e = finger(SDL_EVENT_FINGER_DOWN, 71u, 0.25f, 0.5f);
    CHECK(tr(&e) == 1u && g_out[0].type == SU_INPUT_EV_TOUCH && g_out[0].device == 0u &&
          g_out[0].code == SU_INPUT_TOUCH_DOWN && g_out[0].x == 600 && g_out[0].y == 540 && g_out[0].time_ns == 42u);
    e = finger(SDL_EVENT_FINGER_DOWN, 9u, 1.0f, 0.0f);
    CHECK(tr(&e) == 1u && g_out[0].device == 1u && g_out[0].x == 2400 && g_out[0].y == 0);
    e = finger(SDL_EVENT_FINGER_MOTION, 71u, 0.5f, 0.5f);
    CHECK(tr(&e) == 1u && g_out[0].device == 0u && g_out[0].code == SU_INPUT_TOUCH_MOVE && g_out[0].x == 1200);
    e = finger(SDL_EVENT_FINGER_UP, 71u, 0.5f, 0.25f);
    CHECK(tr(&e) == 1u && g_out[0].device == 0u && g_out[0].code == SU_INPUT_TOUCH_UP && g_out[0].y == 270);
    CHECK(tr(&e) == 0u); /* already up */
    e = finger(SDL_EVENT_FINGER_MOTION, 71u, 0.1f, 0.1f);
    CHECK(tr(&e) == 0u); /* never went down */
    e = finger(SDL_EVENT_FINGER_DOWN, 72u, 0.0f, 0.0f);
    CHECK(tr(&e) == 1u && g_out[0].device == 0u); /* the free number */
    e = finger(SDL_EVENT_FINGER_CANCELED, 9u, 0.0f, 0.0f);
    CHECK(tr(&e) == 1u && g_out[0].device == 1u && g_out[0].code == SU_INPUT_TOUCH_CANCEL);
    /* ten fingers, not eleven; id 0 is no finger */
    memset(&g_t, 0, sizeof g_t);
    for (i = 0; i < SU_INPUT_MAX_TOUCHES; i++) {
        e = finger(SDL_EVENT_FINGER_DOWN, 100u + i, 0.0f, 0.0f);
        CHECK(tr(&e) == 1u && g_out[0].device == i);
    }
    e = finger(SDL_EVENT_FINGER_DOWN, 200u, 0.0f, 0.0f);
    CHECK(tr(&e) == 0u);
    e = finger(SDL_EVENT_FINGER_DOWN, 0u, 0.0f, 0.0f);
    CHECK(tr(&e) == 0u);
    /* losing the focus frees every number and cancels what the state holds */
    memset(&g_t, 0, sizeof g_t);
    g_t.window_width = g_t.window_height = 100;
    memset(&st, 0, sizeof st);
    e = finger(SDL_EVENT_FINGER_DOWN, 5u, 0.5f, 0.5f);
    CHECK(tr(&e) == 1u && su_input_state_apply(&st, &g_out[0]) == SU_OK);
    CHECK((st.touches[0].flags & SU_TOUCH_DOWN) != 0u && st.touches[0].x == 50);
    memset(&e, 0, sizeof e);
    e.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    CHECK(tr(&e) == 1u && su_input_state_apply(&st, &g_out[0]) == SU_OK);
    CHECK((st.touches[0].flags & SU_TOUCH_DOWN) == 0u && (st.touches[0].flags & SU_TOUCH_CANCELED) != 0u);
    e = finger(SDL_EVENT_FINGER_UP, 5u, 0.5f, 0.5f);
    CHECK(tr(&e) == 0u);
    /* a mouse that SDL makes out of a finger points but does not turn a camera */
    memset(&g_t, 0, sizeof g_t);
    e = mmove_abs(3.0f, 4.0f, 3.0f, 4.0f);
    e.motion.which = SDL_TOUCH_MOUSEID;
    CHECK(tr(&e) == 1u && g_out[0].type == SU_INPUT_EV_MOUSE_POS);
}

static void test_pads(void) {
    SDL_Event e;
    uint32_t slot = 0;
    memset(&g_t, 0, sizeof g_t);
    e = pad_axis(17, SDL_GAMEPAD_AXIS_LEFTX, 100);
    CHECK(tr(&e) == 0u); /* unknown pad */
    e = pad_dev(SDL_EVENT_GAMEPAD_ADDED, 17);
    CHECK(su_window_sdl3_translate(&g_t, &e, 1, g_out, &slot) == 1u && slot == 0u);
    CHECK(g_out[0].type == SU_INPUT_EV_PAD_CONNECT && g_out[0].device == 0u && g_out[0].value == 1);
    CHECK(su_window_sdl3_translate(&g_t, &e, 1, g_out, &slot) == 0u && slot == UINT32_MAX); /* again: ignored */
    e = pad_dev(SDL_EVENT_GAMEPAD_ADDED, 23);
    CHECK(su_window_sdl3_translate(&g_t, &e, 1, g_out, &slot) == 1u && slot == 1u);
    e = pad_dev(SDL_EVENT_GAMEPAD_ADDED, 31);
    CHECK(su_window_sdl3_translate(&g_t, &e, 1, g_out, &slot) == 1u && slot == 2u);
    e = pad_dev(SDL_EVENT_GAMEPAD_ADDED, 32);
    CHECK(su_window_sdl3_translate(&g_t, &e, 1, g_out, &slot) == 1u && slot == 3u);
    e = pad_dev(SDL_EVENT_GAMEPAD_ADDED, 33);
    CHECK(su_window_sdl3_translate(&g_t, &e, 1, g_out, &slot) == 0u && slot == UINT32_MAX); /* fifth: no slot */

    /* sticks: SDL y is +down, XInput +up; -(-32768) clamps to 32767 */
    e = pad_axis(23, SDL_GAMEPAD_AXIS_LEFTY, -32768);
    CHECK(tr(&e) == 1u && g_out[0].type == SU_INPUT_EV_PAD_AXIS && g_out[0].device == 1u &&
          g_out[0].code == SU_INPUT_PAD_AXIS_LY && g_out[0].value == 32767);
    e = pad_axis(23, SDL_GAMEPAD_AXIS_LEFTY, 32767);
    CHECK(tr(&e) == 1u && g_out[0].value == -32767);
    e = pad_axis(23, SDL_GAMEPAD_AXIS_RIGHTY, 1000);
    CHECK(tr(&e) == 1u && g_out[0].code == SU_INPUT_PAD_AXIS_RY && g_out[0].value == -1000);
    e = pad_axis(23, SDL_GAMEPAD_AXIS_LEFTX, -32768);
    CHECK(tr(&e) == 1u && g_out[0].code == SU_INPUT_PAD_AXIS_LX && g_out[0].value == -32768);
    e = pad_axis(23, SDL_GAMEPAD_AXIS_RIGHTX, 5);
    CHECK(tr(&e) == 1u && g_out[0].code == SU_INPUT_PAD_AXIS_RX && g_out[0].value == 5);
    /* triggers: 0..32767 -> 0..255 (value >> 7) */
    e = pad_axis(17, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 32767);
    CHECK(tr(&e) == 1u && g_out[0].device == 0u && g_out[0].code == SU_INPUT_PAD_AXIS_RT && g_out[0].value == 255);
    e = pad_axis(17, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 128);
    CHECK(tr(&e) == 1u && g_out[0].code == SU_INPUT_PAD_AXIS_LT && g_out[0].value == 1);
    e = pad_axis(17, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 127);
    CHECK(tr(&e) == 1u && g_out[0].value == 0);
    /* buttons: positional (south = A), XInput bits; buttons XInput lacks are dropped */
    e = pad_button(17, SDL_GAMEPAD_BUTTON_SOUTH, 1);
    CHECK(tr(&e) == 1u && g_out[0].type == SU_INPUT_EV_PAD_BUTTON && g_out[0].code == SU_PAD_A && g_out[0].value == 1);
    e = pad_button(17, SDL_GAMEPAD_BUTTON_NORTH, 0);
    CHECK(tr(&e) == 1u && g_out[0].code == SU_PAD_Y && g_out[0].value == 0);
    e = pad_button(17, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, 1);
    CHECK(tr(&e) == 1u && g_out[0].code == SU_PAD_RSHOULDER);
    e = pad_button(17, SDL_GAMEPAD_BUTTON_DPAD_LEFT, 1);
    CHECK(tr(&e) == 1u && g_out[0].code == SU_PAD_DPAD_LEFT);
    e = pad_button(17, SDL_GAMEPAD_BUTTON_BACK, 1);
    CHECK(tr(&e) == 1u && g_out[0].code == SU_PAD_BACK);
    e = pad_button(17, SDL_GAMEPAD_BUTTON_GUIDE, 1);
    CHECK(tr(&e) == 0u);
    e = pad_button(17, SDL_GAMEPAD_BUTTON_LEFT_PADDLE1, 1);
    CHECK(tr(&e) == 0u);
    /* removal frees the slot; the next pad takes it */
    e = pad_dev(SDL_EVENT_GAMEPAD_REMOVED, 17);
    CHECK(su_window_sdl3_translate(&g_t, &e, 1, g_out, &slot) == 1u && slot == 0u && g_out[0].value == 0 &&
          g_out[0].type == SU_INPUT_EV_PAD_CONNECT);
    e = pad_button(17, SDL_GAMEPAD_BUTTON_SOUTH, 1);
    CHECK(tr(&e) == 0u);
    e = pad_dev(SDL_EVENT_GAMEPAD_ADDED, 33);
    CHECK(su_window_sdl3_translate(&g_t, &e, 1, g_out, &slot) == 1u && slot == 0u);
}

static uint8_t *slurp(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    long n;
    uint8_t *b;
    if (f == NULL || fseek(f, 0, SEEK_END) != 0 || (n = ftell(f)) < 0 || fseek(f, 0, SEEK_SET) != 0) {
        fprintf(stderr, "cannot read %s\n", path);
        exit(2);
    }
    b = malloc((size_t)n + 1u);
    if (b == NULL || fread(b, 1, (size_t)n, f) != (size_t)n) {
        fprintf(stderr, "cannot read %s\n", path);
        exit(2);
    }
    fclose(f);
    *len = (size_t)n;
    return b;
}

static void feed(SuInputState *s, const SDL_Event *e) {
    uint32_t n = su_window_sdl3_translate(&g_t, e, 7u, g_out, NULL);
    uint32_t i;
    for (i = 0; i < n; i++) {
        CHECK(su_input_state_apply(s, &g_out[i]) == SU_OK);
    }
}

/* SDL events -> state -> record equals the Win32 state's record (default map, one tick). */
static void test_record_identity(void) {
    size_t len = 0;
    uint8_t *json = slurp("examples/input/default_map.json", &len);
    SuInputMap map;
    SuInputMapper ma;
    SuInputMapper mb;
    SuInputState live;
    SuInputState a;
    SuInputState b;
    SuInputRecord ra;
    SuInputRecord rb;
    uint8_t ba[SU_INPUT_RECORD_BYTES];
    uint8_t bb[SU_INPUT_RECORD_BYTES];
    SDL_Event e;
    char msg[160];
    CHECK(su_input_map_from_json(json, len, &map, msg) == SU_OK);
    free(json);
    CHECK(su_input_mapper_init(&ma, &map) == SU_OK && su_input_mapper_init(&mb, &map) == SU_OK);
    memset(&g_t, 0, sizeof g_t);
    memset(&live, 0, sizeof live);
    memset(&e, 0, sizeof e);
    e.type = SDL_EVENT_WINDOW_FOCUS_GAINED;
    feed(&live, &e);
    e = key(SDL_SCANCODE_W, 1);
    feed(&live, &e);
    e = key(SDL_SCANCODE_LSHIFT, 1);
    feed(&live, &e);
    e = key(SDL_SCANCODE_RIGHT, 1);
    feed(&live, &e);
    e = mmove_abs(300.25f, 150.75f, 10.5f, -4.25f);
    feed(&live, &e);
    e = mmove_abs(320.6f, 180.4f, 9.5f, -0.75f); /* 20, -5 in total */
    feed(&live, &e);
    e = pad_dev(SDL_EVENT_GAMEPAD_ADDED, 5);
    feed(&live, &e);
    e = pad_axis(5, SDL_GAMEPAD_AXIS_LEFTY, -20000); /* pushed up */
    feed(&live, &e);
    e = pad_axis(5, SDL_GAMEPAD_AXIS_LEFTX, 16000);
    feed(&live, &e);
    e = pad_axis(5, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 25600); /* 200 */
    feed(&live, &e);
    e = pad_button(5, SDL_GAMEPAD_BUTTON_SOUTH, 1);
    feed(&live, &e);
    su_input_state_take(&live, 99u, &a);

    memset(&b, 0, sizeof b); /* what Raw Input + XInput give for the same hands */
    b.focused = 1u;
    su_input_set_key(&b, SU_KEY_W, 1);
    su_input_set_key(&b, SU_KEY_LSHIFT, 1);
    su_input_set_key(&b, SU_KEY_RIGHT, 1);
    b.mouse_dx = 20;
    b.mouse_dy = -5;
    b.pads[0].connected = 1u;
    b.pads[0].ly = 20000;
    b.pads[0].lx = 16000;
    b.pads[0].rt = 200u;
    b.pads[0].buttons = SU_PAD_A;
    CHECK(a.pointer_x == 321 && a.pointer_y == 180 && a.pointer_inside == 1u &&
          (a.flags & SU_INPUT_FLAG_POINTER_VALID) != 0u);
    CHECK(a.mouse_dx == 20 && a.mouse_dy == -5 && a.pads[0].ly == 20000 && a.pads[0].rt == 200u &&
          memcmp(a.keys, b.keys, sizeof a.keys) == 0);
    CHECK(su_input_mapper_tick(&ma, &a, 0, &ra) == SU_OK && su_input_mapper_tick(&mb, &b, 0, &rb) == SU_OK);
    su_input_record_encode(&ra, ba);
    su_input_record_encode(&rb, bb);
    CHECK(memcmp(ba, bb, sizeof ba) == 0);
    CHECK(ra.buttons != 0u && ra.axes[0] != 0 && ra.axes[3] != 0);
}

static void test_text(void) {
    SuInputText text = {0};
    SDL_Event e = {0};
    char almost_full[SU_INPUT_TEXT_CAPACITY - 1u];
    e.type = SDL_EVENT_TEXT_INPUT;
    e.text.windowID = 2;
    e.text.timestamp = 10;
    e.text.text = "A\xc3\xa9\xe7\x8c\xab\xf0\x9f\x98\x80";
    su_window_sdl3_collect_text(&text, &e, 1, 10);
    su_window_sdl3_collect_text(&text, &e, 2, 11);
    CHECK(text.bytes == 0u && text.utf8[0] == '\0');
    su_window_sdl3_collect_text(&text, &e, 2, 10);
    CHECK(text.bytes == 10u && strcmp(text.utf8, e.text.text) == 0);
    /* Overlong encodings, surrogate, out-of-range scalar, and an incomplete tail. */
    e.text.text = "\xc0\xaf\xed\xa0\x80\xf4\x90\x80\x80" "B\xe2";
    su_window_sdl3_collect_text(&text, &e, 2, 10);
    CHECK(text.bytes == 11u && strcmp(text.utf8 + 10u, "B") == 0);

    memset(&text, 0, sizeof text);
    memset(almost_full, 'a', sizeof almost_full - 1u);
    almost_full[sizeof almost_full - 1u] = '\0';
    e.text.text = almost_full;
    su_window_sdl3_collect_text(&text, &e, 2, 10);
    CHECK(text.bytes == 254u && text.truncated == 0u);
    e.text.text = "\xc3\xa9";
    su_window_sdl3_collect_text(&text, &e, 2, 10);
    e.text.text = "z";
    su_window_sdl3_collect_text(&text, &e, 2, 10);
    CHECK(text.bytes == 254u && text.truncated == 1u && strcmp(text.utf8, almost_full) == 0);

    e = key(SDL_SCANCODE_BACKSPACE, 1);
    e.key.repeat = true;
    CHECK(tr(&e) == 1u && g_out[0].type == SU_INPUT_EV_KEY && g_out[0].value == 1);
    su_window_sdl3_collect_text(&text, &e, 2, 10);
    CHECK(text.bytes == 254u);
}

static void test_app_events(void) {
    SuSdlAppEvents a = {0};
    SDL_Event e = {0};
    e.type = SDL_EVENT_KEY_DOWN;
    (void)su_window_sdl3_watch(&a, &e);
    CHECK(a.suspended == 0u && a.resumed == 0u && a.low_memory == 0u && !a.background && !a.terminating);
    e.type = SDL_EVENT_WILL_ENTER_BACKGROUND;
    (void)su_window_sdl3_watch(&a, &e);
    e.type = SDL_EVENT_DID_ENTER_BACKGROUND;
    (void)su_window_sdl3_watch(&a, &e);
    CHECK(a.suspended == 1u && a.resumed == 0u && a.background);
    e.type = SDL_EVENT_WILL_ENTER_FOREGROUND; /* not on the screen yet */
    (void)su_window_sdl3_watch(&a, &e);
    CHECK(a.resumed == 0u && a.background);
    e.type = SDL_EVENT_DID_ENTER_FOREGROUND;
    (void)su_window_sdl3_watch(&a, &e);
    CHECK(a.suspended == 1u && a.resumed == 1u && !a.background); /* away and back between two polls: both */
    e.type = SDL_EVENT_LOW_MEMORY;
    (void)su_window_sdl3_watch(&a, &e);
    e.type = SDL_EVENT_TERMINATING;
    (void)su_window_sdl3_watch(&a, &e);
    CHECK(a.low_memory == 1u && a.terminating);
}

static void test_missing_backend(void) {
    SuWindowDesc desc = {0};
    SuWindow *w = NULL;
    char message[256];
    char text[] = "stale";
    size_t required = 42u;
    desc.struct_size = sizeof desc;
    desc.width = desc.height = 64u;
#if defined(_WIN32)
    CHECK(_putenv("SUTEKH_SDL3_LIBRARY=sutekh-test-intentionally-missing-SDL3.dll") == 0);
#else
    CHECK(setenv("SUTEKH_SDL3_LIBRARY", "/dev/null/sutekh-missing-SDL3.so", 1) == 0);
#endif
    CHECK(su_window_create(&desc, &w, message) == SU_E_UNSUPPORTED_METHOD && w == NULL && message[0] != '\0');
    CHECK(su_window_set_text_input(w, 1) == SU_E_UNSUPPORTED_METHOD);
    CHECK(su_window_set_clipboard_text(w, "hello") == SU_E_UNSUPPORTED_METHOD);
    CHECK(su_window_get_clipboard_text(w, text, sizeof text, &required) == SU_E_UNSUPPORTED_METHOD);
    CHECK(text[0] == '\0' && required == 0u);
}

int main(void) {
    test_keys_mouse();
    test_fingers();
    test_pads();
    test_record_identity();
    test_text();
    test_app_events();
    test_missing_backend();
    printf("test_window_events: %ld checks, %ld failures\n", g_checks, g_fail);
    return g_fail == 0 ? 0 : 1;
}
