/* SDL3 window backend of sutekh/window.h, opened at run time for the window, native handles, and
 * keyboard, mouse and gamepad events, which are translated into the
 * portable input events of sutekh/input.h. Built against the pinned SDL 3.2 headers
 * (tools/bootstrap_sdl3_headers.py); every entry point used exists in SDL 3.2.0, and its signature is checked at
 * compile time against those headers. */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include <dlfcn.h>
#endif
#if defined(__ANDROID__)
#include <android/native_window.h>
#endif
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "platform/su_input_text.h"
#include "platform/su_platform.h"
#include "platform/su_window_sdl3_int.h"
#include "sutekh/window.h"

/* ---------- run-time loading ---------- */

#define SDL_FNS(X)                                                                                           \
    X(int, SDL_GetVersion, (void))                                                                           \
    X(bool, SDL_SetHint, (const char *name, const char *value))                                              \
    X(const char *, SDL_GetHint, (const char *name))                                                         \
    X(bool, SDL_ResetHint, (const char *name))                                                               \
    X(bool, SDL_Init, (SDL_InitFlags flags))                                                                 \
    X(bool, SDL_InitSubSystem, (SDL_InitFlags flags))                                                        \
    X(void, SDL_QuitSubSystem, (SDL_InitFlags flags))                                                        \
    X(const char *, SDL_GetError, (void))                                                                    \
    X(const char *, SDL_GetCurrentVideoDriver, (void))                                                       \
    X(SDL_Window *, SDL_CreateWindow, (const char *title, int w, int h, SDL_WindowFlags flags))              \
    X(void, SDL_DestroyWindow, (SDL_Window * window))                                                        \
    X(SDL_PropertiesID, SDL_GetWindowProperties, (SDL_Window * window))                                      \
    X(void *, SDL_GetPointerProperty, (SDL_PropertiesID props, const char *name, void *default_value))       \
    X(Sint64, SDL_GetNumberProperty, (SDL_PropertiesID props, const char *name, Sint64 default_value))       \
    X(SDL_WindowFlags, SDL_GetWindowFlags, (SDL_Window * window))                                            \
    X(bool, SDL_GetWindowSize, (SDL_Window * window, int *w, int *h))                                        \
    X(bool, SDL_GetWindowSizeInPixels, (SDL_Window * window, int *w, int *h))                                \
    X(float, SDL_GetWindowPixelDensity, (SDL_Window * window))                                               \
    X(bool, SDL_SetWindowTitle, (SDL_Window * window, const char *title))                                    \
    X(bool, SDL_SetWindowSize, (SDL_Window * window, int w, int h))                                          \
    X(bool, SDL_MinimizeWindow, (SDL_Window * window))                                                       \
    X(bool, SDL_RestoreWindow, (SDL_Window * window))                                                        \
    X(bool, SDL_SetWindowRelativeMouseMode, (SDL_Window * window, bool enabled))                             \
    X(SDL_Window *, SDL_GetMouseFocus, (void))                                                               \
    X(SDL_MouseButtonFlags, SDL_GetMouseState, (float *x, float *y))                                         \
    X(bool, SDL_ShowCursor, (void))                                                                          \
    X(bool, SDL_HideCursor, (void))                                                                          \
    X(bool, SDL_SetWindowMouseGrab, (SDL_Window * window, bool grabbed))                                     \
    X(bool, SDL_StartTextInput, (SDL_Window * window))                                                    \
    X(bool, SDL_StopTextInput, (SDL_Window * window))                                                     \
    X(SDL_WindowID, SDL_GetWindowID, (SDL_Window * window))                                               \
    X(Uint64, SDL_GetTicksNS, (void))                                                                     \
    X(bool, SDL_ClearError, (void))                                                                       \
    X(char *, SDL_GetClipboardText, (void))                                                               \
    X(bool, SDL_SetClipboardText, (const char *text))                                                     \
    X(void, SDL_free, (void *mem))                                                                        \
    X(bool, SDL_PollEvent, (SDL_Event * event))                                                              \
    X(bool, SDL_AddEventWatch, (SDL_EventFilter filter, void *userdata))                                     \
    X(void, SDL_RemoveEventWatch, (SDL_EventFilter filter, void *userdata))                                  \
    X(SDL_Gamepad *, SDL_OpenGamepad, (SDL_JoystickID instance_id))                                          \
    X(void, SDL_CloseGamepad, (SDL_Gamepad * gamepad))                                                       \
    X(bool, SDL_RumbleGamepad, (SDL_Gamepad * gamepad, Uint16 low, Uint16 high, Uint32 duration_ms))         \
    X(bool, SDL_GetWindowSafeArea, (SDL_Window * window, SDL_Rect * rect))                                   \
    X(float, SDL_GetWindowDisplayScale, (SDL_Window * window))                                               \
    X(SDL_DisplayID, SDL_GetDisplayForWindow, (SDL_Window * window))                                         \
    X(const SDL_DisplayMode *, SDL_GetCurrentDisplayMode, (SDL_DisplayID displayID))                         \
    X(bool, SDL_ScreenKeyboardShown, (SDL_Window * window))                                                  \
    X(bool, SDL_SetTextInputArea, (SDL_Window * window, const SDL_Rect *rect, int cursor))                   \
    X(bool, SDL_DisableScreenSaver, (void))                                                                  \
    X(bool, SDL_EnableScreenSaver, (void))                                                                   \
    X(SDL_HapticID *, SDL_GetHaptics, (int *count))                                                          \
    X(SDL_Haptic *, SDL_OpenHaptic, (SDL_HapticID instance_id))                                              \
    X(void, SDL_CloseHaptic, (SDL_Haptic * haptic))                                                          \
    X(bool, SDL_InitHapticRumble, (SDL_Haptic * haptic))                                                     \
    X(bool, SDL_PlayHapticRumble, (SDL_Haptic * haptic, float strength, Uint32 length))                      \
    X(bool, SDL_StopHapticRumble, (SDL_Haptic * haptic))

#define X(ret, name, args) typedef ret(SDLCALL *PFN_##name) args;
SDL_FNS(X)
#undef X
/* Each pointer type must be the type of the header's declaration (unevaluated: no reference to the symbol). */
#define X(ret, name, args) \
    _Static_assert(_Generic((&name), PFN_##name: 1, default: 0), #name " differs from the SDL3 headers");
SDL_FNS(X)
#undef X

typedef struct SdlFns {
#if defined(_WIN32)
    HMODULE lib;
#else
    void *lib;
#endif
#define X(ret, name, args) PFN_##name name;
    SDL_FNS(X)
#undef X
} SdlFns;

/* The library stays loaded once opened: SDL may leave helper threads (HID, D-Bus) behind after SDL_Quit, and
 * unloading code they could still run is not safe. */
static SdlFns g_sdl;
static int g_window_live;

/* Hints su_window sets, with the values they had before (restored when the window goes, so other SDL use in the
 * process sees its own settings again). */
typedef struct SavedHint {
    const char *name;
    char *value; /* NULL: the hint was unset */
} SavedHint;
static SavedHint g_hints[5];

static void set_hint(uint32_t i, const char *name, const char *value) {
    const char *prev = g_sdl.SDL_GetHint(name);
    g_hints[i].name = name;
    if (prev != NULL) {
        size_t bytes = strlen(prev) + 1;
        g_hints[i].value = malloc(bytes);
        if (g_hints[i].value == NULL) {
            g_hints[i].name = NULL;
            return; /* leave the existing hint untouched */
        }
        memcpy(g_hints[i].value, prev, bytes);
    }
    (void)g_sdl.SDL_SetHint(name, value);
}

static void restore_hints(void) {
    uint32_t i;
    for (i = 0; i < sizeof g_hints / sizeof g_hints[0]; i++) {
        if (g_hints[i].name == NULL) {
            continue;
        }
        if (g_hints[i].value != NULL) {
            (void)g_sdl.SDL_SetHint(g_hints[i].name, g_hints[i].value);
        } else {
            (void)g_sdl.SDL_ResetHint(g_hints[i].name);
        }
        free(g_hints[i].value);
        g_hints[i].name = NULL;
        g_hints[i].value = NULL;
    }
}

static void unload_sdl(void) {
#if defined(_WIN32)
    FreeLibrary(g_sdl.lib);
#else
    dlclose(g_sdl.lib);
#endif
    memset(&g_sdl, 0, sizeof g_sdl);
}

static int load_sdl(char *msg) {
    const char *name = getenv("SUTEKH_SDL3_LIBRARY");
    int v;
    if (g_sdl.lib != NULL) {
        return 1;
    }
#if defined(_WIN32)
    if (name == NULL || name[0] == '\0') {
        name = "SDL3.dll";
    }
    g_sdl.lib = LoadLibraryExA(name, NULL, LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (g_sdl.lib == NULL) {
        snprintf(msg, 256, "could not load %.160s (Windows error %lu)", name, (unsigned long)GetLastError());
        return 0;
    }
#define SDL_RESOLVE(fname) g_sdl.fname = (PFN_##fname)(void (*)(void))GetProcAddress(g_sdl.lib, #fname)
#else
    if (name == NULL || name[0] == '\0') {
#if defined(__ANDROID__)
        name = "libSDL3.so"; /* from the app's own package, already loaded by SDL's activity */
#else
        name = "libSDL3.so.0";
#endif
    }
    g_sdl.lib = dlopen(name, RTLD_NOW | RTLD_LOCAL);
    if (g_sdl.lib == NULL) {
        const char *why = dlerror();
        snprintf(msg, 256, "the SDL3 library could not be loaded (install SDL 3.2 or later, or set "
                 "SUTEKH_SDL3_LIBRARY): %s", why != NULL ? why : name);
        return 0;
    }
#define SDL_RESOLVE(fname) *(void **)&g_sdl.fname = dlsym(g_sdl.lib, #fname)
#endif
#define X(ret, fname, args)                                                \
    SDL_RESOLVE(fname);                                                   \
    if (g_sdl.fname == NULL) {                                             \
        snprintf(msg, 256, "%.160s has no entry point %s", name, #fname);   \
        unload_sdl();                                                     \
        return 0;                                                         \
    }
    SDL_FNS(X)
#undef X
#undef SDL_RESOLVE
    v = g_sdl.SDL_GetVersion();
    if (v < SDL_VERSIONNUM(3, 2, 0)) {
        snprintf(msg, 256, "%s is SDL %d.%d.%d; 3.2.0 or later is required", name, SDL_VERSIONNUM_MAJOR(v),
                 SDL_VERSIONNUM_MINOR(v), SDL_VERSIONNUM_MICRO(v));
        unload_sdl();
        return 0;
    }
    return 1;
}

/* ---------- event translation (no library calls; the test seam) ---------- */

static uint32_t pad_button_bit(Uint8 b) {
    switch (b) {
    case SDL_GAMEPAD_BUTTON_SOUTH: return SU_PAD_A;
    case SDL_GAMEPAD_BUTTON_EAST: return SU_PAD_B;
    case SDL_GAMEPAD_BUTTON_WEST: return SU_PAD_X;
    case SDL_GAMEPAD_BUTTON_NORTH: return SU_PAD_Y;
    case SDL_GAMEPAD_BUTTON_BACK: return SU_PAD_BACK;
    case SDL_GAMEPAD_BUTTON_START: return SU_PAD_START;
    case SDL_GAMEPAD_BUTTON_LEFT_STICK: return SU_PAD_LTHUMB;
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return SU_PAD_RTHUMB;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return SU_PAD_LSHOULDER;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return SU_PAD_RSHOULDER;
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return SU_PAD_DPAD_UP;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return SU_PAD_DPAD_DOWN;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return SU_PAD_DPAD_LEFT;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return SU_PAD_DPAD_RIGHT;
    default: return 0u; /* guide, paddles, touchpad, misc: XInput reports none of them */
    }
}

static uint32_t mouse_button_bit(Uint8 b) {
    switch (b) {
    case SDL_BUTTON_LEFT: return SU_INPUT_MOUSE_LEFT;
    case SDL_BUTTON_MIDDLE: return SU_INPUT_MOUSE_MIDDLE;
    case SDL_BUTTON_RIGHT: return SU_INPUT_MOUSE_RIGHT;
    case SDL_BUTTON_X1: return SU_INPUT_MOUSE_X1;
    case SDL_BUTTON_X2: return SU_INPUT_MOUSE_X2;
    default: return 0u;
    }
}

static uint32_t find_pad(const SuSdlTranslate *t, SDL_JoystickID id) {
    uint32_t i;
    for (i = 0; i < SU_INPUT_MAX_PADS; i++) {
        if (id != 0u && t->pad_id[i] == id) {
            return i;
        }
    }
    return UINT32_MAX;
}

/* Whole counts of v plus the carried remainder, truncated toward zero (small motions in either direction are
 * treated alike); the new remainder is in (-1, 1) and carries to the next event. */
static int32_t take_whole(double *rem, double v) {
    double acc = *rem + (isfinite(v) ? v : 0.0);
    double whole = trunc(acc);
    if (whole > 1e9) {
        whole = 1e9;
    } else if (whole < -1e9) {
        whole = -1e9;
    }
    *rem = acc - whole;
    if (!(*rem > -1.0 && *rem < 1.0)) {
        *rem = 0.0;
    }
    return (int32_t)whole;
}

static int32_t round_coord(float v) {
    double d;
    if (!isfinite((double)v)) {
        return 0;
    }
    d = round((double)v);
    if (d >= (double)INT32_MAX) {
        return INT32_MAX;
    }
    if (d <= (double)INT32_MIN) {
        return INT32_MIN;
    }
    return (int32_t)d;
}

/* The number (0..SU_INPUT_MAX_TOUCHES - 1) a finger's events carry while it is down, or UINT32_MAX. */
static uint32_t finger_slot(SuSdlTranslate *t, SDL_FingerID id, int add) {
    uint32_t i;
    for (i = 0; id != 0u && i < SU_INPUT_MAX_TOUCHES; i++) {
        if (t->finger_id[i] == id) {
            return i;
        }
    }
    for (i = 0; id != 0u && add && i < SU_INPUT_MAX_TOUCHES; i++) {
        if (t->finger_id[i] == 0u) {
            t->finger_id[i] = id;
            return i;
        }
    }
    return UINT32_MAX;
}

static void ev_init(SuInputEvent *o, uint32_t type, uint64_t now_ns) {
    memset(o, 0, sizeof *o);
    o->type = type;
    o->time_ns = now_ns;
}

uint32_t su_window_sdl3_translate(SuSdlTranslate *t, const SDL_Event *e, uint64_t now_ns, SuInputEvent *out,
                                  uint32_t *slot) {
    uint32_t i;
    if (slot != NULL) {
        *slot = UINT32_MAX;
    }
    if (t == NULL || e == NULL || out == NULL) {
        return 0u;
    }
    switch (e->type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        ev_init(out, SU_INPUT_EV_KEY, now_ns);
        out->code = (uint32_t)e->key.scancode; /* SDL scancodes are USB HID keyboard usages */
        out->value = e->key.down ? 1 : 0;
        return 1u;
    case SDL_EVENT_MOUSE_MOTION: {
        int32_t px = round_coord(e->motion.x);
        int32_t py = round_coord(e->motion.y);
        int32_t dx = take_whole(&t->rem_x, (double)e->motion.xrel);
        int32_t dy = take_whole(&t->rem_y, (double)e->motion.yrel);
        uint32_t n = 1u;
        t->last_pointer_x = px;
        t->last_pointer_y = py;
        t->have_pointer = 1;
        ev_init(&out[0], SU_INPUT_EV_MOUSE_POS, now_ns);
        out[0].x = px;
        out[0].y = py;
        out[0].value = t->window_width > 0 && t->window_height > 0 &&
                               (e->motion.x < 0.0f || e->motion.y < 0.0f ||
                                e->motion.x >= (float)t->window_width || e->motion.y >= (float)t->window_height)
                           ? 0 : 1;
        if ((dx != 0 || dy != 0) && e->motion.which != SDL_TOUCH_MOUSEID) {
            ev_init(&out[1], SU_INPUT_EV_MOUSE_MOTION, now_ns);
            out[1].x = dx;
            out[1].y = dy;
            n = 2u;
        }
        return n;
    }
    case SDL_EVENT_WINDOW_MOUSE_ENTER:
        if (!t->have_pointer) {
            return 0u;
        }
        ev_init(out, SU_INPUT_EV_MOUSE_POS, now_ns);
        out->x = t->last_pointer_x;
        out->y = t->last_pointer_y;
        out->value = 1;
        return 1u;
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
        ev_init(out, SU_INPUT_EV_MOUSE_POS, now_ns);
        out->x = t->last_pointer_x;
        out->y = t->last_pointer_y;
        out->value = 0;
        return 1u;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        uint32_t bit = mouse_button_bit(e->button.button);
        if (bit == 0u) {
            return 0u;
        }
        ev_init(out, SU_INPUT_EV_MOUSE_BUTTON, now_ns);
        out->code = bit;
        out->value = e->button.down ? 1 : 0;
        return 1u;
    }
    case SDL_EVENT_MOUSE_WHEEL: {
        double y = (double)e->wheel.y * 120.0;
        int32_t w;
        if (e->wheel.direction == SDL_MOUSEWHEEL_FLIPPED) {
            y = -y; /* "natural" scrolling: report the physical direction, as Raw Input does */
        }
        w = take_whole(&t->rem_wheel, y);
        if (w == 0) {
            return 0u;
        }
        ev_init(out, SU_INPUT_EV_WHEEL, now_ns);
        out->value = w;
        return 1u;
    }
    case SDL_EVENT_FINGER_DOWN:
    case SDL_EVENT_FINGER_MOTION:
    case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_CANCELED:
        i = finger_slot(t, e->tfinger.fingerID, e->type == SDL_EVENT_FINGER_DOWN);
        if (i == UINT32_MAX) {
            return 0u;
        }
        ev_init(out, SU_INPUT_EV_TOUCH, now_ns);
        out->device = i;
        out->x = round_coord(e->tfinger.x * (float)t->window_width);
        out->y = round_coord(e->tfinger.y * (float)t->window_height);
        out->code = e->type == SDL_EVENT_FINGER_DOWN     ? SU_INPUT_TOUCH_DOWN
                    : e->type == SDL_EVENT_FINGER_MOTION ? SU_INPUT_TOUCH_MOVE
                    : e->type == SDL_EVENT_FINGER_UP     ? SU_INPUT_TOUCH_UP
                                                         : SU_INPUT_TOUCH_CANCEL;
        if (e->type == SDL_EVENT_FINGER_UP || e->type == SDL_EVENT_FINGER_CANCELED) {
            t->finger_id[i] = 0u;
        }
        return 1u;
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        if (e->type == SDL_EVENT_WINDOW_FOCUS_LOST) {
            memset(t->finger_id, 0, sizeof t->finger_id); /* the state cancels its contacts */
        }
        ev_init(out, SU_INPUT_EV_FOCUS, now_ns);
        out->value = e->type == SDL_EVENT_WINDOW_FOCUS_GAINED ? 1 : 0;
        return 1u;
    case SDL_EVENT_GAMEPAD_ADDED:
        if (find_pad(t, e->gdevice.which) != UINT32_MAX || e->gdevice.which == 0u) {
            return 0u;
        }
        for (i = 0; i < SU_INPUT_MAX_PADS; i++) {
            if (t->pad_id[i] == 0u) {
                t->pad_id[i] = e->gdevice.which;
                ev_init(out, SU_INPUT_EV_PAD_CONNECT, now_ns);
                out->device = i;
                out->value = 1;
                if (slot != NULL) {
                    *slot = i;
                }
                return 1u;
            }
        }
        return 0u; /* more than SU_INPUT_MAX_PADS controllers: the extra one is not used */
    case SDL_EVENT_GAMEPAD_REMOVED:
        i = find_pad(t, e->gdevice.which);
        if (i == UINT32_MAX) {
            return 0u;
        }
        t->pad_id[i] = 0u;
        ev_init(out, SU_INPUT_EV_PAD_CONNECT, now_ns);
        out->device = i;
        out->value = 0;
        if (slot != NULL) {
            *slot = i;
        }
        return 1u;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP: {
        uint32_t bit = pad_button_bit(e->gbutton.button);
        i = find_pad(t, e->gbutton.which);
        if (i == UINT32_MAX || bit == 0u) {
            return 0u;
        }
        ev_init(out, SU_INPUT_EV_PAD_BUTTON, now_ns);
        out->device = i;
        out->code = bit;
        out->value = e->gbutton.down ? 1 : 0;
        return 1u;
    }
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
        int32_t v = e->gaxis.value;
        i = find_pad(t, e->gaxis.which);
        if (i == UINT32_MAX) {
            return 0u;
        }
        ev_init(out, SU_INPUT_EV_PAD_AXIS, now_ns);
        out->device = i;
        switch (e->gaxis.axis) {
        case SDL_GAMEPAD_AXIS_LEFTX: out->code = SU_INPUT_PAD_AXIS_LX; break;
        case SDL_GAMEPAD_AXIS_LEFTY: out->code = SU_INPUT_PAD_AXIS_LY; v = -v; break;
        case SDL_GAMEPAD_AXIS_RIGHTX: out->code = SU_INPUT_PAD_AXIS_RX; break;
        case SDL_GAMEPAD_AXIS_RIGHTY: out->code = SU_INPUT_PAD_AXIS_RY; v = -v; break;
        case SDL_GAMEPAD_AXIS_LEFT_TRIGGER: out->code = SU_INPUT_PAD_AXIS_LT; v = v < 0 ? 0 : v >> 7; break;
        case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER: out->code = SU_INPUT_PAD_AXIS_RT; v = v < 0 ? 0 : v >> 7; break;
        default: return 0u;
        }
        out->value = v > 32767 ? 32767 : v; /* -(-32768): +y up keeps the XInput range */
        return 1u;
    }
    default:
        return 0u;
    }
}

/* ---------- the window ---------- */

struct SuWindow {
    SDL_Window *win;
    uint32_t window_system;
    void *display;
    void *surface;
    void *hwnd;
    uint64_t xid;
    int gamepads;
    int relative;
    int cursor_hidden;
    int confined;
    int close;
    SuSdlAppEvents app;
    int watching;             /* su_window_sdl3_watch is added */
    bool text_input;
    Uint64 text_start_ns;
    SDL_WindowID window_id;
    uint32_t last_w, last_h;  /* reported by the previous poll */
    SuSdlTranslate tr;
    SDL_Gamepad *pads[SU_INPUT_MAX_PADS];
    SDL_Haptic *vibrator;
    int haptics;              /* the haptic subsystem was started */
    SuInputState st;
    char driver[16];
};

static uint64_t now_ns(void) {
    uint64_t t = 0;
    (void)su_platform_monotonic_ns(&t);
    return t;
}

/* Subsystems this backend starts and stops; SDL_Quit would also stop what another part of the host started. */
#define OUR_SUBSYSTEMS(w)                                                    \
    (SDL_INIT_VIDEO | ((w) != NULL && (w)->gamepads ? SDL_INIT_GAMEPAD : 0u) | \
     ((w) != NULL && (w)->haptics ? SDL_INIT_HAPTIC : 0u))

static uint32_t fail(SuWindow *w, char *msg, const char *fmt, const char *detail) {
    if (msg != NULL) {
        snprintf(msg, 256, fmt, detail != NULL ? detail : "");
    }
    if (g_sdl.lib != NULL) {
        if (w != NULL && w->watching) {
            g_sdl.SDL_RemoveEventWatch(su_window_sdl3_watch, &w->app);
        }
        if (w != NULL && w->win != NULL) {
            g_sdl.SDL_DestroyWindow(w->win);
        }
        g_sdl.SDL_QuitSubSystem(OUR_SUBSYSTEMS(w));
        restore_hints();
    }
    free(w);
    return SU_E_UNSUPPORTED_METHOD;
}

uint32_t su_window_create(const SuWindowDesc *d, SuWindow **out, char message[256]) {
    char local[256];
    char *msg = message != NULL ? message : local;
    SuWindow *w;
    SDL_WindowFlags wf = SDL_WINDOW_VULKAN | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    SDL_PropertiesID props;
    const char *drv;
    msg[0] = '\0';
    if (out == NULL || d == NULL || d->struct_size != sizeof *d ||
        (d->flags & ~(SU_WINDOW_RESIZABLE | SU_WINDOW_FULLSCREEN | SU_WINDOW_NO_GAMEPADS | SU_WINDOW_LANDSCAPE |
                      SU_WINDOW_PORTRAIT)) != 0u || d->width == 0u ||
        d->height == 0u || d->width > 16384u || d->height > 16384u) {
        snprintf(msg, 256, "invalid window descriptor");
        return SU_E_INVALID_ARGUMENT;
    }
    *out = NULL;
    if (g_window_live) {
        snprintf(msg, 256, "a window already exists in this process (SDL video is process-global)");
        return SU_E_INVALID_ARGUMENT;
    }
    if (!load_sdl(msg)) {
        return SU_E_UNSUPPORTED_METHOD;
    }
#if defined(_WIN32)
    set_hint(0, SDL_HINT_VIDEO_DRIVER, "windows");
#elif defined(__ANDROID__)
    set_hint(0, SDL_HINT_VIDEO_DRIVER, "android");
    set_hint(2, SDL_HINT_TOUCH_MOUSE_EVENTS, "0");         /* sutekh/touch.h makes the pointer */
    set_hint(3, SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");   /* SuWindowEvents.back */
    {
        const uint32_t way = d->flags & (SU_WINDOW_LANDSCAPE | SU_WINDOW_PORTRAIT);
        if (way == SU_WINDOW_LANDSCAPE) {
            set_hint(4, SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
        } else if (way == SU_WINDOW_PORTRAIT) {
            set_hint(4, SDL_HINT_ORIENTATIONS, "Portrait PortraitUpsideDown");
        }
    }
#else
    /* Wayland, else X11 (XWayland included); never a console or dummy driver. SDL_VIDEO_DRIVER still wins. */
    set_hint(0, SDL_HINT_VIDEO_DRIVER, "wayland,x11");
#endif
    set_hint(1, SDL_HINT_APP_NAME, d->title != NULL ? d->title : "Sutekh");
    if (!g_sdl.SDL_Init(SDL_INIT_VIDEO)) {
#if defined(_WIN32)
        snprintf(msg, 256, "SDL could not start its Windows video subsystem: %s", g_sdl.SDL_GetError());
#elif defined(__ANDROID__)
        snprintf(msg, 256, "SDL could not start its video subsystem: %s", g_sdl.SDL_GetError());
#else
        const char *wl = getenv("WAYLAND_DISPLAY");
        const char *x = getenv("DISPLAY");
        const char *err = g_sdl.SDL_GetError();
        char detail[200];
        snprintf(detail, sizeof detail, "%s (WAYLAND_DISPLAY %s, DISPLAY %s)", err != NULL ? err : "",
                 wl != NULL ? wl : "unset", x != NULL ? x : "unset");
        const char *req = getenv("SDL_VIDEO_DRIVER");
        if (req != NULL && req[0] != '\0') {
            snprintf(msg, 256, "the video driver requested by SDL_VIDEO_DRIVER (%.40s) could not be started: %.130s", req,
                     detail);
        } else if (err != NULL && strstr(err, "not available") != NULL) {
            /* SDL reports "<drivers> not available" when no driver could connect; anything else is another failure */
            snprintf(msg, 256, "no Wayland or X11 display could be opened: %s", detail);
        } else {
            snprintf(msg, 256, "SDL could not start its video subsystem: %s", detail);
        }
#endif
        restore_hints();
        return SU_E_UNSUPPORTED_METHOD; /* SDL_Init failed: nothing to shut down */
    }
    w = calloc(1, sizeof *w);
    if (w == NULL) {
        g_sdl.SDL_QuitSubSystem(SDL_INIT_VIDEO);
        restore_hints();
        snprintf(msg, 256, "allocation failed");
        return SU_E_RESOURCE_LIMIT;
    }
    if ((d->flags & SU_WINDOW_NO_GAMEPADS) == 0u) {
        w->gamepads = g_sdl.SDL_InitSubSystem(SDL_INIT_GAMEPAD) ? 1 : 0;
    }
    if (!w->gamepads) {
        w->st.flags |= SU_INPUT_FLAG_NO_XINPUT;
    }
    if ((d->flags & SU_WINDOW_RESIZABLE) != 0u) {
        wf |= SDL_WINDOW_RESIZABLE;
    }
    if ((d->flags & SU_WINDOW_FULLSCREEN) != 0u) {
        wf |= SDL_WINDOW_FULLSCREEN;
    }
    w->watching = g_sdl.SDL_AddEventWatch(su_window_sdl3_watch, &w->app) ? 1 : 0;
    if (!w->watching) {
        return fail(w, msg, "SDL could not add an event watcher: %s", g_sdl.SDL_GetError());
    }
    w->win = g_sdl.SDL_CreateWindow(d->title != NULL ? d->title : "Sutekh", (int)d->width, (int)d->height, wf);
    if (w->win == NULL) {
        return fail(w, msg, "SDL could not create the window: %s", g_sdl.SDL_GetError());
    }
    w->window_id = g_sdl.SDL_GetWindowID(w->win);
    drv = g_sdl.SDL_GetCurrentVideoDriver();
    snprintf(w->driver, sizeof w->driver, "%s", drv != NULL ? drv : "");
    props = g_sdl.SDL_GetWindowProperties(w->win);
#if defined(_WIN32)
    if (strcmp(w->driver, "windows") != 0) {
        return fail(w, msg, "SDL chose the video driver \"%s\"; Windows presentation needs the windows driver", w->driver);
    }
    w->hwnd = g_sdl.SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
    if (w->hwnd == NULL) {
        return fail(w, msg, "SDL reported no HWND for the window%s", NULL);
    }
#elif defined(__ANDROID__)
    if (strcmp(w->driver, "android") != 0) {
        return fail(w, msg, "SDL chose the video driver \"%s\"; Android needs the android driver", w->driver);
    }
    w->window_system = SU_RENDER_WINDOW_ANDROID;
    w->surface = g_sdl.SDL_GetPointerProperty(props, SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, NULL);
    if (w->surface == NULL) {
        return fail(w, msg, "SDL reported no native window%s", NULL);
    }
    ANativeWindow_acquire(w->surface);
#else
    if (strcmp(w->driver, "wayland") == 0) {
        w->window_system = SU_RENDER_WINDOW_WAYLAND;
        w->display = g_sdl.SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, NULL);
        w->surface = g_sdl.SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, NULL);
        if (w->display == NULL || w->surface == NULL) {
            return fail(w, msg, "SDL reported no wl_display / wl_surface for the window%s", NULL);
        }
    } else if (strcmp(w->driver, "x11") == 0) {
        w->window_system = SU_RENDER_WINDOW_XLIB;
        w->display = g_sdl.SDL_GetPointerProperty(props, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, NULL);
        w->xid = (uint64_t)g_sdl.SDL_GetNumberProperty(props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0);
        if (w->display == NULL || w->xid == 0u) {
            return fail(w, msg, "SDL reported no X11 Display / Window for the window%s", NULL);
        }
    } else {
        return fail(w, msg, "SDL chose the video driver \"%s\"; only wayland and x11 can present", w->driver);
    }
#endif
    {
        SDL_WindowFlags init_flags = g_sdl.SDL_GetWindowFlags(w->win);
        w->st.focused = (init_flags & SDL_WINDOW_INPUT_FOCUS) != 0u ? 1u : 0u;
        if ((init_flags & SDL_WINDOW_MOUSE_FOCUS) != 0u) {
            float mx = 0.0f;
            float my = 0.0f;
            (void)g_sdl.SDL_GetMouseState(&mx, &my);
            w->tr.last_pointer_x = round_coord(mx);
            w->tr.last_pointer_y = round_coord(my);
            w->tr.have_pointer = 1;
            w->st.pointer_x = w->tr.last_pointer_x;
            w->st.pointer_y = w->tr.last_pointer_y;
            w->st.pointer_inside = 1u;
            w->st.flags |= SU_INPUT_FLAG_POINTER_VALID;
        }
    }
    w->st.flags |= SU_INPUT_FLAG_MOUSE_ABSOLUTE; /* relative mode off */
    {
        int pw = 0;
        int ph = 0;
        (void)g_sdl.SDL_GetWindowSizeInPixels(w->win, &pw, &ph);
        w->last_w = pw > 0 ? (uint32_t)pw : d->width;
        w->last_h = ph > 0 ? (uint32_t)ph : d->height;
    }
    g_window_live = 1;
    *out = w;
    return SU_OK;
}

void su_window_destroy(SuWindow *w) {
    uint32_t i;
    if (w == NULL) {
        return;
    }
    for (i = 0; i < SU_INPUT_MAX_PADS; i++) {
        if (w->pads[i] != NULL) {
            g_sdl.SDL_CloseGamepad(w->pads[i]);
        }
    }
    if (w->relative) {
        (void)g_sdl.SDL_SetWindowRelativeMouseMode(w->win, false);
    }
    if (w->confined) {
        (void)g_sdl.SDL_SetWindowMouseGrab(w->win, false);
    }
    if (w->cursor_hidden) {
        (void)g_sdl.SDL_ShowCursor();
    }
    if (w->text_input) {
        (void)g_sdl.SDL_StopTextInput(w->win);
    }
    if (w->vibrator != NULL) {
        g_sdl.SDL_CloseHaptic(w->vibrator);
    }
#if defined(__ANDROID__)
    if (w->surface != NULL) {
        ANativeWindow_release(w->surface);
    }
#endif
    g_sdl.SDL_RemoveEventWatch(su_window_sdl3_watch, &w->app);
    g_sdl.SDL_DestroyWindow(w->win);
    g_sdl.SDL_QuitSubSystem(OUR_SUBSYSTEMS(w));
    restore_hints();
    free(w);
    g_window_live = 0;
}

uint32_t su_window_render_desc(const SuWindow *w, SuRenderDesc *d) {
    if (w == NULL || d == NULL || d->struct_size != sizeof *d) {
        return SU_E_INVALID_ARGUMENT;
    }
    d->hwnd = w->hwnd;
    d->window_system = w->window_system;
    d->window_display = w->display;
    d->window_surface = w->window_system == SU_RENDER_WINDOW_WAYLAND || w->window_system == SU_RENDER_WINDOW_ANDROID
                            ? w->surface : NULL;
    d->window_id = w->window_system == SU_RENDER_WINDOW_XLIB ? w->xid : 0u;
    d->width = w->last_w != 0u ? w->last_w : 1u;
    d->height = w->last_h != 0u ? w->last_h : 1u;
    return SU_OK;
}

static void on_pad_slot(SuWindow *w, const SDL_Event *e, uint32_t slot, SuInputEvent *ev) {
    if (e->type == SDL_EVENT_GAMEPAD_ADDED) {
        w->pads[slot] = g_sdl.SDL_OpenGamepad(e->gdevice.which);
        if (w->pads[slot] == NULL) {
            /* SDL could not open it: give the slot back and report nothing */
            w->tr.pad_id[slot] = 0u;
            ev->type = 0u;
        }
    } else if (w->pads[slot] != NULL) {
        g_sdl.SDL_CloseGamepad(w->pads[slot]);
        w->pads[slot] = NULL;
    }
}

bool SDLCALL su_window_sdl3_watch(void *userdata, SDL_Event *e) {
    SuSdlAppEvents *a = userdata;
    switch (e->type) {
    case SDL_EVENT_WILL_ENTER_BACKGROUND:
    case SDL_EVENT_DID_ENTER_BACKGROUND:
        a->suspended = 1u;
        a->background = 1;
        break;
    case SDL_EVENT_DID_ENTER_FOREGROUND:
        a->resumed = 1u;
        a->background = 0;
        break;
    case SDL_EVENT_LOW_MEMORY:
        a->low_memory = 1u;
        break;
    case SDL_EVENT_TERMINATING:
        a->terminating = 1;
        break;
    default:
        break;
    }
    return true; /* ignored for watchers */
}

void su_window_sdl3_collect_text(SuInputText *out, const SDL_Event *e, SDL_WindowID id, Uint64 start_ns) {
    if (e->type == SDL_EVENT_TEXT_INPUT && e->text.windowID == id && e->text.timestamp >= start_ns) {
        su_input_text_append(out, e->text.text);
    }
}

#if defined(__ANDROID__)
/* Android's native window: one that went away or was replaced is reported lost, a new one ready. The reference held here
 * keeps the window valid until the renderer has made its surface, whatever the activity does meanwhile. A window that
 * survived the trip to the background is treated as new too: the renderer let go of it. */
static void follow_surface(SuWindow *w, int left, SuWindowEvents *out) {
    void *now = g_sdl.SDL_GetPointerProperty(g_sdl.SDL_GetWindowProperties(w->win), SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER,
                                             NULL);
    if (w->surface != NULL && (left || now != w->surface)) {
        ANativeWindow_release(w->surface);
        w->surface = NULL;
        out->surface_lost = 1;
    }
    if (w->surface == NULL && now != NULL && !w->app.background) {
        ANativeWindow_acquire(now);
        w->surface = now;
        out->surface_ready = 1;
    }
}
#endif

uint32_t su_window_poll(SuWindow *w, SuWindowEvents *out) {
    SuWindowEvents unused;
    SDL_Event e;
    SDL_WindowFlags f;
    uint32_t n = 0;
    uint32_t i;
    int pw = 0;
    int ph = 0;
    uint32_t cw;
    uint32_t ch;
    if (w == NULL) {
        return SU_E_INVALID_ARGUMENT;
    }
    if (out == NULL) {
        out = &unused;
    }
    memset(out, 0, sizeof *out);
    while (g_sdl.SDL_PollEvent(&e)) {
        SuInputEvent ev[SU_SDL_MAX_EVENTS_PER_SDL_EVENT];
        uint32_t slot;
        uint32_t k;
        uint32_t m;
        n++;
        if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
            w->close = 1;
            continue;
        }
        if (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_AC_BACK && !e.key.repeat) {
            out->back++;
            continue;
        }
        if (e.type == SDL_EVENT_TEXT_INPUT) {
            if (w->text_input) {
                su_window_sdl3_collect_text(&out->text, &e, w->window_id, w->text_start_ns);
            }
            continue;
        }
        if (e.type == SDL_EVENT_MOUSE_MOTION || (e.type >= SDL_EVENT_FINGER_DOWN && e.type <= SDL_EVENT_FINGER_CANCELED)) {
            (void)g_sdl.SDL_GetWindowSize(w->win, &w->tr.window_width, &w->tr.window_height);
        }
        if (e.type == SDL_EVENT_WINDOW_MOUSE_ENTER && g_sdl.SDL_GetMouseFocus() == w->win) {
            float mx = 0.0f;
            float my = 0.0f;
            (void)g_sdl.SDL_GetMouseState(&mx, &my);
            w->tr.last_pointer_x = round_coord(mx);
            w->tr.last_pointer_y = round_coord(my);
            w->tr.have_pointer = 1;
        }
        m = su_window_sdl3_translate(&w->tr, &e, now_ns(), ev, &slot);
        if (slot != UINT32_MAX && m > 0u) {
            on_pad_slot(w, &e, slot, &ev[0]);
        }
        for (k = 0; k < m; k++) {
            if (ev[k].type != 0u) {
                (void)su_input_state_apply(&w->st, &ev[k]);
            }
        }
    }
    out->suspended = w->app.suspended; /* su_window_sdl3_watch, called by SDL_PollEvent above */
    out->resumed = w->app.resumed;
    out->low_memory = w->app.low_memory;
    w->app.suspended = w->app.resumed = w->app.low_memory = 0u;
    if (w->app.terminating) {
        w->close = 1;
    }
#if defined(__ANDROID__)
    follow_surface(w, out->suspended != 0u, out);
#endif
    f = g_sdl.SDL_GetWindowFlags(w->win);
    (void)g_sdl.SDL_GetWindowSizeInPixels(w->win, &pw, &ph);
    cw = pw > 0 ? (uint32_t)pw : 0u;
    ch = ph > 0 ? (uint32_t)ph : 0u;
    if ((f & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN | SDL_WINDOW_OCCLUDED)) != 0u) {
        cw = 0u;
        ch = 0u;
    }
#if defined(__ANDROID__)
    if (w->surface == NULL) {
        cw = 0u;
        ch = 0u;
    }
#endif
    {
        SDL_Rect safe = {0, 0, 0, 0};
        out->close_requested = w->close ? 1u : 0u;
        out->resized = cw != w->last_w || ch != w->last_h;
        out->width = cw;
        out->height = ch;
        out->presentable = cw != 0u && ch != 0u;
        out->focused = w->st.focused;
        for (i = 0; i < SU_INPUT_MAX_PADS; i++) {
            out->pads_connected |= w->st.pads[i].connected ? 1u << i : 0u;
        }
        out->events = n;
        out->pointer_x = w->st.pointer_x;
        out->pointer_y = w->st.pointer_y;
        out->pointer_inside = w->st.pointer_inside;
        out->pixel_density = g_sdl.SDL_GetWindowPixelDensity(w->win);
        out->display_scale = g_sdl.SDL_GetWindowDisplayScale(w->win);
        if (out->display_scale > 0.0f && out->pixel_density > 0.0f) {
            out->display_scale /= out->pixel_density;
        } else {
            out->display_scale = 1.0f;
        }
        if (!g_sdl.SDL_GetWindowSafeArea(w->win, &safe) || safe.x < 0 || safe.y < 0 || safe.w <= 0 || safe.h <= 0) {
            safe.x = safe.y = 0;
            (void)g_sdl.SDL_GetWindowSize(w->win, &safe.w, &safe.h);
        }
        out->safe_x = (uint32_t)safe.x;
        out->safe_y = (uint32_t)safe.y;
        out->safe_width = (uint32_t)(safe.w > 0 ? safe.w : 0);
        out->safe_height = (uint32_t)(safe.h > 0 ? safe.h : 0);
        out->keyboard_shown = g_sdl.SDL_ScreenKeyboardShown(w->win) ? 1u : 0u;
    }
    w->last_w = cw;
    w->last_h = ch;
    return SU_OK;
}

uint32_t su_window_sample_input(SuWindow *w, SuInputState *out) {
    if (w == NULL || out == NULL) {
        return SU_E_INVALID_ARGUMENT;
    }
    su_input_state_take(&w->st, now_ns(), out);
    return SU_OK;
}

uint32_t su_window_set_relative_mouse(SuWindow *w, int on) {
    if (w == NULL) {
        return SU_E_INVALID_ARGUMENT;
    }
    if (!g_sdl.SDL_SetWindowRelativeMouseMode(w->win, on != 0)) {
        return SU_E_UNSUPPORTED_METHOD;
    }
    w->relative = on != 0;
    if (w->relative) {
        w->st.flags &= ~SU_INPUT_FLAG_MOUSE_ABSOLUTE;
    } else {
        w->st.flags |= SU_INPUT_FLAG_MOUSE_ABSOLUTE;
    }
    return SU_OK;
}

uint32_t su_window_set_cursor_visible(SuWindow *w, int visible) {
    if (w == NULL) {
        return SU_E_INVALID_ARGUMENT;
    }
    if (visible != 0) {
        if (!g_sdl.SDL_ShowCursor()) {
            return SU_E_UNSUPPORTED_METHOD;
        }
        w->cursor_hidden = 0;
    } else {
        if (!g_sdl.SDL_HideCursor()) {
            return SU_E_UNSUPPORTED_METHOD;
        }
        w->cursor_hidden = 1;
    }
    return SU_OK;
}

uint32_t su_window_set_mouse_confine(SuWindow *w, int confined) {
    if (w == NULL) {
        return SU_E_INVALID_ARGUMENT;
    }
    if (!g_sdl.SDL_SetWindowMouseGrab(w->win, confined != 0)) {
        return SU_E_UNSUPPORTED_METHOD;
    }
    w->confined = confined != 0;
    return SU_OK;
}

uint32_t su_window_set_text_input(SuWindow *w, int on) {
    bool enabled = on != 0;
    Uint64 start_ns;
    if (w == NULL) {
        return SU_E_UNSUPPORTED_METHOD;
    }
    if (w->text_input == enabled) {
        return SU_OK;
    }
    /* Ignore queued text from a previous activation. */
    start_ns = g_sdl.SDL_GetTicksNS();
    if (!(enabled ? g_sdl.SDL_StartTextInput(w->win) : g_sdl.SDL_StopTextInput(w->win))) {
        return SU_E_UNSUPPORTED_METHOD;
    }
    w->text_input = enabled;
    w->text_start_ns = start_ns;
    return SU_OK;
}

uint32_t su_window_set_text_area(SuWindow *w, int32_t x, int32_t y, uint32_t width, uint32_t height) {
    SDL_Rect r;
    if (w == NULL || width > 65536u || height > 65536u) {
        return SU_E_INVALID_ARGUMENT;
    }
    r.x = x;
    r.y = y;
    r.w = (int)width;
    r.h = (int)height;
    return g_sdl.SDL_SetTextInputArea(w->win, &r, 0) ? SU_OK : SU_E_UNSUPPORTED_METHOD;
}

uint32_t su_window_pad_rumble(SuWindow *w, uint32_t pad_index, float low_freq, float high_freq, uint32_t duration_ms) {
    if (w == NULL || pad_index >= SU_INPUT_MAX_PADS || !(low_freq >= 0.0f && low_freq <= 1.0f) ||
        !(high_freq >= 0.0f && high_freq <= 1.0f)) {
        return SU_E_INVALID_ARGUMENT;
    }
    if (!w->gamepads) {
        return SU_E_UNSUPPORTED_METHOD;
    }
    if (w->pads[pad_index] == NULL) {
        return SU_E_INVALID_ARGUMENT;
    }
    if (duration_ms == 0u) {
        low_freq = high_freq = 0.0f;
    }
    /* false: this controller has no motors */
    (void)g_sdl.SDL_RumbleGamepad(w->pads[pad_index], (Uint16)lrintf(low_freq * 65535.0f), (Uint16)lrintf(high_freq * 65535.0f),
                                  duration_ms);
    return SU_OK;
}

uint32_t su_window_vibrate(SuWindow *w, float strength, uint32_t duration_ms) {
    if (w == NULL || !(strength >= 0.0f && strength <= 1.0f) || duration_ms > 5000u) {
        return SU_E_INVALID_ARGUMENT;
    }
#if defined(__ANDROID__)
    if (w->vibrator == NULL) {
        SDL_HapticID *ids;
        int n = 0;
        if (!w->haptics) {
            w->haptics = g_sdl.SDL_InitSubSystem(SDL_INIT_HAPTIC) ? 1 : 0;
        }
        ids = w->haptics ? g_sdl.SDL_GetHaptics(&n) : NULL;
        if (ids != NULL && n > 0) {
            w->vibrator = g_sdl.SDL_OpenHaptic(ids[0]);
        }
        g_sdl.SDL_free(ids);
        if (w->vibrator != NULL && !g_sdl.SDL_InitHapticRumble(w->vibrator)) {
            g_sdl.SDL_CloseHaptic(w->vibrator);
            w->vibrator = NULL;
        }
    }
    if (w->vibrator == NULL) {
        return SU_E_UNSUPPORTED_METHOD;
    }
    if (duration_ms == 0u || strength == 0.0f) {
        return g_sdl.SDL_StopHapticRumble(w->vibrator) ? SU_OK : SU_E_UNSUPPORTED_METHOD;
    }
    return g_sdl.SDL_PlayHapticRumble(w->vibrator, strength, duration_ms) ? SU_OK : SU_E_UNSUPPORTED_METHOD;
#else
    return SU_E_UNSUPPORTED_METHOD; /* SDL's haptic devices on a desktop are wheels and joysticks, not the machine */
#endif
}

uint32_t su_window_keep_awake(SuWindow *w, int on) {
    if (w == NULL) {
        return SU_E_INVALID_ARGUMENT;
    }
    return (on ? g_sdl.SDL_DisableScreenSaver() : g_sdl.SDL_EnableScreenSaver()) ? SU_OK : SU_E_UNSUPPORTED_METHOD;
}

uint32_t su_window_set_frame_rate(SuWindow *w, float frames_per_second) {
    if (w == NULL || !(frames_per_second >= 0.0f && frames_per_second <= 1000.0f)) {
        return SU_E_INVALID_ARGUMENT;
    }
#if defined(__ANDROID__)
    if (w->surface != NULL) {
        /* since Android 11 (API 30), so looked up at run time */
        int32_t (*set)(ANativeWindow *, float, int8_t) = NULL;
        *(void **)&set = dlsym(RTLD_DEFAULT, "ANativeWindow_setFrameRate");
        if (set != NULL && set(w->surface, frames_per_second, 0) == 0) {
            return SU_OK;
        }
    }
#endif
    return SU_E_UNSUPPORTED_METHOD;
}

uint32_t su_window_get_clipboard_text(SuWindow *w, char *out, size_t capacity, size_t *required) {
    char *text;
    uint32_t status = SU_E_UNSUPPORTED_METHOD;
    if (required == NULL || (out == NULL) != (capacity == 0u)) {
        return SU_E_INVALID_ARGUMENT;
    }
    *required = 0u;
    if (out != NULL) {
        out[0] = '\0';
    }
    if (w == NULL) {
        return status;
    }
    (void)g_sdl.SDL_ClearError();
    text = g_sdl.SDL_GetClipboardText();
    if (text != NULL && (text[0] != '\0' || g_sdl.SDL_GetError()[0] == '\0')) {
        status = su_input_clipboard_copy(text, out, capacity, required);
    }
    g_sdl.SDL_free(text);
    return status;
}

uint32_t su_window_set_clipboard_text(SuWindow *w, const char *text) {
    if (w == NULL) {
        return SU_E_UNSUPPORTED_METHOD;
    }
    if (text == NULL || !su_utf8_valid(text)) {
        return SU_E_INVALID_ARGUMENT;
    }
    return g_sdl.SDL_SetClipboardText(text) ? SU_OK : SU_E_UNSUPPORTED_METHOD;
}

void su_window_set_title(SuWindow *w, const char *title) {
    if (w != NULL && title != NULL) {
        (void)g_sdl.SDL_SetWindowTitle(w->win, title);
    }
}

uint32_t su_window_set_size(SuWindow *w, uint32_t width, uint32_t height) {
    if (w == NULL || width == 0u || height == 0u || width > 16384u || height > 16384u) {
        return SU_E_INVALID_ARGUMENT;
    }
    return g_sdl.SDL_SetWindowSize(w->win, (int)width, (int)height) ? SU_OK : SU_E_UNSUPPORTED_METHOD;
}

uint32_t su_window_minimize(SuWindow *w) {
    if (w == NULL) {
        return SU_E_INVALID_ARGUMENT;
    }
    return g_sdl.SDL_MinimizeWindow(w->win) ? SU_OK : SU_E_UNSUPPORTED_METHOD;
}

uint32_t su_window_restore(SuWindow *w) {
    if (w == NULL) {
        return SU_E_INVALID_ARGUMENT;
    }
    return g_sdl.SDL_RestoreWindow(w->win) ? SU_OK : SU_E_UNSUPPORTED_METHOD;
}

uint32_t su_window_info(const SuWindow *w, SuWindowInfo *out) {
    int v;
    if (w == NULL || out == NULL) {
        return SU_E_INVALID_ARGUMENT;
    }
    memset(out, 0, sizeof *out);
    v = g_sdl.SDL_GetVersion();
    snprintf(out->backend, sizeof out->backend, "SDL %d.%d.%d", SDL_VERSIONNUM_MAJOR(v), SDL_VERSIONNUM_MINOR(v),
             SDL_VERSIONNUM_MICRO(v));
    snprintf(out->video_driver, sizeof out->video_driver, "%s", w->driver);
    out->window_system = w->window_system;
    out->gamepads = w->gamepads ? 1u : 0u;
    out->relative_mouse = w->relative ? 1u : 0u;
    out->pixel_density = g_sdl.SDL_GetWindowPixelDensity(w->win);
    {
        const SDL_DisplayMode *mode = g_sdl.SDL_GetCurrentDisplayMode(g_sdl.SDL_GetDisplayForWindow(w->win));
        out->refresh_rate = mode != NULL ? mode->refresh_rate : 0.0f;
    }
    return SU_OK;
}
