/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#include "sutekh/ui.h"

#include <math.h>
#include "platform/su_input_text.h"

#define CLAY_DISABLE_SIMD
#define CLAY_IMPLEMENTATION
#include <clay.h>

#define UI_NONE UINT32_MAX
#define UI_MAX_NODES 4096u
#define UI_MAX_SCROLL 10u /* Clay 0.14 scroll registrations */
#define UI_SCROLL_ID (UI_MAX_NODES + 1u)
#define UI_MAX_LINES 512u
#define UI_PAD_STICK_THRESH 16384

typedef struct UiLine {
    float x0, y0, x1, y1, thickness;
    uint32_t rgba;
} UiLine;

typedef struct UiItem {
    SuUiNode node;
    SuUiResult result;
    SuUiRect layout;
    float uv_rect[4];
    float shift_y, scroll_max;
    uint32_t parent, clay_id;
    bool overlay;
    bool has_uv;
} UiItem;

struct SuUi {
    Clay_Context *clay;
    UiItem *items;
    uint32_t *ids;
    SuUiFrame frame;
    SuInputState input, previous;
    SuInputText text;
    UiLine lines[UI_MAX_LINES];
    uint32_t line_count;
    uint32_t capacity, count, parent, scroll_count, error, focus, active, nav_focus;
    size_t caret;
    bool building, ready, select_all;
};

static size_t align_size(size_t size) {
    const size_t alignment = _Alignof(max_align_t);
    return (size + alignment - 1u) / alignment * alignment;
}

static size_t arena_offset(uint32_t capacity) {
    return align_size(sizeof(SuUi)) + align_size(sizeof(UiItem) * capacity +
                                                sizeof(uint32_t) * (2u * capacity + 1u));
}

static void set_clay_capacity(uint32_t capacity) {
    /* Keep a small minimum for Clay's auxiliary arrays and space for its implicit root. */
    Clay_SetMaxElementCount((int32_t)capacity + 32);
}

size_t su_ui_memory_size(uint32_t capacity) {
    if (capacity == 0u || capacity > UI_MAX_NODES) {
        return 0u;
    }
    Clay_Context *previous = Clay_GetCurrentContext();
    Clay_SetCurrentContext(NULL);
    set_clay_capacity(capacity);
    size_t size = arena_offset(capacity) + Clay_MinMemorySize();
    Clay_SetCurrentContext(previous);
    return size;
}

static void clay_error(Clay_ErrorData data) {
    SuUi *ui = data.userData;
    ui->error = SU_E_INTERNAL;
}

uint32_t su_ui_init(void *memory, size_t bytes, uint32_t capacity, SuUi **out) {
    if (out == NULL) {
        return SU_E_INVALID_ARGUMENT;
    }
    *out = NULL;
    size_t need = su_ui_memory_size(capacity);
    if (memory == NULL || (uintptr_t)memory % _Alignof(max_align_t) != 0u || need == 0u) {
        return SU_E_INVALID_ARGUMENT;
    }
    if (bytes < need) {
        return SU_E_RESOURCE_LIMIT;
    }
    SuUi *ui = memory;
    memset(ui, 0, sizeof *ui);
    ui->capacity = capacity;
    ui->items = (UiItem *)((char *)memory + align_size(sizeof *ui));
    ui->ids = (uint32_t *)(ui->items + capacity);
    size_t offset = arena_offset(capacity);
    Clay_Context *previous = Clay_GetCurrentContext();
    Clay_SetCurrentContext(NULL);
    ui->clay = Clay_Initialize(Clay_CreateArenaWithCapacityAndMemory(need - offset, (char *)memory + offset),
                              (Clay_Dimensions){1.0f, 1.0f}, (Clay_ErrorHandler){clay_error, ui});
    if (ui->clay != NULL) {
        Clay_SetCullingEnabled(false);
    }
    Clay_SetCurrentContext(previous);
    if (ui->clay == NULL || ui->error != SU_OK) {
        return SU_E_INTERNAL;
    }
    *out = ui;
    return SU_OK;
}

uint32_t su_ui_begin(SuUi *ui, const SuUiFrame *frame) {
    if (ui == NULL || ui->building || frame == NULL || frame->reserved != 0u ||
        frame->pixel_width == 0u || frame->pixel_height == 0u ||
        frame->pixel_width >= INT32_MAX || frame->pixel_height >= INT32_MAX ||
        !isfinite(frame->pixel_density) || frame->pixel_density <= 0.0f ||
        !isfinite((float)frame->pixel_width / frame->pixel_density) ||
        !isfinite((float)frame->pixel_height / frame->pixel_density) ||
        (frame->text != NULL && (frame->text->bytes >= SU_INPUT_TEXT_CAPACITY ||
                                 frame->text->utf8[frame->text->bytes] != '\0'))) {
        return SU_E_INVALID_ARGUMENT;
    }
    ui->frame = *frame;
    ui->input = frame->input != NULL ? *frame->input : (SuInputState){0};
    ui->text = frame->text != NULL ? *frame->text : (SuInputText){0};
    memset(ui->ids, 0, sizeof(*ui->ids) * (2u * ui->capacity + 1u));
    ui->building = true;
    ui->ready = false;
    ui->count = 0u;
    ui->line_count = 0u;
    ui->scroll_count = 0u;
    ui->parent = UI_NONE;
    ui->error = SU_OK;
    Clay_Context *previous = Clay_GetCurrentContext();
    Clay_SetCurrentContext(ui->clay);
    Clay_SetLayoutDimensions((Clay_Dimensions){(float)frame->pixel_width / frame->pixel_density,
                                              (float)frame->pixel_height / frame->pixel_density});
    Clay_BeginLayout();
    Clay_SetCurrentContext(previous);
    return SU_OK;
}

static uint32_t *id_slot(const SuUi *ui, uint32_t id) {
    const uint32_t slots = 2u * ui->capacity + 1u;
    uint32_t slot = (id * UINT32_C(2654435761)) % slots;
    while (ui->ids[slot] != 0u && ui->items[ui->ids[slot] - 1u].node.id != id) {
        slot = (slot + 1u) % slots;
    }
    return &ui->ids[slot];
}

static bool size_valid(SuUiSize size) {
    return size.mode <= SU_UI_FRACTION && isfinite(size.value) && size.value >= 0.0f &&
           (size.mode != SU_UI_FRACTION || size.value <= 1.0f);
}

static Clay_SizingAxis sizing(SuUiSize size, float intrinsic) {
    switch (size.mode) {
        case SU_UI_FIT: return CLAY_SIZING_FIT(fmaxf(size.value, intrinsic), 0.0f); /* 0: no maximum */
        case SU_UI_GROW: return CLAY_SIZING_GROW(fmaxf(size.value, intrinsic), 0.0f);
        case SU_UI_FIXED: return CLAY_SIZING_FIXED(size.value);
        default: return CLAY_SIZING_PERCENT(size.value);
    }
}

static SuHudTextStyle text_style(const SuUi *ui, const SuUiNode *node) {
    return (SuHudTextStyle){node->text_size, ui->frame.pixel_density, 0.0f, node->text_rgba};
}

uint32_t su_ui_push(SuUi *ui, const SuUiNode *node) {
    if (ui == NULL || !ui->building) {
        return SU_E_INVALID_ARGUMENT;
    }
    if (ui->error != SU_OK) {
        return ui->error;
    }
    const UiItem *parent = ui->parent != UI_NONE ? &ui->items[ui->parent] : NULL;
    if (node == NULL || node->id == 0u || node->kind > SU_UI_OVERLAY || node->direction > SU_UI_COLUMN ||
        node->reserved != 0u ||
        !size_valid(node->width) || !size_valid(node->height) ||
        !isfinite(node->text_size) || node->text_size < 0.0f ||
        !isfinite(node->border) || node->border < 0.0f ||
        !isfinite(node->offset_x) || !isfinite(node->offset_y) ||
        ((node->kind == SU_UI_SCROLL || node->kind == SU_UI_SLIDER) &&
         (node->value == NULL || !isfinite(*node->value))) ||
        (node->kind == SU_UI_TEXT_INPUT &&
         (node->edit == NULL || node->edit_capacity == 0u ||
          memchr(node->edit, '\0', node->edit_capacity) == NULL || !su_utf8_valid(node->edit))) ||
        (node->kind == SU_UI_OVERLAY && parent != NULL && parent->overlay)) {
        return ui->error = SU_E_INVALID_ARGUMENT;
    }
    if (ui->count == ui->capacity || (node->kind == SU_UI_SCROLL && ui->scroll_count == UI_MAX_SCROLL)) {
        return ui->error = SU_E_RESOURCE_LIMIT;
    }
    uint32_t *slot = id_slot(ui, node->id);
    if (*slot != 0u) {
        return ui->error = SU_E_DUPLICATE_KEY;
    }
    uint32_t index = ui->count++;
    *slot = index + 1u;
    UiItem *item = &ui->items[index];
    *item = (UiItem){0};
    item->node = *node;
    item->parent = ui->parent;
    item->overlay = node->kind == SU_UI_OVERLAY || (parent != NULL && parent->overlay);
    ui->parent = index;

    /* Layout IDs are private to the adapter. The fixed scroll ID range bounds Clay's persistent
     * registrations even when the caller replaces every scroll widget between frames. */
    item->clay_id = node->kind == SU_UI_SCROLL ? UI_SCROLL_ID + ui->scroll_count++ : index + 1u;
    Clay_ElementDeclaration decl = {0};
    decl.id.id = item->clay_id;
    decl.layout.layoutDirection = node->direction == SU_UI_COLUMN ? CLAY_TOP_TO_BOTTOM : CLAY_LEFT_TO_RIGHT;
    decl.layout.padding = (Clay_Padding){node->padding, node->padding, node->padding, node->padding};
    decl.layout.childGap = node->gap;
    SuHudTextMetrics metrics = {0};
    const char *label = node->kind == SU_UI_TEXT_INPUT ? node->edit : node->label;
    if (label != NULL && ui->frame.font != NULL && node->text_size > 0.0f) {
        metrics = su_hud_font_measure(ui->frame.font, text_style(ui, node), label);
        if (node->kind == SU_UI_TEXT_INPUT) {
            metrics.height = metrics.line_height;
        }
    }
    float pad = 2.0f * (float)node->padding;
    decl.layout.sizing.width = sizing(node->width, metrics.width + pad);
    decl.layout.sizing.height = sizing(node->height, metrics.height + pad);
    decl.clip.vertical = node->kind == SU_UI_SCROLL;
    if (node->kind == SU_UI_OVERLAY) {
        decl.floating.attachTo = parent == NULL ? CLAY_ATTACH_TO_ROOT : CLAY_ATTACH_TO_PARENT;
        decl.floating.attachPoints.parent = parent == NULL ? CLAY_ATTACH_POINT_LEFT_TOP : CLAY_ATTACH_POINT_LEFT_BOTTOM;
        decl.floating.offset = (Clay_Vector2){node->offset_x, node->offset_y};
        decl.floating.zIndex = (int16_t)(index + 1u);
    }
    Clay_Context *previous = Clay_GetCurrentContext();
    Clay_SetCurrentContext(ui->clay);
    Clay__OpenElement();
    Clay__ConfigureOpenElement(decl);
    Clay_SetCurrentContext(previous);
    return ui->error;
}

uint32_t su_ui_pop(SuUi *ui) {
    if (ui == NULL || !ui->building) {
        return SU_E_INVALID_ARGUMENT;
    }
    if (ui->error != SU_OK) {
        return ui->error;
    }
    if (ui->parent == UI_NONE) {
        return ui->error = SU_E_INVALID_ARGUMENT;
    }
    Clay_Context *previous = Clay_GetCurrentContext();
    Clay_SetCurrentContext(ui->clay);
    Clay__CloseElement();
    Clay_SetCurrentContext(previous);
    ui->parent = ui->items[ui->parent].parent;
    return ui->error;
}

uint32_t su_ui_add(SuUi *ui, const SuUiNode *node) {
    uint32_t status = su_ui_push(ui, node);
    return status == SU_OK ? su_ui_pop(ui) : status;
}

uint32_t su_ui_push_uv(SuUi *ui, const SuUiNode *node, const float uv_rect[4]) {
    if (uv_rect != NULL &&
        (!isfinite(uv_rect[0]) || !isfinite(uv_rect[1]) || !isfinite(uv_rect[2]) || !isfinite(uv_rect[3]))) {
        if (ui != NULL && ui->building) {
            ui->error = SU_E_INVALID_ARGUMENT;
        }
        return SU_E_INVALID_ARGUMENT;
    }
    uint32_t status = su_ui_push(ui, node);
    if (status == SU_OK && uv_rect != NULL) {
        UiItem *item = &ui->items[ui->parent];
        item->has_uv = true;
        memcpy(item->uv_rect, uv_rect, sizeof item->uv_rect);
    }
    return status;
}

uint32_t su_ui_add_uv(SuUi *ui, const SuUiNode *node, const float uv_rect[4]) {
    uint32_t status = su_ui_push_uv(ui, node, uv_rect);
    return status == SU_OK ? su_ui_pop(ui) : status;
}

uint32_t su_ui_line(SuUi *ui, float x0, float y0, float x1, float y1, float thickness, uint32_t rgba) {
    if (ui == NULL || !ui->building) {
        return SU_E_INVALID_ARGUMENT;
    }
    if (ui->error != SU_OK) {
        return ui->error;
    }
    if (!isfinite(x0) || !isfinite(y0) || !isfinite(x1) || !isfinite(y1) ||
        !isfinite(thickness) || thickness <= 0.0f) {
        return ui->error = SU_E_INVALID_ARGUMENT;
    }
    if (ui->line_count >= UI_MAX_LINES) {
        return ui->error = SU_E_RESOURCE_LIMIT;
    }
    ui->lines[ui->line_count++] = (UiLine){x0, y0, x1, y1, thickness, rgba};
    return SU_OK;
}

static SuUiRect intersect(SuUiRect a, SuUiRect b) {
    float x = fmaxf(a.x, b.x);
    float y = fmaxf(a.y, b.y);
    return (SuUiRect){x, y, fmaxf(0.0f, fminf(a.x + a.width, b.x + b.width) - x),
                          fmaxf(0.0f, fminf(a.y + a.height, b.y + b.height) - y)};
}

static bool contains(SuUiRect rect, float x, float y) {
    return x >= rect.x && x < rect.x + rect.width && y >= rect.y && y < rect.y + rect.height;
}

static float clamp_value(float value, float maximum) {
    return fminf(fmaxf(value, 0.0f), maximum);
}

/* Clay measures scroll contents without offsets. Apply offsets before testing and painting so
 * wheel motion can be routed against the current tree, including newly opened overlays. */
static void place_items(SuUi *ui) {
    SuUiRect viewport = {0.0f, 0.0f, (float)ui->frame.pixel_width / ui->frame.pixel_density,
                                     (float)ui->frame.pixel_height / ui->frame.pixel_density};
    for (uint32_t i = 0; i < ui->count; ++i) {
        UiItem *item = &ui->items[i];
        UiItem *parent = item->parent == UI_NONE ? NULL : &ui->items[item->parent];
        item->shift_y = parent == NULL ? 0.0f : parent->shift_y;
        if (parent != NULL && parent->node.kind == SU_UI_SCROLL) {
            item->shift_y -= *parent->node.value;
        }
        item->result.rect = item->layout;
        item->result.rect.y += item->shift_y;
        item->result.clip = viewport;
        if (parent != NULL && item->node.kind != SU_UI_OVERLAY) {
            item->result.clip = parent->result.clip;
            if (parent->node.kind == SU_UI_SCROLL) {
                item->result.clip = intersect(item->result.clip, parent->result.rect);
            }
        }
    }
}

static UiItem *pick(SuUi *ui, float x, float y) {
    UiItem *hit = NULL;
    for (uint32_t i = 0; i < ui->count; ++i) {
        UiItem *item = &ui->items[i];
        if ((hit == NULL || item->overlay || !hit->overlay) &&
            contains(item->result.rect, x, y) && contains(item->result.clip, x, y)) {
            hit = item;
        }
    }
    return hit;
}

static UiItem *find(const SuUi *ui, uint32_t id) {
    uint32_t slot = id != 0u ? *id_slot(ui, id) : 0u;
    return slot != 0u ? &ui->items[slot - 1u] : NULL;
}

static UiItem *control_at(SuUi *ui, UiItem *hit) {
    while (hit != NULL) {
        switch (hit->node.kind) {
            case SU_UI_BUTTON:
            case SU_UI_SLIDER:
            case SU_UI_TEXT_INPUT: return hit;
            case SU_UI_OVERLAY: return NULL;
            default: break;
        }
        hit = hit->parent == UI_NONE ? NULL : &ui->items[hit->parent];
    }
    return NULL;
}

static bool pressed_key(const SuUi *ui, uint32_t key) {
    return su_input_key_down(&ui->input, key) && !su_input_key_down(&ui->previous, key);
}

static void set_focus(SuUi *ui, UiItem *item) {
    ui->focus = item != NULL ? item->node.id : 0u;
    ui->caret = item != NULL ? strlen(item->node.edit) : 0u;
    ui->select_all = false;
}

static size_t previous_scalar(const char *text, size_t cursor) {
    if (cursor > 0u) {
        do {
            --cursor;
        } while (cursor > 0u && ((unsigned char)text[cursor] & 0xc0u) == 0x80u);
    }
    return cursor;
}

static uint32_t printable_width(const char *text) {
    unsigned char first = (unsigned char)*text;
    return first >= 0x20u && first != 0x7fu ? su_utf8_width(text) : 0u;
}

static bool insert_text(SuUi *ui, const SuUiNode *node, const char *text) {
    size_t length = strlen(node->edit);
    const size_t start = ui->select_all ? 0u : ui->caret;
    const size_t tail = ui->select_all ? length : start;
    const size_t available = node->edit_capacity - 1u - (start + length - tail);
    size_t inserted = 0u;
    const char *end = text;
    while (*end != '\0') {
        uint32_t width = printable_width(end);
        if (width > available - inserted) {
            break;
        }
        inserted += width;
        end += width != 0u ? width : 1u;
    }
    if (inserted == 0u) {
        return false;
    }
    memmove(node->edit + start + inserted, node->edit + tail, length - tail + 1u);
    size_t at = start;
    while (text < end) {
        uint32_t width = printable_width(text);
        if (width != 0u) {
            memcpy(node->edit + at, text, width);
            at += width;
        }
        text += width != 0u ? width : 1u;
    }
    ui->select_all = false;
    ui->caret = at;
    return true;
}

static void edit_field(SuUi *ui, UiItem *item) {
    SuUiNode *node = &item->node;
    char *edit = node->edit;
    size_t length = strlen(edit);
    bool changed = false;
    ui->caret = ui->caret <= length ? ui->caret : length;
    while (ui->caret < length && ((unsigned char)edit[ui->caret] & 0xc0u) == 0x80u) {
        --ui->caret;
    }
    if (pressed_key(ui, SU_KEY_ENTER) || pressed_key(ui, SU_KEY_KP_ENTER)) {
        item->result.flags |= SU_UI_SUBMITTED;
        set_focus(ui, NULL);
        return;
    }
    if (pressed_key(ui, SU_KEY_ESCAPE)) {
        set_focus(ui, NULL);
        return;
    }

    bool ctrl = su_input_key_down(&ui->input, SU_KEY_LCTRL) || su_input_key_down(&ui->input, SU_KEY_RCTRL);
    if (ctrl && pressed_key(ui, SU_KEY_A)) {
        ui->select_all = true;
    }
    bool cut = ctrl && pressed_key(ui, SU_KEY_X);
    if ((cut || (ctrl && pressed_key(ui, SU_KEY_C))) && ui->frame.clipboard.set != NULL &&
        ui->frame.clipboard.set(ui->frame.clipboard.user, edit) == SU_OK && cut) {
        edit[0] = '\0';
        ui->caret = 0u;
        ui->select_all = false;
        changed = length != 0u;
        length = 0u;
    }
    if (pressed_key(ui, SU_KEY_HOME) || pressed_key(ui, SU_KEY_END) ||
        pressed_key(ui, SU_KEY_LEFT) || pressed_key(ui, SU_KEY_RIGHT)) {
        if (pressed_key(ui, SU_KEY_HOME)) {
            ui->caret = 0u;
        } else if (pressed_key(ui, SU_KEY_END)) {
            ui->caret = length;
        } else if (pressed_key(ui, SU_KEY_LEFT)) {
            ui->caret = ui->select_all ? 0u : previous_scalar(edit, ui->caret);
        } else {
            ui->caret = ui->select_all ? length : ui->caret + su_utf8_width(edit + ui->caret);
        }
        ui->select_all = false;
    }
    bool back = pressed_key(ui, SU_KEY_BACKSPACE);
    if (back || pressed_key(ui, SU_KEY_DELETE)) {
        size_t first = ui->select_all ? 0u : (back ? previous_scalar(edit, ui->caret) : ui->caret);
        size_t last = ui->select_all ? length : (back ? ui->caret : ui->caret + su_utf8_width(edit + ui->caret));
        memmove(edit + first, edit + last, length - last + 1u);
        ui->caret = first;
        ui->select_all = false;
        changed |= first != last;
    }
    if (ctrl && pressed_key(ui, SU_KEY_V) && ui->frame.clipboard.get != NULL) {
        char paste[SU_INPUT_TEXT_CAPACITY] = {0};
        size_t required = 0u;
        if (ui->frame.clipboard.get(ui->frame.clipboard.user, paste, sizeof paste, &required) == SU_OK &&
            required > 0u && required <= sizeof paste && paste[required - 1u] == '\0') {
            changed |= insert_text(ui, node, paste);
        }
    } else if (!ctrl) {
        changed |= insert_text(ui, node, ui->text.utf8);
    }
    if (changed) {
        item->result.flags |= SU_UI_CHANGED;
    }
    item->result.flags |= SU_UI_FOCUSED;
}

static UiItem *next_field(SuUi *ui, const UiItem *focused) {
    uint32_t first = focused != NULL ? (uint32_t)(focused - ui->items) + 1u : 0u;
    for (uint32_t i = 0; i < ui->count; ++i) {
        UiItem *item = &ui->items[(first + i) % ui->count];
        if (item->node.kind == SU_UI_TEXT_INPUT) {
            return item;
        }
    }
    return NULL;
}

static bool is_interactive(const UiItem *item) {
    return item->node.kind == SU_UI_BUTTON || item->node.kind == SU_UI_SLIDER || item->node.kind == SU_UI_TEXT_INPUT;
}

static bool pad_pressed(const SuUi *ui, uint32_t mask) {
    return ui->input.pads[0].connected != 0u &&
           (ui->input.pads[0].buttons & mask) != 0u &&
           (ui->previous.pads[0].buttons & mask) == 0u;
}

static void pad_dir_edge(const SuUi *ui, int *dx_out, int *dy_out) {
    int dx = 0, dy = 0;
    if (ui->input.pads[0].connected != 0u) {
        if (pad_pressed(ui, SU_PAD_DPAD_LEFT)) dx = -1;
        else if (pad_pressed(ui, SU_PAD_DPAD_RIGHT)) dx = 1;
        if (pad_pressed(ui, SU_PAD_DPAD_UP)) dy = -1;
        else if (pad_pressed(ui, SU_PAD_DPAD_DOWN)) dy = 1;
        if (dx == 0) {
            int now_x = ui->input.pads[0].lx < -UI_PAD_STICK_THRESH ? -1
                      : (ui->input.pads[0].lx > UI_PAD_STICK_THRESH ? 1 : 0);
            int prev_x = ui->previous.pads[0].lx < -UI_PAD_STICK_THRESH ? -1
                       : (ui->previous.pads[0].lx > UI_PAD_STICK_THRESH ? 1 : 0);
            if (now_x != 0 && prev_x == 0) dx = now_x;
        }
        if (dy == 0) {
            /* Pad +y is up, UI +y is down. */
            int now_y = ui->input.pads[0].ly > UI_PAD_STICK_THRESH ? -1
                      : (ui->input.pads[0].ly < -UI_PAD_STICK_THRESH ? 1 : 0);
            int prev_y = ui->previous.pads[0].ly > UI_PAD_STICK_THRESH ? -1
                       : (ui->previous.pads[0].ly < -UI_PAD_STICK_THRESH ? 1 : 0);
            if (now_y != 0 && prev_y == 0) dy = now_y;
        }
    }
    *dx_out = dx;
    *dy_out = dy;
}

static UiItem *pick_nav_neighbor(SuUi *ui, const UiItem *current, int dx, int dy) {
    UiItem *best = NULL;
    float best_score = 1e30f;
    if (current == NULL) {
        for (uint32_t i = 0; i < ui->count; ++i) {
            if (is_interactive(&ui->items[i])) {
                return &ui->items[i];
            }
        }
        return NULL;
    }
    float cx = current->result.rect.x + current->result.rect.width * 0.5f;
    float cy = current->result.rect.y + current->result.rect.height * 0.5f;
    for (uint32_t i = 0; i < ui->count; ++i) {
        UiItem *cand = &ui->items[i];
        if (cand == current || !is_interactive(cand)) {
            continue;
        }
        float tx = cand->result.rect.x + cand->result.rect.width * 0.5f;
        float ty = cand->result.rect.y + cand->result.rect.height * 0.5f;
        float vx = tx - cx;
        float vy = ty - cy;
        float primary = vx * (float)dx + vy * (float)dy;
        if (primary <= 1.0f) {
            continue;
        }
        float cross = fabsf(vx * (float)(-dy) + vy * (float)dx);
        float score = primary + cross * 2.5f;
        if (score < best_score) {
            best_score = score;
            best = cand;
        }
    }
    return best != NULL ? best : (UiItem *)current;
}

static void route_gamepad_nav(SuUi *ui) {
    UiItem *nav = find(ui, ui->nav_focus);
    if (nav != NULL && !is_interactive(nav)) {
        ui->nav_focus = 0u;
        nav = NULL;
    }
    int dx = 0, dy = 0;
    pad_dir_edge(ui, &dx, &dy);
    if (nav != NULL && nav->node.kind == SU_UI_SLIDER && dx != 0) {
        float next = clamp_value(*nav->node.value + (float)dx * 0.05f, 1.0f);
        if (next != *nav->node.value) {
            *nav->node.value = next;
            nav->result.flags |= SU_UI_CHANGED;
        }
        dx = 0;
    }
    if (dx != 0 || dy != 0) {
        UiItem *next = pick_nav_neighbor(ui, nav, dx, dy);
        if (next != NULL) {
            ui->nav_focus = next->node.id;
            nav = next;
        }
    }
    if (pad_pressed(ui, SU_PAD_A)) {
        if (nav == NULL) {
            nav = pick_nav_neighbor(ui, NULL, 0, 1);
            if (nav != NULL) {
                ui->nav_focus = nav->node.id;
            }
        } else if (nav->node.kind == SU_UI_BUTTON) {
            nav->result.flags |= SU_UI_CLICKED;
        } else if (nav->node.kind == SU_UI_TEXT_INPUT) {
            set_focus(ui, nav);
        }
    }
    if (pad_pressed(ui, SU_PAD_B)) {
        if (ui->focus != 0u) {
            set_focus(ui, NULL);
        } else {
            ui->nav_focus = 0u;
            nav = NULL;
        }
    }
    if (nav != NULL) {
        nav->result.flags |= SU_UI_NAV_FOCUSED;
    }
}

static void route_input(SuUi *ui) {
    const bool lost = (ui->input.flags & SU_INPUT_FLAG_FOCUS_LOST) != 0u;
    const bool inside = !lost && ui->input.pointer_inside != 0u &&
                        (ui->input.flags & SU_INPUT_FLAG_POINTER_VALID) != 0u;
    const float x = (float)ui->input.pointer_x, y = (float)ui->input.pointer_y;
    const bool down = !lost && (ui->input.mouse_buttons & SU_INPUT_MOUSE_LEFT) != 0u;
    const bool was_down = (ui->previous.mouse_buttons & SU_INPUT_MOUSE_LEFT) != 0u;
    if (lost) {
        set_focus(ui, NULL);
        ui->active = 0u;
        return;
    }

    UiItem *hit = inside ? pick(ui, x, y) : NULL;
    if (ui->input.wheel != 0) {
        for (UiItem *item = hit; item != NULL;) {
            if (item->node.kind == SU_UI_SCROLL && item->scroll_max > 0.0f) {
                float *offset = item->node.value;
                float next = clamp_value(*offset - (float)ui->input.wheel / 120.0f * 32.0f, item->scroll_max);
                if (*offset != next) {
                    *offset = next;
                    item->result.flags |= SU_UI_CHANGED;
                    place_items(ui);
                    hit = pick(ui, x, y);
                    break;
                }
            }
            item = item->parent == UI_NONE || item->node.kind == SU_UI_OVERLAY ? NULL : &ui->items[item->parent];
        }
    }
    UiItem *control = control_at(ui, hit);
    for (UiItem *item = hit; item != NULL;) {
        item->result.flags |= SU_UI_HOVERED;
        item = item->parent == UI_NONE || item->node.kind == SU_UI_OVERLAY ? NULL : &ui->items[item->parent];
    }
    if (down && !was_down) {
        ui->active = control != NULL ? control->node.id : 0u;
        if (inside) {
            set_focus(ui, control != NULL && control->node.kind == SU_UI_TEXT_INPUT ? control : NULL);
        }
    }
    UiItem *active = find(ui, ui->active);
    if (active == NULL) {
        ui->active = 0u;
    }
    if (active != NULL && down) {
        active->result.flags |= SU_UI_PRESSED;
        if (active->node.kind == SU_UI_SLIDER && active->result.rect.width > 0.0f &&
            (ui->input.flags & SU_INPUT_FLAG_POINTER_VALID) != 0u) {
            float value = clamp_value((x - active->result.rect.x) / active->result.rect.width, 1.0f);
            if (value != *active->node.value) {
                *active->node.value = value;
                active->result.flags |= SU_UI_CHANGED;
            }
        }
    }
    if (!down) {
        if (was_down && active != NULL && active == control) {
            active->result.flags |= SU_UI_CLICKED;
        }
        ui->active = 0u;
    }
    UiItem *focus = find(ui, ui->focus);
    if (focus == NULL || focus->node.kind != SU_UI_TEXT_INPUT) {
        set_focus(ui, NULL);
        focus = NULL;
    }
    if (pressed_key(ui, SU_KEY_TAB)) {
        focus = next_field(ui, focus);
        set_focus(ui, focus);
    }
    if (focus != NULL) {
        edit_field(ui, focus);
    }
    route_gamepad_nav(ui);
}

typedef struct UiPaint {
    SuHud *hud;
    SuHudBatch *batches;
    uint32_t count, start, capacity;
    float density;
    bool overflow;
} UiPaint;

static void append_batch(UiPaint *paint, SuHudBatch batch, SuUiRect clip) {
    if (batch.vertex_count == 0u) {
        return;
    }
    float d = paint->density;
    /* Round to drawable pixel edges, clamping before the integer conversions. */
    const float width = paint->hud->width, height = paint->hud->height;
    uint32_t x = (uint32_t)clamp_value(floorf(clip.x * d), width);
    uint32_t y = (uint32_t)clamp_value(floorf(clip.y * d), height);
    uint32_t right = (uint32_t)clamp_value(ceilf((clip.x + clip.width) * d), width);
    uint32_t bottom = (uint32_t)clamp_value(ceilf((clip.y + clip.height) * d), height);
    if (right <= x || bottom <= y) {
        paint->hud->count = batch.first_vertex;
        return;
    }
    if (x != 0u || y != 0u || right != (uint32_t)width || bottom != (uint32_t)height) {
        batch.flags |= SU_HUD_BATCH_SCISSOR;
        batch.scissor_x = (int32_t)x;
        batch.scissor_y = (int32_t)y;
        batch.scissor_w = right - x;
        batch.scissor_h = bottom - y;
    }
    if (paint->count > paint->start) {
        SuHudBatch *prev = &paint->batches[paint->count - 1u];
        if (prev->texture == batch.texture && prev->flags == batch.flags &&
            prev->scissor_x == batch.scissor_x && prev->scissor_y == batch.scissor_y &&
            prev->scissor_w == batch.scissor_w && prev->scissor_h == batch.scissor_h) {
            prev->vertex_count += batch.vertex_count;
            return;
        }
    }
    if (paint->count == paint->capacity) {
        paint->overflow = true;
        return;
    }
    paint->batches[paint->count++] = batch;
}

static void quad(UiPaint *paint, SuUiRect r, SuUiRect clip, SuRenderHandle texture, const float *uv_rect, uint32_t rgba) {
    if ((rgba >> 24u) == 0u || r.width <= 0.0f || r.height <= 0.0f) {
        return;
    }
    uint32_t first = paint->hud->count;
    float d = paint->density;
    if (texture != 0u) {
        su_hud_sprite(paint->hud, r.x * d, r.y * d, r.width * d, r.height * d, uv_rect, rgba);
    } else {
        su_hud_rect(paint->hud, r.x * d, r.y * d, r.width * d, r.height * d, rgba);
    }
    append_batch(paint, su_hud_batch(texture, first, paint->hud), clip);
}

static float caret_offset(const SuUi *ui, const SuUiNode *node) {
    char saved = node->edit[ui->caret];
    node->edit[ui->caret] = '\0';
    float width = su_hud_font_measure(ui->frame.font, text_style(ui, node), node->edit).width;
    node->edit[ui->caret] = saved;
    return width;
}

static void paint_item(const SuUi *ui, UiPaint *paint, const UiItem *item) {
    const SuUiNode *node = &item->node;
    SuUiRect r = item->result.rect, clip = item->result.clip;
    SuUiRect visible = intersect(r, clip);
    if (visible.width <= 0.0f || visible.height <= 0.0f) {
        return;
    }
    quad(paint, r, clip, node->texture, item->has_uv ? item->uv_rect : NULL, node->rgba);
    float b = fminf(node->border, fminf(r.width, r.height) * 0.5f);
    if (b > 0.0f) {
        quad(paint, (SuUiRect){r.x, r.y, r.width, b}, clip, 0u, NULL, node->border_rgba);
        quad(paint, (SuUiRect){r.x, r.y + r.height - b, r.width, b}, clip, 0u, NULL, node->border_rgba);
        quad(paint, (SuUiRect){r.x, r.y + b, b, r.height - 2.0f * b}, clip, 0u, NULL, node->border_rgba);
        quad(paint, (SuUiRect){r.x + r.width - b, r.y + b, b, r.height - 2.0f * b}, clip, 0u, NULL, node->border_rgba);
    }
    if (node->kind == SU_UI_SLIDER) {
        float thumb = fminf(r.width, 8.0f);
        float x = r.x + (r.width - thumb) * clamp_value(*node->value, 1.0f);
        quad(paint, (SuUiRect){x, r.y, thumb, r.height}, clip, 0u, NULL, node->border_rgba);
    }
    const bool field = node->kind == SU_UI_TEXT_INPUT;
    const char *text = field ? node->edit : node->label;
    if (text == NULL || ui->frame.font == NULL || node->text_size <= 0.0f) {
        return;
    }
    float pad = (float)node->padding;
    float x = r.x + pad, y = r.y + pad;
    bool focused = field && (item->result.flags & SU_UI_FOCUSED) != 0u;
    float caret = focused ? caret_offset(ui, node) : 0.0f;
    if (field) {
        x -= fmaxf(0.0f, caret - fmaxf(0.0f, r.width - 2.0f * pad - 1.0f));
    }
    if (focused && ui->select_all) {
        quad(paint, visible, visible, 0u, NULL, UINT32_C(0x80604020));
    }
    SuHudBatch batch = su_hud_font_draw(paint->hud, ui->frame.font, ui->frame.font_texture, x, y,
                                       text_style(ui, node), text);
    append_batch(paint, batch, visible);
    if (focused) {
        float height = ui->frame.font->line_height * (node->text_size / (float)ui->frame.font->baked_px);
        quad(paint, (SuUiRect){x + caret, y, 1.0f, height}, visible, 0u, NULL, node->text_rgba);
    }
}

uint32_t su_ui_end(SuUi *ui, SuHud *hud, SuHudBatch *batches, uint32_t capacity, uint32_t *batch_count) {
    if (ui == NULL || !ui->building) {
        return SU_E_INVALID_ARGUMENT;
    }
    ui->building = false;
    if (ui->error != SU_OK) {
        return ui->error;
    }
    if (ui->parent != UI_NONE ||
        (hud == NULL && (batches != NULL || batch_count != NULL || capacity != 0u)) ||
        (hud != NULL && (batch_count == NULL || *batch_count > capacity || (capacity != 0u && batches == NULL) ||
                         hud->count > hud->cap || (hud->cap != 0u && hud->v == NULL) ||
                         hud->width != (float)ui->frame.pixel_width || hud->height != (float)ui->frame.pixel_height))) {
        return SU_E_INVALID_ARGUMENT;
    }

    Clay_Context *previous = Clay_GetCurrentContext();
    Clay_SetCurrentContext(ui->clay);
    (void)Clay_EndLayout();
    if (ui->error == SU_OK) {
        for (uint32_t i = 0; i < ui->count; ++i) {
            UiItem *item = &ui->items[i];
            Clay_ElementId id = {.id = item->clay_id};
            Clay_ElementData data = Clay_GetElementData(id);
            if (!data.found) {
                ui->error = SU_E_INTERNAL;
                break;
            }
            Clay_BoundingBox box = data.boundingBox;
            item->layout = (SuUiRect){box.x, box.y, box.width, box.height};
            if (item->node.kind == SU_UI_SCROLL) {
                Clay_ScrollContainerData scroll = Clay_GetScrollContainerData(id);
                item->scroll_max = fmaxf(0.0f, scroll.contentDimensions.height - box.height);
            }
        }
    }
    Clay_SetCurrentContext(previous);
    if (ui->error != SU_OK) {
        return ui->error;
    }
    for (uint32_t i = 0; i < ui->count; ++i) {
        UiItem *item = &ui->items[i];
        if (item->node.kind == SU_UI_SCROLL) {
            float *offset = item->node.value;
            *offset = clamp_value(*offset, item->scroll_max);
        }
    }
    place_items(ui);
    route_input(ui);
    ui->previous = ui->input;
    ui->ready = true;
    if (hud == NULL) {
        return SU_OK;
    }
    UiPaint paint = {hud, batches, *batch_count, *batch_count, capacity, ui->frame.pixel_density, false};
    uint32_t first_vertex = hud->count, dropped = hud->dropped;
    for (uint32_t layer = 0; layer < 2u; ++layer) {
        for (uint32_t i = 0; i < ui->count && !paint.overflow && hud->dropped == dropped; ++i) {
            if (ui->items[i].overlay == (layer != 0u)) {
                paint_item(ui, &paint, &ui->items[i]);
            }
        }
        if (layer == 0u && ui->line_count > 0u && !paint.overflow && hud->dropped == dropped) {
            SuUiRect viewport = {0.0f, 0.0f, (float)ui->frame.pixel_width / ui->frame.pixel_density,
                                             (float)ui->frame.pixel_height / ui->frame.pixel_density};
            float d = paint.density;
            uint32_t line_first = hud->count;
            for (uint32_t li = 0u; li < ui->line_count && hud->dropped == dropped; ++li) {
                const UiLine *ln = &ui->lines[li];
                su_hud_line(hud, ln->x0 * d, ln->y0 * d, ln->x1 * d, ln->y1 * d, ln->thickness * d, ln->rgba);
            }
            append_batch(&paint, su_hud_batch(0u, line_first, hud), viewport);
        }
    }
    if (paint.overflow || hud->dropped != dropped) {
        hud->count = first_vertex;
        hud->dropped = dropped;
        return SU_E_RESOURCE_LIMIT;
    }
    *batch_count = paint.count;
    return SU_OK;
}

uint32_t su_ui_result(const SuUi *ui, uint32_t id, SuUiResult *out) {
    if (ui == NULL || !ui->ready || id == 0u || out == NULL) {
        return SU_E_INVALID_ARGUMENT;
    }
    const UiItem *item = find(ui, id);
    if (item == NULL) {
        return SU_E_STALE_HANDLE;
    }
    *out = item->result;
    return SU_OK;
}

uint32_t su_ui_text_focus(const SuUi *ui) {
    return ui != NULL ? ui->focus : 0u;
}

uint32_t su_ui_nav_focus(const SuUi *ui) {
    return ui != NULL ? ui->nav_focus : 0u;
}

uint32_t su_ui_set_nav_focus(SuUi *ui, uint32_t id) {
    if (ui == NULL) {
        return SU_E_INVALID_ARGUMENT;
    }
    ui->nav_focus = id;
    return SU_OK;
}
