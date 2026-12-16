/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#ifndef SUTEKH_UI_H
#define SUTEKH_UI_H

#include "sutekh/hud_font.h"
#include "sutekh/input.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct SuUi SuUi;

#define SU_UI_FIT 0u
#define SU_UI_GROW 1u
#define SU_UI_FIXED 2u
#define SU_UI_FRACTION 3u
#define SU_UI_ROW 0u
#define SU_UI_COLUMN 1u

#define SU_UI_PANEL 0u
#define SU_UI_BUTTON 1u
#define SU_UI_SCROLL 2u
#define SU_UI_SLIDER 3u
#define SU_UI_TEXT_INPUT 4u
#define SU_UI_OVERLAY 5u

#define SU_UI_HOVERED 1u
#define SU_UI_PRESSED 2u
#define SU_UI_CLICKED 4u
#define SU_UI_FOCUSED 8u
#define SU_UI_CHANGED 16u
#define SU_UI_SUBMITTED 32u
#define SU_UI_NAV_FOCUSED 64u

typedef struct SuUiSize {
    uint32_t mode;
    float value; /* FIT/GROW minimum, FIXED length, FRACTION in [0, 1] */
} SuUiSize;

typedef struct SuUiRect {
    float x, y, width, height;
} SuUiRect;

typedef struct SuUiNode {
    const char *label;            /* optional UTF-8, borrowed until end */
    char *edit;                   /* TEXT_INPUT: caller's NUL-terminated UTF-8 buffer */
    float *value;                 /* SLIDER: [0, 1]; SCROLL: nonnegative logical y offset */
    size_t edit_capacity;         /* includes NUL */
    SuRenderHandle texture;       /* optional full-UV panel image, tinted by rgba */
    uint32_t id;                  /* unique nonzero ID, stable across frames for interactive nodes */
    uint32_t kind, direction;
    SuUiSize width, height;
    uint16_t padding, gap;        /* uniform logical padding and spacing between children */
    uint32_t rgba, border_rgba;   /* 0xAABBGGRR; use white for an untinted image */
    uint32_t text_rgba;
    float text_size, border;      /* logical pixels */
    float offset_x, offset_y;     /* OVERLAY: offset from parent's bottom-left (viewport origin at root) */
    uint32_t reserved;            /* zero */
} SuUiNode;

typedef struct SuUiClipboard {
    void *user;
    uint32_t (*get)(void *user, char *out, size_t capacity, size_t *required);
    uint32_t (*set)(void *user, const char *text);
} SuUiClipboard;

typedef struct SuUiFrame {
    const SuInputState *input;    /* optional poll, pointer in logical window coordinates */
    const SuInputText *text;      /* optional committed text from the same poll */
    const SuHudFont *font;        /* optional; required for any visible text */
    SuUiClipboard clipboard;      /* optional per-window adapter; invoked only on explicit shortcuts */
    SuRenderHandle font_texture;
    uint32_t pixel_width, pixel_height;
    float pixel_density;         /* drawable pixels per logical coordinate */
    uint32_t reserved;            /* zero */
} SuUiFrame;

typedef struct SuUiResult {
    SuUiRect rect, clip;           /* in logical window coordinates */
    uint32_t flags;
} SuUiResult;

/* Single presentation thread (serialize all contexts). Memory must be max_align_t-aligned and
 * stay alive while the context is used. Capacity is 1..4096 nodes, including container nodes.
 * No teardown is needed. The adapter uses arena and stack storage. Clipboard callbacks run host code. */
size_t su_ui_memory_size(uint32_t max_nodes);
uint32_t su_ui_init(void *memory, size_t bytes, uint32_t max_nodes, SuUi **out);

/* Build a tree using push/pop, or add for leaves. Nest fractional-width cells in rows inside
 * a column for grids. Up to ten vertical scroll views per frame. Declare a tooltip as an overlay
 * child of its anchor when the anchor was hovered in the previous completed frame. Overlay
 * subtrees paint last, outside the anchor's clipping region. Overlay subtrees cannot be nested.
 * Each bound value or edit buffer must be distinct and remain valid through end. Calls return
 * SU_* status codes. After an error during declaration, end discards the frame. */
uint32_t su_ui_begin(SuUi *ui, const SuUiFrame *frame);
uint32_t su_ui_push(SuUi *ui, const SuUiNode *node);
uint32_t su_ui_push_uv(SuUi *ui, const SuUiNode *node, const float uv_rect[4]);
uint32_t su_ui_pop(SuUi *ui);
uint32_t su_ui_add(SuUi *ui, const SuUiNode *node);
uint32_t su_ui_add_uv(SuUi *ui, const SuUiNode *node, const float uv_rect[4]);
uint32_t su_ui_line(SuUi *ui, float x0, float y0, float x1, float y1, float thickness, uint32_t rgba);

/* Compute geometry, route input and optionally append ordered HUD batches. For geometry-only
 * use, pass NULL for hud, batches and batch_count with capacity zero. Otherwise hud must be
 * initialized with the frame dimensions; *batch_count is the existing count. On output overflow,
 * return SU_E_RESOURCE_LIMIT with the original HUD and batch counts; input/results still update.
 * Results are keyed by ID and accessible until the next begin. Clip is bounded by the viewport.
 * Focus uses left click, and Tab cycles text inputs. Editing is single-line and uses UTF-8 scalar
 * boundaries. Ctrl+A selects all, Ctrl+C/X copy or cut the field and Ctrl+V inserts up to
 * SU_INPUT_TEXT_CAPACITY - 1 bytes from the clipboard (larger clipboard entries are ignored).
 * Clicking a field places the caret at the end. Escape/Enter release focus; Enter sets SUBMITTED.
 * Use su_ui_text_focus to manage OS entry. */
uint32_t su_ui_end(SuUi *ui, SuHud *hud, SuHudBatch *batches, uint32_t capacity, uint32_t *batch_count);
uint32_t su_ui_result(const SuUi *ui, uint32_t id, SuUiResult *out);
uint32_t su_ui_text_focus(const SuUi *ui);
uint32_t su_ui_nav_focus(const SuUi *ui);
uint32_t su_ui_set_nav_focus(SuUi *ui, uint32_t id);

#ifdef __cplusplus
}
#endif
#endif
