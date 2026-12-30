/* On-screen controls of sutekh/touch.h. */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#include "sutekh/touch.h"

#include <math.h>
#include <string.h>

#define HIT_MARGIN 8.0f          /* units around a button that still count */
#define TAP_DISTANCE 12.0f       /* units a finger may wander during a tap or a hold */
#define DOUBLE_TAP_DISTANCE 40.0f
#define TAP_NS 300000000u
#define DOUBLE_TAP_NS 300000000u /* from the first tap's end to the second one's */
#define HOLD_NS 500000000u
#define SWIPE_NS 300000000u
#define SWIPE_DISTANCE 48.0f
#define MIN_PRESS_NS 50000000u

#define KNOWN_FLAGS (SU_TOUCH_FLOATING | SU_TOUCH_FOLLOW | SU_TOUCH_AIM | SU_TOUCH_DISABLED)
#define KNOWN_PAD                                                                                                  \
    (SU_PAD_DPAD_UP | SU_PAD_DPAD_DOWN | SU_PAD_DPAD_LEFT | SU_PAD_DPAD_RIGHT | SU_PAD_START | SU_PAD_BACK |       \
     SU_PAD_LTHUMB | SU_PAD_RTHUMB | SU_PAD_LSHOULDER | SU_PAD_RSHOULDER | SU_PAD_A | SU_PAD_B | SU_PAD_X | SU_PAD_Y)

enum { POINTER_NONE, POINTER_DOWN, POINTER_LIFT, POINTER_GONE };

static int find(const SuTouch *t, uint32_t id) {
    uint32_t i;
    for (i = 0; t != NULL && i < t->count; i++) {
        if (t->control[i].id == id) {
            return (int)i;
        }
    }
    return -1;
}

static int control_valid(const SuTouchControl *c) {
    const int area = c->kind == SU_TOUCH_LOOK || (c->kind == SU_TOUCH_STICK && (c->flags & SU_TOUCH_FLOATING) != 0u);
    int k;
    if (c->id == 0u || c->kind < SU_TOUCH_STICK || c->kind > SU_TOUCH_LOOK || (c->flags & ~KNOWN_FLAGS) != 0u ||
        c->corner > SU_TOUCH_RIGHT_TOP || c->stick > SU_TOUCH_RIGHT_STICK || (c->pad_buttons & ~KNOWN_PAD) != 0u ||
        !isfinite(c->x) || !isfinite(c->y) || !isfinite(c->gain)) {
        return 0;
    }
    if (c->kind != SU_TOUCH_LOOK && !(isfinite(c->radius) && c->radius > 0.0f)) {
        return 0;
    }
    for (k = 0; area && k < 4; k++) {
        if (!(c->area[k] >= 0.0f && c->area[k] <= 1.0f)) {
            return 0;
        }
    }
    return !area || (c->area[2] > 0.0f && c->area[3] > 0.0f);
}

uint32_t su_touch_init(SuTouch *t, const SuTouchControl *controls, uint32_t count) {
    uint32_t i;
    uint32_t k;
    if (t == NULL || count > SU_TOUCH_MAX_CONTROLS || (controls == NULL && count > 0u)) {
        return SU_E_INVALID_ARGUMENT;
    }
    for (i = 0; i < count; i++) {
        if (!control_valid(&controls[i])) {
            return SU_E_INVALID_ARGUMENT;
        }
        for (k = 0; k < i; k++) {
            if (controls[k].id == controls[i].id) {
                return SU_E_INVALID_ARGUMENT;
            }
        }
    }
    memset(t, 0, sizeof *t);
    if (count > 0u) {
        memcpy(t->control, controls, count * sizeof *controls);
    }
    t->count = count;
    t->gesture.pinch = 1.0f;
    return SU_OK;
}

/* The window's geometry with the defaults filled in. */
typedef struct Layout {
    float width, height;
    float left, top, right, bottom; /* safe area */
    float scale;
} Layout;

static void rest_center(const Layout *l, const SuTouchControl *c, float *x, float *y) {
    const int right = c->corner == SU_TOUCH_RIGHT_BOTTOM || c->corner == SU_TOUCH_RIGHT_TOP;
    const int top = c->corner == SU_TOUCH_LEFT_TOP || c->corner == SU_TOUCH_RIGHT_TOP;
    *x = right ? l->right - c->x * l->scale : l->left + c->x * l->scale;
    *y = top ? l->top + c->y * l->scale : l->bottom - c->y * l->scale;
}

static int in_area(const Layout *l, const SuTouchControl *c, float x, float y) {
    x /= l->width;
    y /= l->height;
    return x >= c->area[0] && y >= c->area[1] && x < c->area[0] + c->area[2] && y < c->area[1] + c->area[3];
}

/* The free control a new contact at (x, y) belongs to: the button or fixed stick it is nearest to in proportion to its
 * size, else an area; -1 for none. */
static int hit(const SuTouch *t, const Layout *l, float x, float y) {
    float best = 1.0f;
    int found = -1;
    uint32_t i;
    for (i = 0; i < t->count; i++) {
        const SuTouchControl *c = &t->control[i];
        float cx;
        float cy;
        float d;
        if ((c->flags & SU_TOUCH_DISABLED) != 0u || t->state[i].touch != 0u || c->kind == SU_TOUCH_LOOK ||
            (c->flags & SU_TOUCH_FLOATING) != 0u) {
            continue;
        }
        rest_center(l, c, &cx, &cy);
        d = hypotf(x - cx, y - cy) / ((c->radius + HIT_MARGIN) * l->scale);
        if (d <= best) {
            best = d;
            found = (int)i;
        }
    }
    for (i = 0; i < t->count && found < 0; i++) {
        const SuTouchControl *c = &t->control[i];
        if ((c->flags & SU_TOUCH_DISABLED) == 0u && t->state[i].touch == 0u &&
            (c->kind == SU_TOUCH_LOOK || (c->flags & SU_TOUCH_FLOATING) != 0u) && in_area(l, c, x, y)) {
            found = (int)i;
        }
    }
    return found;
}

static const SuInputTouch *contact(const SuInputState *s, uint32_t id) {
    uint32_t i;
    for (i = 0; id != 0u && i < SU_INPUT_MAX_TOUCHES; i++) {
        if (s->touches[i].id == id) {
            return &s->touches[i];
        }
    }
    return NULL;
}

/* Value and knob from the finger's place; the stick moves along when it follows. */
static void deflect(const SuTouchControl *c, SuTouchControlState *st, float x, float y) {
    float dx = x - st->center_x;
    float dy = y - st->center_y;
    float len = hypotf(dx, dy);
    if (len > st->radius) {
        if (c->kind == SU_TOUCH_STICK && (c->flags & SU_TOUCH_FOLLOW) != 0u) {
            st->center_x += dx * (1.0f - st->radius / len);
            st->center_y += dy * (1.0f - st->radius / len);
        }
        dx *= st->radius / len;
        dy *= st->radius / len;
    }
    st->knob_x = st->center_x + dx;
    st->knob_y = st->center_y + dy;
    st->value_x = dx / st->radius;
    st->value_y = -dy / st->radius;
}

static void take_counts(double *rem, double v, int32_t *sum) {
    double all = *rem + v;
    double whole = trunc(all);
    if (!(whole > -1e9 && whole < 1e9)) {
        whole = 0.0;
        all = 0.0;
    }
    *rem = all - whole;
    *sum = (int32_t)fmax(-2147483647.0, fmin(2147483647.0, (double)*sum + whole));
}

static void update_control(SuTouch *t, uint32_t i, const Layout *l, SuInputState *s) {
    const SuTouchControl *c = &t->control[i];
    SuTouchControlState *st = &t->state[i];
    const SuInputTouch *f = contact(s, st->touch);
    const int aims = c->kind == SU_TOUCH_STICK || (c->kind == SU_TOUCH_BUTTON && (c->flags & SU_TOUCH_AIM) != 0u);
    int lift;
    st->pressed = 0;
    st->released = 0;
    st->canceled = 0;
    st->radius = c->radius * l->scale;
    if (st->touch == 0u) {
        rest_center(l, c, &st->center_x, &st->center_y);
        st->knob_x = st->center_x;
        st->knob_y = st->center_y;
        st->value_x = st->value_y = 0.0f;
        st->down = 0;
        return;
    }
    if (f != NULL && st->down == 0u) {
        /* it was given to this control in this update */
        st->pressed = 1;
        st->down = 1;
        st->down_ns = s->sample_ns;
        t->cancel[i] = 0;
        t->last_x[i] = (float)f->start_x;
        t->last_y[i] = (float)f->start_y;
        rest_center(l, c, &st->center_x, &st->center_y);
        if ((c->flags & SU_TOUCH_FLOATING) != 0u || (c->flags & SU_TOUCH_AIM) != 0u) {
            /* a floating stick, and the aim of a button: deflection counts from where the finger landed */
            st->center_x = (float)f->start_x;
            st->center_y = (float)f->start_y;
        }
    }
    if (f != NULL && (f->flags & SU_TOUCH_CANCELED) == 0u) {
        if (aims) {
            deflect(c, st, (float)f->x, (float)f->y);
        }
        if (c->kind == SU_TOUCH_LOOK) {
            const double gain = (c->gain != 0.0f ? c->gain : 1.0f) / l->scale;
            take_counts(&t->rem_x, ((float)f->x - t->last_x[i]) * gain, &s->mouse_dx);
            take_counts(&t->rem_y, ((float)f->y - t->last_y[i]) * gain, &s->mouse_dy);
            st->knob_x = (float)f->x;
            st->knob_y = (float)f->y;
        }
        t->last_x[i] = (float)f->x;
        t->last_y[i] = (float)f->y;
    }
    /* A finger that came and went within one sample is down in this update and released in the next one. */
    lift = f == NULL || (c->flags & SU_TOUCH_DISABLED) != 0u || ((f->flags & SU_TOUCH_ENDED) != 0u && st->pressed == 0u);
    if (lift) {
        st->released = 1;
        st->canceled = t->cancel[i] != 0u || (c->flags & SU_TOUCH_DISABLED) != 0u ||
                       (f != NULL && (f->flags & SU_TOUCH_CANCELED) != 0u);
        t->cancel[i] = st->canceled;
        st->down = 0;
        st->touch = 0;
    } else if ((f->flags & SU_TOUCH_CANCELED) != 0u) {
        t->cancel[i] = 1;
    }
}

static void write_pad(SuTouch *t, const SuInputState *s, SuInputPad *p) {
    uint32_t buttons = 0;
    float stick[2][2] = {{0.0f, 0.0f}, {0.0f, 0.0f}};
    int used[2] = {0, 0};
    SuInputPad was = *p;
    uint32_t i;
    for (i = 0; i < t->count; i++) {
        const SuTouchControl *c = &t->control[i];
        const SuTouchControlState *st = &t->state[i];
        if (c->kind == SU_TOUCH_BUTTON &&
            (st->down != 0u || (st->down_ns != 0u && st->canceled == 0u && t->cancel[i] == 0u && s->sample_ns >= st->down_ns &&
                                s->sample_ns - st->down_ns < MIN_PRESS_NS))) {
            buttons |= c->pad_buttons;
        }
        if (st->down != 0u && c->stick != SU_TOUCH_NO_STICK) {
            stick[c->stick - 1u][0] = st->value_x;
            stick[c->stick - 1u][1] = st->value_y;
            used[c->stick - 1u] = 1;
        }
    }
    p->connected = 1;
    p->buttons |= buttons;
    if (used[0]) {
        p->lx = (int16_t)lrintf(stick[0][0] * 32767.0f);
        p->ly = (int16_t)lrintf(stick[0][1] * 32767.0f);
    }
    if (used[1]) {
        p->rx = (int16_t)lrintf(stick[1][0] * 32767.0f);
        p->ry = (int16_t)lrintf(stick[1][1] * 32767.0f);
    }
    if (memcmp(&was, p, sizeof was) != 0) {
        p->changed_ns = s->sample_ns;
        t->packet++;
    }
    p->packet += t->packet;
}

static int is_ui(const SuTouch *t, uint32_t id) {
    uint32_t i;
    for (i = 0; i < SU_INPUT_MAX_TOUCHES; i++) {
        if (t->ui[i] == id) {
            return 1;
        }
    }
    return 0;
}

static int captured(const SuTouch *t, uint32_t id) {
    uint32_t i;
    for (i = 0; i < t->count; i++) {
        if (t->state[i].touch == id) {
            return 1;
        }
    }
    return 0;
}

/* The finger on no control as a mouse pointer. Down and up are never in the same update, so an interface that compares
 * successive samples sees every tap. */
static void update_pointer(SuTouch *t, SuInputState *s) {
    const SuInputTouch *f = contact(s, t->pointer);
    int fresh = 0;
    uint32_t i;
    if (t->pointer_phase == POINTER_NONE || t->pointer_phase == POINTER_GONE) {
        const SuInputTouch *first = NULL;
        for (i = 0; i < SU_INPUT_MAX_TOUCHES; i++) {
            const SuInputTouch *n = &s->touches[i];
            if (n->id != 0u && (n->flags & SU_TOUCH_BEGAN) != 0u && (n->flags & SU_TOUCH_CANCELED) == 0u &&
                !captured(t, n->id) && (first == NULL || n->id < first->id)) {
                first = n;
            }
        }
        if (first != NULL) {
            t->pointer = first->id;
            t->pointer_phase = POINTER_DOWN;
            f = first;
            fresh = 1;
        } else {
            if (t->pointer_phase == POINTER_GONE) {
                s->pointer_x = t->pointer_x;
                s->pointer_y = t->pointer_y;
                s->pointer_inside = 0;
                s->flags &= ~SU_INPUT_FLAG_POINTER_VALID;
            }
            t->pointer_phase = POINTER_NONE;
            return;
        }
    }
    if (f != NULL && t->pointer_phase == POINTER_DOWN) {
        t->pointer_x = f->x;
        t->pointer_y = f->y;
    }
    s->pointer_x = t->pointer_x;
    s->pointer_y = t->pointer_y;
    s->pointer_inside = 1;
    s->flags |= SU_INPUT_FLAG_POINTER_VALID;
    s->mouse_ns = s->sample_ns;
    if (t->pointer_phase == POINTER_LIFT || f == NULL || ((f->flags & SU_TOUCH_ENDED) != 0u && !fresh)) {
        s->mouse_buttons &= ~SU_INPUT_MOUSE_LEFT;
        s->pointer_inside = f != NULL && (f->flags & SU_TOUCH_CANCELED) != 0u ? 0u : 1u; /* canceled: not a click */
        t->pointer_phase = POINTER_GONE;
        t->pointer = 0;
        return;
    }
    s->mouse_buttons |= SU_INPUT_MOUSE_LEFT;
    if ((f->flags & SU_TOUCH_ENDED) != 0u) {
        t->pointer_phase = POINTER_LIFT;
    }
}

static void end_single(SuTouch *t, const SuInputTouch *f, const Layout *l, uint64_t now) {
    SuTouchGesture *g = &t->gesture;
    const float dx = (float)(f->x - f->start_x);
    const float dy = (float)(f->y - f->start_y);
    const uint64_t took = f->changed_ns >= f->start_ns ? f->changed_ns - f->start_ns : 0u;
    if ((f->flags & SU_TOUCH_CANCELED) != 0u || t->held != 0u) {
        return;
    }
    if (t->moved == 0u && took <= TAP_NS) {
        g->x = (float)f->x;
        g->y = (float)f->y;
        g->tap = 1;
        if (t->tap_ns != 0u && now >= t->tap_ns && now - t->tap_ns <= DOUBLE_TAP_NS &&
            hypotf(g->x - t->tap_x, g->y - t->tap_y) <= DOUBLE_TAP_DISTANCE * l->scale) {
            g->tap = 2;
            t->tap_ns = 0; /* a third tap starts over */
        } else {
            t->tap_ns = now;
            t->tap_x = g->x;
            t->tap_y = g->y;
        }
    } else if (took <= SWIPE_NS && hypotf(dx, dy) >= SWIPE_DISTANCE * l->scale) {
        g->x = (float)f->start_x;
        g->y = (float)f->start_y;
        if (fabsf(dx) >= fabsf(dy)) {
            g->swipe = dx < 0.0f ? SU_TOUCH_SWIPE_LEFT : SU_TOUCH_SWIPE_RIGHT;
        } else {
            g->swipe = dy < 0.0f ? SU_TOUCH_SWIPE_UP : SU_TOUCH_SWIPE_DOWN;
        }
    }
}

static void update_gesture(SuTouch *t, const Layout *l, const SuInputState *s) {
    SuTouchGesture *g = &t->gesture;
    const SuInputTouch *a = NULL;
    const SuInputTouch *b = NULL;
    uint32_t i;
    memset(g, 0, sizeof *g);
    g->pinch = 1.0f;
    for (i = 0; i < SU_INPUT_MAX_TOUCHES; i++) {
        const SuInputTouch *f = &s->touches[i];
        if (f->id == 0u || captured(t, f->id) || is_ui(t, f->id)) {
            continue;
        }
        if (a == NULL || f->id < a->id) {
            b = a;
            a = f;
        } else if (b == NULL || f->id < b->id) {
            b = f;
        }
    }
    if (a != NULL && b != NULL && (a->flags & b->flags & SU_TOUCH_DOWN) != 0u) {
        const float dist = fmaxf(1.0f, hypotf((float)(a->x - b->x), (float)(a->y - b->y)));
        if (t->pinch_a == a->id && t->pinch_b == b->id) {
            g->pinch = dist / t->pinch_distance;
        }
        t->pinch_a = a->id;
        t->pinch_b = b->id;
        t->pinch_distance = dist;
        g->pinch_x = (float)(a->x + b->x) * 0.5f;
        g->pinch_y = (float)(a->y + b->y) * 0.5f;
        t->free_touch = 0; /* neither finger taps or swipes any more */
        return;
    }
    t->pinch_a = t->pinch_b = 0;
    if (a == NULL) {
        t->free_touch = 0;
        return;
    }
    if ((a->flags & SU_TOUCH_BEGAN) != 0u) {
        t->free_touch = a->id;
        t->moved = 0;
        t->held = 0;
        t->free_x = (float)a->start_x;
        t->free_y = (float)a->start_y;
    }
    if (t->free_touch != a->id) {
        return;
    }
    if (t->moved == 0u && hypotf((float)(a->x - a->start_x), (float)(a->y - a->start_y)) > TAP_DISTANCE * l->scale) {
        t->moved = 1;
    }
    if (t->moved != 0u) {
        g->drag_x = (float)a->x - t->free_x;
        g->drag_y = (float)a->y - t->free_y;
        t->free_x = (float)a->x;
        t->free_y = (float)a->y;
    }
    if ((a->flags & SU_TOUCH_ENDED) != 0u) {
        end_single(t, a, l, s->sample_ns);
        t->free_touch = 0;
    } else if (t->moved == 0u && t->held == 0u && s->sample_ns >= a->start_ns && s->sample_ns - a->start_ns >= HOLD_NS) {
        t->held = 1;
        g->hold = 1;
        g->x = (float)a->x;
        g->y = (float)a->y;
    }
}

uint32_t su_touch_update(SuTouch *t, const SuTouchScreen *screen, const SuTouchRect *ui, uint32_t ui_count,
                         SuInputState *s, uint32_t pad) {
    Layout l;
    uint32_t i;
    uint32_t k;
    if (t == NULL || screen == NULL || s == NULL || (ui == NULL && ui_count > 0u) || pad > SU_INPUT_MAX_PADS ||
        screen->width == 0u || screen->height == 0u || !(screen->scale >= 0.0f && screen->scale < 1000.0f)) {
        return SU_E_INVALID_ARGUMENT;
    }
    l.width = (float)screen->width;
    l.height = (float)screen->height;
    l.scale = screen->scale > 0.0f ? screen->scale : 1.0f;
    l.left = l.top = 0.0f;
    l.right = l.width;
    l.bottom = l.height;
    if (screen->safe_width != 0u && screen->safe_height != 0u) {
        l.left = (float)screen->safe_x;
        l.top = (float)screen->safe_y;
        l.right = l.left + (float)screen->safe_width;
        l.bottom = l.top + (float)screen->safe_height;
    }
    for (i = 0; i < SU_INPUT_MAX_TOUCHES; i++) {
        if (t->ui[i] != 0u && contact(s, t->ui[i]) == NULL) {
            t->ui[i] = 0;
        }
    }
    /* new contacts, oldest first */
    for (;;) {
        const SuInputTouch *n = NULL;
        int on_ui = 0;
        int c;
        for (i = 0; i < SU_INPUT_MAX_TOUCHES; i++) {
            const SuInputTouch *f = &s->touches[i];
            if (f->id != 0u && (f->flags & SU_TOUCH_BEGAN) != 0u && !captured(t, f->id) && !is_ui(t, f->id) &&
                f->id > t->last_seen && (n == NULL || f->id < n->id)) {
                n = f;
            }
        }
        if (n == NULL) {
            break;
        }
        t->last_seen = n->id;
        for (k = 0; k < ui_count; k++) {
            on_ui |= (float)n->start_x >= ui[k].x && (float)n->start_y >= ui[k].y &&
                     (float)n->start_x < ui[k].x + ui[k].width && (float)n->start_y < ui[k].y + ui[k].height;
        }
        if (on_ui) {
            for (k = 0; k < SU_INPUT_MAX_TOUCHES && t->ui[k] != 0u; k++) {
            }
            if (k < SU_INPUT_MAX_TOUCHES) {
                t->ui[k] = n->id;
            }
            continue;
        }
        c = (n->flags & SU_TOUCH_CANCELED) != 0u ? -1 : hit(t, &l, (float)n->start_x, (float)n->start_y);
        if (c >= 0) {
            t->state[c].touch = n->id;
        }
    }
    update_gesture(t, &l, s);
    update_pointer(t, s);
    for (i = 0; i < t->count; i++) {
        update_control(t, i, &l, s);
    }
    if (pad < SU_INPUT_MAX_PADS) {
        write_pad(t, s, &s->pads[pad]);
    }
    return SU_OK;
}

const SuTouchControlState *su_touch_state(const SuTouch *t, uint32_t id) {
    int i = find(t, id);
    return i < 0 ? NULL : &t->state[i];
}

uint32_t su_touch_enable(SuTouch *t, uint32_t id, int enabled) {
    int i = find(t, id);
    if (i < 0) {
        return SU_E_INVALID_ARGUMENT;
    }
    if (enabled) {
        t->control[i].flags &= ~SU_TOUCH_DISABLED;
    } else {
        t->control[i].flags |= SU_TOUCH_DISABLED;
    }
    return SU_OK;
}

uint32_t su_touch_cancel(SuTouch *t, uint32_t id, int cancel) {
    int i = find(t, id);
    if (i < 0 || t->state[i].down == 0u) {
        return SU_E_INVALID_ARGUMENT;
    }
    t->cancel[i] = cancel != 0;
    return SU_OK;
}
