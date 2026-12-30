/* Touch contacts (sutekh/input.h) and on-screen controls (sutekh/touch.h) from synthetic events: contacts shorter than
 * a sample, more fingers than entries, focus loss; sticks (fixed, floating, following), aimed and canceled buttons, the
 * camera area with carried fractions, menus over controls, the pointer, taps, holds, swipes and pinches; and that a thumb
 * on the screen gives the same input record as the same deflection of a gamepad. */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sutekh/touch.h"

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

#define MS 1000000u

static SuInputState g_live, g_s;
static SuTouch g_t;
static SuTouchScreen g_screen;
static SuTouchRect g_ui[1];
static uint32_t g_ui_count;
static uint64_t g_now;

static void ev(uint32_t code, uint32_t finger, int x, int y) {
    SuInputEvent e;
    memset(&e, 0, sizeof e);
    e.type = SU_INPUT_EV_TOUCH;
    e.code = code;
    e.device = finger;
    e.x = x;
    e.y = y;
    e.time_ns = g_now;
    CHECK(su_input_state_apply(&g_live, &e) == SU_OK);
}

static void sample(void) {
    su_input_state_take(&g_live, g_now, &g_s);
    CHECK(su_touch_update(&g_t, &g_screen, g_ui, g_ui_count, &g_s, 0) == SU_OK);
}

static void step(uint32_t ms) {
    g_now += (uint64_t)ms * MS;
    sample();
}

enum { MOVE = 1, HIT, SKILL, CAMERA, WHEEL };

static void setup(void) {
    SuTouchControl c[5];
    memset(c, 0, sizeof c);
    c[0].id = MOVE;
    c[0].kind = SU_TOUCH_STICK;
    c[0].flags = SU_TOUCH_FLOATING | SU_TOUCH_FOLLOW;
    c[0].corner = SU_TOUCH_LEFT_BOTTOM;
    c[0].x = 100;
    c[0].y = 100;
    c[0].radius = 50;
    c[0].area[1] = 0.3f;
    c[0].area[2] = 0.5f;
    c[0].area[3] = 0.7f;
    c[0].stick = SU_TOUCH_LEFT_STICK;
    c[1].id = HIT;
    c[1].kind = SU_TOUCH_BUTTON;
    c[1].corner = SU_TOUCH_RIGHT_BOTTOM;
    c[1].x = 70;
    c[1].y = 70;
    c[1].radius = 40;
    c[1].pad_buttons = SU_PAD_A;
    c[2] = c[1];
    c[2].id = SKILL;
    c[2].flags = SU_TOUCH_AIM;
    c[2].x = 160;
    c[2].radius = 30;
    c[2].pad_buttons = SU_PAD_X;
    c[2].stick = SU_TOUCH_RIGHT_STICK;
    c[3].id = CAMERA;
    c[3].kind = SU_TOUCH_LOOK;
    c[3].area[0] = 0.5f;
    c[3].area[1] = 0.3f;
    c[3].area[2] = 0.5f;
    c[3].area[3] = 0.7f;
    c[3].gain = 0.5f;
    c[4].id = WHEEL;
    c[4].kind = SU_TOUCH_STICK;
    c[4].corner = SU_TOUCH_LEFT_TOP;
    c[4].x = c[4].y = 60;
    c[4].radius = 40;
    CHECK(su_touch_init(&g_t, c, 5) == SU_OK);
    memset(&g_live, 0, sizeof g_live);
    memset(&g_screen, 0, sizeof g_screen);
    g_screen.width = 2000; /* 1000 x 500 units at scale 2, the camera hole takes 100 pixels on the left */
    g_screen.height = 1000;
    g_screen.safe_x = 100;
    g_screen.safe_width = 1900;
    g_screen.safe_height = 1000;
    g_screen.scale = 2.0f;
    g_ui_count = 0;
    g_now = 1000u * MS;
}

static const SuInputTouch *only(void) {
    const SuInputTouch *t = NULL;
    uint32_t i;
    for (i = 0; i < SU_INPUT_MAX_TOUCHES; i++) {
        if (g_s.touches[i].id != 0u) {
            CHECK(t == NULL);
            t = &g_s.touches[i];
        }
    }
    return t;
}

static void test_contacts(void) {
    SuInputEvent e;
    const SuInputTouch *t;
    uint32_t i;
    uint32_t n;
    setup();
    ev(SU_INPUT_TOUCH_DOWN, 3, 10, 20);
    ev(SU_INPUT_TOUCH_MOVE, 3, 14, 25);
    ev(SU_INPUT_TOUCH_UP, 3, 15, 26);
    sample();
    t = only();
    CHECK(t != NULL && t->flags == (SU_TOUCH_BEGAN | SU_TOUCH_ENDED) && t->start_x == 10 && t->start_y == 20 && t->x == 15 &&
          t->y == 26 && t->finger == 3u);
    sample();
    CHECK(only() == NULL);
    ev(SU_INPUT_TOUCH_MOVE, 3, 1, 1); /* not down: ignored */
    ev(SU_INPUT_TOUCH_UP, 3, 1, 1);
    sample();
    CHECK(only() == NULL);
    /* the same finger number twice within one sample: two contacts */
    ev(SU_INPUT_TOUCH_DOWN, 0, 1, 1);
    ev(SU_INPUT_TOUCH_UP, 0, 1, 1);
    ev(SU_INPUT_TOUCH_DOWN, 0, 9, 9);
    sample();
    for (i = 0, n = 0; i < SU_INPUT_MAX_TOUCHES; i++) {
        n += g_s.touches[i].id != 0u;
    }
    CHECK(n == 2u);
    ev(SU_INPUT_TOUCH_DOWN, 0, 5, 5); /* down again without an up: the old contact is canceled */
    sample();
    for (i = 0, n = 0; i < SU_INPUT_MAX_TOUCHES; i++) {
        n += (g_s.touches[i].flags & SU_TOUCH_CANCELED) != 0u;
    }
    CHECK(n == 1u);
    ev(SU_INPUT_TOUCH_UP, 0, 5, 5);
    sample();
    sample();
    for (i = 0; i < SU_INPUT_MAX_TOUCHES; i++) {
        ev(SU_INPUT_TOUCH_DOWN, i, (int)i, 0);
    }
    for (i = 0; i < 3u; i++) { /* ended but not sampled: their entries are reused */
        ev(SU_INPUT_TOUCH_UP, i, 0, 0);
        ev(SU_INPUT_TOUCH_DOWN, i, 50, 50);
    }
    sample();
    for (i = 0, n = 0; i < SU_INPUT_MAX_TOUCHES; i++) {
        n += (g_s.touches[i].flags & SU_TOUCH_DOWN) != 0u;
    }
    CHECK(n == SU_INPUT_MAX_TOUCHES);
    memset(&e, 0, sizeof e);
    e.type = SU_INPUT_EV_FOCUS;
    CHECK(su_input_state_apply(&g_live, &e) == SU_OK);
    sample();
    for (i = 0; i < SU_INPUT_MAX_TOUCHES; i++) {
        CHECK((g_s.touches[i].flags & (SU_TOUCH_DOWN | SU_TOUCH_CANCELED)) == SU_TOUCH_CANCELED);
    }
    sample();
    CHECK(only() == NULL);
    e.type = SU_INPUT_EV_TOUCH;
    e.device = SU_INPUT_MAX_TOUCHES;
    CHECK(su_input_state_apply(&g_live, &e) == SU_E_INVALID_ARGUMENT);
    e.device = 0;
    e.code = 4;
    CHECK(su_input_state_apply(&g_live, &e) == SU_E_INVALID_ARGUMENT);
}

static void test_sticks(void) {
    const SuTouchControlState *m;
    setup();
    sample();
    m = su_touch_state(&g_t, MOVE);
    CHECK(m->center_x == 300.0f && m->center_y == 800.0f && m->radius == 100.0f && m->down == 0u); /* rest: safe left + 100 units */
    CHECK(g_s.pads[0].connected == 1u && g_s.pads[0].lx == 0);
    ev(SU_INPUT_TOUCH_DOWN, 0, 500, 700);
    step(8);
    CHECK(m->pressed == 1u && m->down == 1u && m->center_x == 500.0f && m->center_y == 700.0f && m->value_x == 0.0f);
    ev(SU_INPUT_TOUCH_MOVE, 0, 550, 700);
    step(8);
    CHECK(m->pressed == 0u && m->value_x == 0.5f && m->value_y == 0.0f && g_s.pads[0].lx == 16384 && g_s.pads[0].ly == 0);
    ev(SU_INPUT_TOUCH_MOVE, 0, 500, 640); /* up on the screen is +y */
    step(8);
    CHECK(fabsf(m->value_y - 0.6f) < 1e-6f && g_s.pads[0].ly > 19000);
    ev(SU_INPUT_TOUCH_MOVE, 0, 800, 700); /* 300 away: full deflection, and the stick follows */
    step(8);
    CHECK(fabsf(m->value_x - 1.0f) < 1e-6f && g_s.pads[0].lx == 32767 && fabsf(m->center_x - 700.0f) < 1e-3f);
    ev(SU_INPUT_TOUCH_MOVE, 0, 700, 700);
    step(8);
    CHECK(fabsf(m->value_x) < 1e-6f);
    CHECK(g_s.pointer_inside == 0u && (g_s.mouse_buttons & SU_INPUT_MOUSE_LEFT) == 0u && g_t.gesture.drag_x == 0.0f);
    ev(SU_INPUT_TOUCH_UP, 0, 700, 700);
    step(8);
    CHECK(m->released == 1u && m->canceled == 0u && m->down == 0u && g_s.pads[0].lx == 0);
    step(8);
    CHECK(m->released == 0u && m->center_x == 300.0f && m->center_y == 800.0f);
    /* a fixed stick takes only touches near it and deflects from its own centre */
    m = su_touch_state(&g_t, WHEEL);
    CHECK(m->center_x == 220.0f && m->center_y == 120.0f);
    ev(SU_INPUT_TOUCH_DOWN, 1, 260, 120);
    step(8);
    CHECK(m->down == 1u && m->value_x == 0.5f && m->center_x == 220.0f);
    ev(SU_INPUT_TOUCH_MOVE, 1, 1020, 120);
    step(8);
    CHECK(m->value_x == 1.0f && m->center_x == 220.0f && m->knob_x == 300.0f); /* no FOLLOW */
    ev(SU_INPUT_TOUCH_CANCEL, 1, 1020, 120);
    step(8);
    CHECK(m->released == 1u && m->canceled == 1u);
}

static void test_buttons(void) {
    const SuTouchControlState *b;
    const SuTouchControlState *k;
    setup();
    sample();
    b = su_touch_state(&g_t, HIT);
    k = su_touch_state(&g_t, SKILL);
    CHECK(b->center_x == 1860.0f && b->center_y == 860.0f && k->center_x == 1680.0f);
    /* a tap within one sample: pressed, then released, and the gamepad button for 50 ms */
    ev(SU_INPUT_TOUCH_DOWN, 0, 1870, 850);
    ev(SU_INPUT_TOUCH_UP, 0, 1870, 850);
    step(8);
    CHECK(b->pressed == 1u && b->down == 1u && b->released == 0u && g_s.pads[0].buttons == SU_PAD_A);
    step(8);
    CHECK(b->released == 1u && b->canceled == 0u && b->down == 0u && g_s.pads[0].buttons == SU_PAD_A);
    step(30);
    CHECK(b->released == 0u && g_s.pads[0].buttons == SU_PAD_A);
    step(20);
    CHECK(g_s.pads[0].buttons == 0u);
    CHECK(g_s.pointer_inside == 0u && g_t.gesture.tap == 0u);
    /* between two buttons: the one that is nearer for its size; a miss of a few units still counts */
    ev(SU_INPUT_TOUCH_DOWN, 0, 1762, 860); /* 98 from HIT (reach 96), 82 from SKILL (reach 76) */
    step(8);
    CHECK(b->down == 0u && k->down == 0u && su_touch_state(&g_t, CAMERA)->down == 1u); /* neither: the camera behind them */
    ev(SU_INPUT_TOUCH_UP, 0, 1762, 860);
    step(100);
    ev(SU_INPUT_TOUCH_DOWN, 0, 1772, 860); /* 88 from HIT: within its margin */
    step(8);
    CHECK(b->down == 1u);
    /* a second finger does not take it over */
    ev(SU_INPUT_TOUCH_DOWN, 1, 1860, 860);
    step(8);
    CHECK(b->down == 1u && su_touch_state(&g_t, CAMERA)->down == 1u);
    ev(SU_INPUT_TOUCH_UP, 0, 1772, 860);
    ev(SU_INPUT_TOUCH_UP, 1, 1860, 860);
    step(8);
    step(100);
    /* a skill aimed by dragging: the release still has the direction */
    ev(SU_INPUT_TOUCH_DOWN, 0, 1690, 870);
    step(8);
    CHECK(k->down == 1u && k->value_x == 0.0f && k->value_y == 0.0f && g_s.pads[0].buttons == SU_PAD_X);
    ev(SU_INPUT_TOUCH_MOVE, 0, 1690, 840);
    step(8);
    CHECK(k->value_x == 0.0f && k->value_y == 0.5f && g_s.pads[0].ry == 16384);
    ev(SU_INPUT_TOUCH_UP, 0, 1660, 870);
    step(60);
    CHECK(k->released == 1u && k->canceled == 0u && k->value_x == -0.5f && k->value_y == 0.0f && g_s.pads[0].buttons == 0u);
    step(8);
    CHECK(k->released == 0u && k->value_x == 0.0f);
    CHECK(su_touch_cancel(&g_t, SKILL, 1) == SU_E_INVALID_ARGUMENT); /* not held */
    ev(SU_INPUT_TOUCH_DOWN, 0, 1690, 870);
    step(8);
    CHECK(su_touch_cancel(&g_t, SKILL, 1) == SU_OK);
    ev(SU_INPUT_TOUCH_UP, 0, 1690, 870);
    step(8);
    CHECK(k->released == 1u && k->canceled == 1u && g_s.pads[0].buttons == 0u); /* not even for the 50 ms */
    step(8);
    CHECK(g_s.pads[0].buttons == 0u);
    /* hidden while held, and while hidden */
    ev(SU_INPUT_TOUCH_DOWN, 0, 1860, 860);
    step(8);
    CHECK(su_touch_enable(&g_t, HIT, 0) == SU_OK && su_touch_enable(&g_t, 99, 0) == SU_E_INVALID_ARGUMENT);
    step(8);
    CHECK(b->released == 1u && b->canceled == 1u && g_s.pads[0].buttons == 0u);
    ev(SU_INPUT_TOUCH_UP, 0, 1860, 860);
    step(8);
    ev(SU_INPUT_TOUCH_DOWN, 0, 1860, 860);
    step(8);
    CHECK(b->down == 0u && su_touch_state(&g_t, CAMERA)->down == 1u);
    ev(SU_INPUT_TOUCH_UP, 0, 1860, 860);
    CHECK(su_touch_enable(&g_t, HIT, 1) == SU_OK);
    step(8);
}

static void test_camera(void) {
    int32_t sum = 0;
    int i;
    setup();
    ev(SU_INPUT_TOUCH_DOWN, 0, 1200, 500);
    step(8);
    CHECK(g_s.mouse_dx == 0 && g_s.mouse_dy == 0);
    ev(SU_INPUT_TOUCH_MOVE, 0, 1240, 480); /* 20 and -10 units, half a count each */
    step(8);
    CHECK(g_s.mouse_dx == 10 && g_s.mouse_dy == -5);
    for (i = 1; i <= 40; i++) { /* one pixel is a quarter count: nothing is lost */
        ev(SU_INPUT_TOUCH_MOVE, 0, 1240 + i, 480);
        step(8);
        sum += g_s.mouse_dx;
    }
    CHECK(sum == 10);
    /* the move thumb and the camera finger do not disturb each other */
    ev(SU_INPUT_TOUCH_DOWN, 1, 400, 800);
    step(8);
    ev(SU_INPUT_TOUCH_MOVE, 1, 440, 800);
    step(8);
    CHECK(g_s.mouse_dx == 0 && fabsf(su_touch_state(&g_t, MOVE)->value_x - 0.4f) < 1e-6f);
    ev(SU_INPUT_TOUCH_MOVE, 0, 1290, 480);
    step(8);
    CHECK(g_s.mouse_dx > 0 && fabsf(su_touch_state(&g_t, MOVE)->value_x - 0.4f) < 1e-6f);
}

static void test_pointer_and_gestures(void) {
    setup();
    /* above the areas: the pointer */
    ev(SU_INPUT_TOUCH_DOWN, 0, 1000, 100);
    ev(SU_INPUT_TOUCH_UP, 0, 1002, 101);
    step(8);
    CHECK(g_s.pointer_inside == 1u && g_s.pointer_x == 1002 && g_s.pointer_y == 101 && g_s.mouse_buttons == SU_INPUT_MOUSE_LEFT);
    CHECK(g_t.gesture.tap == 1u && g_t.gesture.x == 1002.0f);
    step(8);
    CHECK(g_s.pointer_inside == 1u && g_s.mouse_buttons == 0u && g_s.pointer_x == 1002 && g_t.gesture.tap == 0u);
    step(8);
    CHECK(g_s.pointer_inside == 0u && (g_s.flags & SU_INPUT_FLAG_POINTER_VALID) == 0u);
    ev(SU_INPUT_TOUCH_DOWN, 0, 1010, 100);
    step(8);
    ev(SU_INPUT_TOUCH_UP, 0, 1010, 100);
    step(8);
    CHECK(g_t.gesture.tap == 2u);
    step(8);
    ev(SU_INPUT_TOUCH_DOWN, 0, 1010, 100);
    step(8);
    ev(SU_INPUT_TOUCH_UP, 0, 1010, 100);
    step(8);
    CHECK(g_t.gesture.tap == 1u); /* the third one starts over */
    step(400);
    /* hold: once, and no tap after it */
    ev(SU_INPUT_TOUCH_DOWN, 0, 1010, 100);
    step(100);
    CHECK(g_t.gesture.hold == 0u);
    step(450);
    CHECK(g_t.gesture.hold == 1u);
    step(100);
    CHECK(g_t.gesture.hold == 0u);
    ev(SU_INPUT_TOUCH_UP, 0, 1010, 100);
    step(8);
    CHECK(g_t.gesture.tap == 0u);
    step(8);
    /* swipe and drag */
    ev(SU_INPUT_TOUCH_DOWN, 0, 1400, 100);
    step(8);
    g_now += 40u * MS;
    ev(SU_INPUT_TOUCH_MOVE, 0, 1300, 105);
    sample();
    CHECK(g_t.gesture.drag_x == -100.0f && g_t.gesture.drag_y == 5.0f && g_t.gesture.swipe == 0u);
    g_now += 40u * MS;
    ev(SU_INPUT_TOUCH_UP, 0, 1200, 110);
    sample();
    CHECK(g_t.gesture.swipe == SU_TOUCH_SWIPE_LEFT && g_t.gesture.tap == 0u);
    step(8);
    step(8);
    /* pinch: distance 200 to 300, and no tap from either finger */
    ev(SU_INPUT_TOUCH_DOWN, 0, 1000, 100);
    ev(SU_INPUT_TOUCH_DOWN, 1, 1200, 100);
    step(8);
    CHECK(g_t.gesture.pinch == 1.0f);
    ev(SU_INPUT_TOUCH_MOVE, 1, 1300, 100);
    step(8);
    CHECK(fabsf(g_t.gesture.pinch - 1.5f) < 1e-6f && g_t.gesture.pinch_x == 1150.0f && g_t.gesture.drag_x == 0.0f);
    ev(SU_INPUT_TOUCH_UP, 1, 1300, 100);
    step(8);
    ev(SU_INPUT_TOUCH_UP, 0, 1000, 100);
    step(8);
    CHECK(g_t.gesture.tap == 0u && g_t.gesture.pinch == 1.0f);
    step(8);
    step(8);
    /* a menu over the attack button and the stick area gets the touch as a pointer */
    g_ui[0].x = 1800.0f;
    g_ui[0].y = 800.0f;
    g_ui[0].width = g_ui[0].height = 150.0f;
    g_ui_count = 1;
    ev(SU_INPUT_TOUCH_DOWN, 0, 1860, 860);
    step(8);
    CHECK(su_touch_state(&g_t, HIT)->down == 0u && su_touch_state(&g_t, CAMERA)->down == 0u && g_s.mouse_dx == 0 &&
          g_s.mouse_buttons == SU_INPUT_MOUSE_LEFT && g_s.pointer_x == 1860 && g_s.pads[0].buttons == 0u);
    /* while another finger still moves the character */
    ev(SU_INPUT_TOUCH_DOWN, 1, 300, 700);
    step(8);
    CHECK(su_touch_state(&g_t, MOVE)->down == 1u && g_s.pointer_x == 1860);
    g_ui_count = 0; /* the menu closes under the finger: it does not turn into a button press */
    step(8);
    CHECK(su_touch_state(&g_t, HIT)->down == 0u);
    /* a system gesture takes the finger: the pointer leaves without a click inside */
    ev(SU_INPUT_TOUCH_CANCEL, 0, 1860, 860);
    step(8);
    CHECK(g_s.mouse_buttons == 0u && g_s.pointer_inside == 0u && g_t.gesture.tap == 0u);
}

static void test_records(void) {
    SuInputMap map;
    SuInputMapper a;
    SuInputMapper b;
    SuInputRecord ra;
    SuInputRecord rb;
    SuInputState pad;
    memset(&map, 0, sizeof map);
    map.axis_count = 2;
    map.button_count = 1;
    strcpy(map.axis_names[0], "x");
    strcpy(map.axis_names[1], "y");
    strcpy(map.button_names[0], "attack");
    map.binding_count = 3;
    map.bindings[0] = su_input_binding(SU_INPUT_SRC_PAD_STICK, SU_INPUT_STICK_LX, 0, SU_INPUT_AXIS(0));
    map.bindings[1] = su_input_binding(SU_INPUT_SRC_PAD_STICK, SU_INPUT_STICK_LY, 0, SU_INPUT_AXIS(1));
    map.bindings[0].dead_zone = map.bindings[1].dead_zone = SU_INPUT_ONE / 8;
    map.bindings[2] = su_input_binding(SU_INPUT_SRC_PAD_BUTTON, SU_PAD_A, 0, SU_INPUT_BUTTON(0));
    CHECK(su_input_mapper_init(&a, &map) == SU_OK && su_input_mapper_init(&b, &map) == SU_OK);
    setup();
    ev(SU_INPUT_TOUCH_DOWN, 0, 500, 700);
    ev(SU_INPUT_TOUCH_DOWN, 1, 1860, 860);
    step(8);
    ev(SU_INPUT_TOUCH_MOVE, 0, 560, 620);
    step(8);
    memset(&pad, 0, sizeof pad);
    pad.pads[0].connected = 1;
    pad.pads[0].lx = 19660;
    pad.pads[0].ly = 26214;
    pad.pads[0].buttons = SU_PAD_A;
    CHECK(g_s.pads[0].lx == pad.pads[0].lx && g_s.pads[0].ly == pad.pads[0].ly);
    CHECK(su_input_mapper_tick(&a, &g_s, 7, &ra) == SU_OK && su_input_mapper_tick(&b, &pad, 7, &rb) == SU_OK);
    CHECK(memcmp(&ra, &rb, sizeof ra) == 0 && ra.buttons == 1u && ra.axes[0] > 0 && ra.axes[1] > 0);
    /* a real controller in the same slot keeps working while no thumb is on the stick */
    setup();
    g_live.pads[0].connected = 1;
    g_live.pads[0].lx = 1234;
    g_live.pads[0].buttons = SU_PAD_B;
    ev(SU_INPUT_TOUCH_DOWN, 1, 1860, 860);
    step(8);
    CHECK(g_s.pads[0].lx == 1234 && g_s.pads[0].buttons == (SU_PAD_A | SU_PAD_B) && g_live.pads[0].buttons == SU_PAD_B);
}

static void test_refusals(void) {
    SuTouchControl c;
    SuTouchControl two[2];
    SuTouch t;
    memset(&c, 0, sizeof c);
    c.id = 1;
    c.kind = SU_TOUCH_BUTTON;
    c.radius = 10;
    CHECK(su_touch_init(&t, &c, 1) == SU_OK && su_touch_init(&t, NULL, 0) == SU_OK);
    two[0] = two[1] = c;
    CHECK(su_touch_init(&t, two, 2) == SU_E_INVALID_ARGUMENT);
    c.radius = 0;
    CHECK(su_touch_init(&t, &c, 1) == SU_E_INVALID_ARGUMENT);
    c.radius = 10;
    c.x = NAN;
    CHECK(su_touch_init(&t, &c, 1) == SU_E_INVALID_ARGUMENT);
    c.x = 0;
    c.pad_buttons = 0x0400u;
    CHECK(su_touch_init(&t, &c, 1) == SU_E_INVALID_ARGUMENT);
    c.pad_buttons = 0;
    c.kind = SU_TOUCH_LOOK; /* no area */
    CHECK(su_touch_init(&t, &c, 1) == SU_E_INVALID_ARGUMENT);
    CHECK(su_touch_init(&t, &c, SU_TOUCH_MAX_CONTROLS + 1u) == SU_E_INVALID_ARGUMENT);
    CHECK(su_touch_init(&t, NULL, 0) == SU_OK);
    setup();
    CHECK(su_touch_update(&t, NULL, NULL, 0, &g_s, 0) == SU_E_INVALID_ARGUMENT);
    CHECK(su_touch_update(&t, &g_screen, NULL, 1, &g_s, 0) == SU_E_INVALID_ARGUMENT);
    CHECK(su_touch_update(&t, &g_screen, NULL, 0, &g_s, SU_INPUT_MAX_PADS + 1u) == SU_E_INVALID_ARGUMENT);
    memset(&g_s, 0, sizeof g_s);
    CHECK(su_touch_update(&t, &g_screen, NULL, 0, &g_s, SU_INPUT_MAX_PADS) == SU_OK && g_s.pads[0].connected == 0u);
    g_screen.width = 0;
    CHECK(su_touch_update(&t, &g_screen, NULL, 0, &g_s, 0) == SU_E_INVALID_ARGUMENT);
    CHECK(su_touch_state(&t, 1) == NULL);
}

int main(void) {
    test_contacts();
    test_sticks();
    test_buttons();
    test_camera();
    test_pointer_and_gestures();
    test_records();
    test_refusals();
    printf("touch: %ld checks, %ld failures\n", g_checks, g_fail);
    return g_fail != 0;
}
