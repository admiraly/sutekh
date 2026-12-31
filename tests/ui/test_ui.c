/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#include "sutekh/ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../render/hud_font_fixture.h"

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "%d: %s\n", __LINE__, #expr); exit(1); } } while (0)

#ifdef SU_UI_WRAP_ALLOC
static uint32_t allocations;
static int track;
void *__real_malloc(size_t size);
void *__real_calloc(size_t count, size_t size);
void *__real_realloc(void *ptr, size_t size);
void *__wrap_malloc(size_t size) {
    allocations += (uint32_t)track;
    return __real_malloc(size);
}
void *__wrap_calloc(size_t count, size_t size) {
    allocations += (uint32_t)track;
    return __real_calloc(count, size);
}
void *__wrap_realloc(void *ptr, size_t size) {
    allocations += (uint32_t)track;
    return __real_realloc(ptr, size);
}
#endif

static uint32_t clipboard_get(void *user, char *out, size_t capacity, size_t *required) {
    const char *text = user;
    *required = strlen(text) + 1u;
    if (capacity < *required) {
        return SU_E_RESOURCE_LIMIT;
    }
    memcpy(out, text, *required);
    return SU_OK;
}

static uint32_t clipboard_set(void *user, const char *text) {
    char *clipboard = user;
    size_t bytes = strlen(text) + 1u;
    if (bytes > 32u) {
        return SU_E_RESOURCE_LIMIT;
    }
    memcpy(clipboard, text, bytes);
    return SU_OK;
}

static SuUiNode box(uint32_t id, uint32_t kind, float width, float height) {
    SuUiNode node = {0};
    node.id = id;
    node.kind = kind;
    node.width = (SuUiSize){SU_UI_FIXED, width};
    node.height = (SuUiSize){SU_UI_FIXED, height};
    node.rgba = UINT32_C(0xffffffff);
    return node;
}

typedef struct TestUi {
    SuUi *ui;
    SuUiFrame frame;
    SuInputState input;
    SuInputText text;
    float scroll, slider;
    char first[12], second[12], clipboard[32];
    SuHudVertex verts[128];
    SuHudBatch batches[16];
    SuHud hud;
    uint32_t count;
} TestUi;

static void declare_layout(TestUi *t) {
    SuUiNode root = box(1u, SU_UI_PANEL, 100.0f, 100.0f);
    root.direction = SU_UI_COLUMN;
    root.label = "\xc3\xa4";
    root.text_size = 8.0f;
    root.text_rgba = UINT32_C(0xffffffff);
    REQUIRE(su_ui_push(t->ui, &root) == SU_OK);
    SuUiNode row = box(2u, SU_UI_PANEL, 100.0f, 15.0f);
    row.gap = 4u;
    for (uint32_t i = 0; i < 2u; ++i) {
        row.id = 2u + i;
        REQUIRE(su_ui_push(t->ui, &row) == SU_OK);
        SuUiNode cell = box(4u + 2u * i, SU_UI_BUTTON, 0.0f, 15.0f);
        cell.width = (SuUiSize){SU_UI_FRACTION, 0.5f};
        REQUIRE(su_ui_add(t->ui, &cell) == SU_OK);
        ++cell.id;
        cell.width = (SuUiSize){SU_UI_GROW, 0.0f};
        REQUIRE(su_ui_add(t->ui, &cell) == SU_OK);
        REQUIRE(su_ui_pop(t->ui) == SU_OK);
    }
    SuUiNode scroll = box(8u, SU_UI_SCROLL, 100.0f, 25.0f);
    scroll.direction = SU_UI_COLUMN;
    scroll.value = &t->scroll;
    REQUIRE(su_ui_push(t->ui, &scroll) == SU_OK);
    for (uint32_t i = 0; i < 3u; ++i) {
        SuUiNode entry = box(9u + i, SU_UI_BUTTON, 60.0f, 20.0f);
        REQUIRE(su_ui_add(t->ui, &entry) == SU_OK);
    }
    REQUIRE(su_ui_pop(t->ui) == SU_OK);
    SuUiNode slider = box(12u, SU_UI_SLIDER, 100.0f, 10.0f);
    slider.value = &t->slider;
    REQUIRE(su_ui_add(t->ui, &slider) == SU_OK);
    SuUiNode field = box(13u, SU_UI_TEXT_INPUT, 100.0f, 12.0f);
    field.edit = t->first;
    field.edit_capacity = sizeof t->first;
    REQUIRE(su_ui_add(t->ui, &field) == SU_OK);
    ++field.id;
    field.edit = t->second;
    REQUIRE(su_ui_add(t->ui, &field) == SU_OK);
    REQUIRE(su_ui_pop(t->ui) == SU_OK);
}

static void step(TestUi *t, int32_t x, int32_t y, uint32_t buttons) {
    t->input.pointer_x = x;
    t->input.pointer_y = y;
    t->input.mouse_buttons = buttons;
    t->input.pointer_inside = 1u;
    REQUIRE(su_ui_begin(t->ui, &t->frame) == SU_OK);
    declare_layout(t);
    su_hud_begin(&t->hud, t->verts, 128u, t->frame.pixel_width, t->frame.pixel_height);
    t->count = 0u;
    REQUIRE(su_ui_end(t->ui, &t->hud, t->batches, 16u, &t->count) == SU_OK);
    t->input.wheel = 0;
    t->text = (SuInputText){0};
}

static SuUiResult result(TestUi *t, uint32_t id) {
    SuUiResult node;
    REQUIRE(su_ui_result(t->ui, id, &node) == SU_OK);
    return node;
}

static void key(TestUi *t, uint32_t scan, int ctrl) {
    su_input_set_key(&t->input, scan, 1);
    su_input_set_key(&t->input, SU_KEY_LCTRL, ctrl);
    step(t, 99, 99, 0);
    su_input_set_key(&t->input, scan, 0);
    su_input_set_key(&t->input, SU_KEY_LCTRL, 0);
}

int main(void) {
    TestUi t = {0};
    size_t bytes = su_ui_memory_size(14u);
    void *arena = malloc(bytes);
    REQUIRE(arena != NULL);
    REQUIRE(su_ui_init(arena, bytes - 1u, 14u, &t.ui) == SU_E_RESOURCE_LIMIT);
    REQUIRE(su_ui_init(arena, bytes, 14u, &t.ui) == SU_OK);
    t.input.flags = SU_INPUT_FLAG_POINTER_VALID;
    t.frame.input = &t.input;
    t.frame.text = &t.text;
    t.frame.pixel_width = 200u;
    t.frame.pixel_height = 200u;
    t.frame.pixel_density = 2.0f;
    t.frame.clipboard = (SuUiClipboard){t.clipboard, clipboard_get, clipboard_set};

    step(&t, 2, 2, SU_INPUT_MOUSE_LEFT);
    REQUIRE((result(&t, 4).flags & (SU_UI_HOVERED | SU_UI_PRESSED)) == (SU_UI_HOVERED | SU_UI_PRESSED));
    REQUIRE(result(&t, 4).rect.width == 48.0f);
    REQUIRE(result(&t, 5).rect.x == 52.0f && result(&t, 5).rect.width == 48.0f);
    REQUIRE(result(&t, 7).rect.x == 52.0f && result(&t, 7).rect.y == 15.0f);
    step(&t, 2, 2, 0);
    REQUIRE((result(&t, 4).flags & SU_UI_CLICKED) != 0u);

    t.input.wheel = -120;
    step(&t, 2, 38, 0);
    REQUIRE(t.scroll == 32.0f);
    REQUIRE(result(&t, 11).rect.y == 38.0f && result(&t, 11).clip.height == 25.0f);
    REQUIRE((result(&t, 11).flags & SU_UI_HOVERED) != 0u);
    step(&t, 2, 56, 0);
    REQUIRE((result(&t, 11).flags & SU_UI_HOVERED) == 0u);
    REQUIRE(t.count == 3u && (t.batches[1].flags & SU_HUD_BATCH_SCISSOR) != 0u);
    REQUIRE(t.batches[1].scissor_y == 60 && t.batches[1].scissor_h == 50u);

    step(&t, 25, 60, SU_INPUT_MOUSE_LEFT);
    REQUIRE(t.slider == 0.25f);
    step(&t, 124, 60, SU_INPUT_MOUSE_LEFT);
    REQUIRE(t.slider == 1.0f && (result(&t, 12).flags & SU_UI_CHANGED) != 0u);
    step(&t, 124, 60, 0);
    REQUIRE((result(&t, 12).flags & SU_UI_CLICKED) == 0u);

    t.text = (SuInputText){.bytes = 7u, .utf8 = "A\xc3\xa4" "\xf0\x9f\x98\x80"};
    step(&t, 3, 66, SU_INPUT_MOUSE_LEFT);
    REQUIRE(su_ui_text_focus(t.ui) == 13u && strcmp(t.first, "A\xc3\xa4" "\xf0\x9f\x98\x80") == 0);
    key(&t, SU_KEY_BACKSPACE, 0);
    REQUIRE(strcmp(t.first, "A\xc3\xa4") == 0);
    key(&t, SU_KEY_LEFT, 0);
    t.text = (SuInputText){.bytes = 1u, .utf8 = "V"};
    step(&t, 3, 66, 0);
    REQUIRE(strcmp(t.first, "AV\xc3\xa4") == 0);
    key(&t, SU_KEY_C, 1);
    REQUIRE(strcmp(t.clipboard, t.first) == 0);
    key(&t, SU_KEY_TAB, 0);
    REQUIRE(su_ui_text_focus(t.ui) == 14u && (result(&t, 14).flags & SU_UI_FOCUSED) != 0u);
    key(&t, SU_KEY_V, 1);
    REQUIRE(strcmp(t.second, t.first) == 0);
    key(&t, SU_KEY_A, 1);
    t.text = (SuInputText){.bytes = 2u, .utf8 = "\xc3\xb6"};
    step(&t, 3, 66, 0);
    REQUIRE(strcmp(t.second, "\xc3\xb6") == 0);
    key(&t, SU_KEY_ENTER, 0);
    REQUIRE(su_ui_text_focus(t.ui) == 0u && (result(&t, 14).flags & SU_UI_SUBMITTED) != 0u);
    step(&t, 3, 66, SU_INPUT_MOUSE_LEFT);
    t.input.flags |= SU_INPUT_FLAG_FOCUS_LOST;
    step(&t, 3, 66, 0);
    REQUIRE(su_ui_text_focus(t.ui) == 0u && result(&t, 13).flags == 0u);
    t.input.flags = SU_INPUT_FLAG_POINTER_VALID;

    uint8_t font_bytes[FONT_BYTES];
    SuHudFont font;
    fixture_font(font_bytes);
    REQUIRE(su_hud_font_open(font_bytes, sizeof font_bytes, &font) == SU_OK);
    t.frame.font = &font;
    t.frame.font_texture = 1u;
#ifdef SU_UI_WRAP_ALLOC
    track = 1;
#endif
    for (uint32_t i = 0; i < 240u; ++i) {
        t.input.wheel = (i % 2u == 0u) ? 120 : -120;
        step(&t, 2, 40, 0);
    }
#ifdef SU_UI_WRAP_ALLOC
    track = 0;
    REQUIRE(allocations == 0u);
#endif
    REQUIRE(su_ui_begin(t.ui, &t.frame) == SU_OK);
    declare_layout(&t);
    uint32_t old_vertices = t.hud.count;
    uint32_t old_batches = t.count;
    REQUIRE(su_ui_end(t.ui, &t.hud, t.batches, t.count, &t.count) == SU_E_RESOURCE_LIMIT);
    REQUIRE(t.hud.count == old_vertices && t.count == old_batches);
    REQUIRE(su_ui_begin(t.ui, &t.frame) == SU_OK);
    SuUiNode leaf = box(1u, SU_UI_PANEL, 10.0f, 10.0f);
    REQUIRE(su_ui_add(t.ui, &leaf) == SU_OK);
    REQUIRE(su_ui_add(t.ui, &leaf) == SU_E_DUPLICATE_KEY);
    REQUIRE(su_ui_end(t.ui, NULL, NULL, 0, NULL) == SU_E_DUPLICATE_KEY);
    REQUIRE(su_ui_begin(t.ui, &t.frame) == SU_OK);
    REQUIRE(su_ui_add(t.ui, &leaf) == SU_OK);
    REQUIRE(su_ui_end(t.ui, NULL, NULL, 0, NULL) == SU_OK);

    /* Atlas UV sub-rect, 2D lines, and gamepad focus/slider navigation. */
    {
        float uv[4] = {0.25f, 0.5f, 0.75f, 1.0f};
        SuUiNode img = box(200u, SU_UI_PANEL, 16.0f, 16.0f);
        img.texture = 99u;
        img.rgba = 0xFFFFFFFFu;
        su_hud_begin(&t.hud, t.verts, (uint32_t)(sizeof t.verts / sizeof t.verts[0]),
                     t.frame.pixel_width, t.frame.pixel_height);
        t.count = 0u;
        REQUIRE(su_ui_begin(t.ui, &t.frame) == SU_OK);
        REQUIRE(su_ui_add_uv(t.ui, &img, uv) == SU_OK);
        REQUIRE(su_ui_line(t.ui, 10.0f, 10.0f, 90.0f, 50.0f, 2.0f, 0xFF00FF00u) == SU_OK);
        REQUIRE(su_ui_end(t.ui, &t.hud, t.batches, 64u, &t.count) == SU_OK);
        REQUIRE(t.count == 2u && t.batches[0].texture == 99u && t.batches[1].texture == 0u);
        REQUIRE(t.verts[0].uv[0] == 0.25f && t.verts[0].uv[1] == 0.5f);
        REQUIRE(t.verts[2].uv[0] == 0.75f && t.verts[2].uv[1] == 1.0f);

        /* Gamepad directional focus, button click, and slider adjustment. */
        t.slider = 0.5f;
        memset(&t.input, 0, sizeof t.input);
        t.input.pads[0].connected = 1u;
        t.input.pads[0].buttons = SU_PAD_DPAD_DOWN;
        step(&t, 0, 0, 0);
        uint32_t first_nav = su_ui_nav_focus(t.ui);
        REQUIRE(first_nav != 0u && (result(&t, first_nav).flags & SU_UI_NAV_FOCUSED) != 0u);

        /* Focus the slider explicitly and nudge it right with D-pad. */
        REQUIRE(su_ui_set_nav_focus(t.ui, 12u) == SU_OK);
        t.input.pads[0].buttons = 0u;
        step(&t, 0, 0, 0);
        t.input.pads[0].buttons = SU_PAD_DPAD_RIGHT;
        step(&t, 0, 0, 0);
        REQUIRE(t.slider > 0.54f && t.slider < 0.56f && (result(&t, 12u).flags & SU_UI_CHANGED) != 0u);

        /* Focus the button and press A to click it. */
        REQUIRE(su_ui_set_nav_focus(t.ui, 11u) == SU_OK);
        t.input.pads[0].buttons = 0u;
        step(&t, 0, 0, 0);
        t.input.pads[0].buttons = SU_PAD_A;
        step(&t, 0, 0, 0);
        REQUIRE((result(&t, 11u).flags & SU_UI_CLICKED) != 0u);
    }

    free(arena);
    return 0;
}
