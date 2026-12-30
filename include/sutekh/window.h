/* Sutekh window (generation 1): a native window for the renderer's swapchain and native input, on Linux, Windows and
 * Android.
 *
 * Windows hosts can also create their own HWND and use su_input_win32 (sutekh/input.h); a host loop looks the same
 * everywhere: create a window, create the renderer on it
 * (su_window_render_desc fills SuRenderDesc), and every frame poll the window, forward a size change to
 * su_render_resize, sample the input state, and map it per tick (su_input_mapper_tick).
 *
 * Backend: SDL 3 (zlib), opened at run time (libSDL3.so.0, 3.2.0 or later; SUTEKH_SDL3_LIBRARY overrides the
 * name), so nothing links against SDL and a build or run that never creates a window never loads it. SDL picks
 * Wayland when the session has it, else X11 (also XWayland); SDL_VIDEO_DRIVER=x11 forces X11. Only those two are
 * tried, never a console (KMS/DRM) or dummy driver. The renderer presents to the window's own wl_surface or X11
 * window through VK_KHR_wayland_surface / VK_KHR_xlib_surface (sutekh/render.h, window_system) and owns the
 * instance and the surface. The window is created with SDL_WINDOW_VULKAN, as SDL requires for a window Vulkan
 * presents to; with it SDL loads the Vulkan loader itself (so window creation also fails without one), but it
 * creates no Vulkan objects. Decision record: docs/BACKENDS_AND_DEPENDENCIES.md.
 *
 * Input has the Win32 backend's conventions (sutekh/input.h, portable device events): keys by physical position
 * (scan code set 1, from SDL's USB HID scancodes, independent of the keyboard layout), gamepads in the XInput
 * button bits and ranges (+y up, triggers 0..255) through SDL's gamepad API (which includes the Steam Deck's
 * controls and Steam Input's virtual pads; pads take slots 0..3 in connection order), mouse motion in counts and
 * the wheel in 120ths of a notch. So the same physical input gives the same SuInputState, and the same
 * per-tick records, on Windows and Linux. With relative mouse mode on (the camera case: the pointer is hidden and
 * confined, and motion is the device's unaccelerated motion) motion is device counts like Raw Input; with it off
 * motion is the difference of pointer positions in window coordinates (SDL's logical units: pixels at pixel
 * density 1, fewer than pixels on a scaled display) and SU_INPUT_FLAG_MOUSE_ABSOLUTE is set.
 *
 * Android: SDL's own activity runs the program (its main is SDL_main, see sutekh/app.h) and owns the one window, which
 * always has the size of the screen part the app got. What is different from a desktop:
 *   - The app is sent to the background and brought back. su_window_poll reports `suspended` once; the host saves what
 *     must not be lost, since the system may end a background app without another word. The next poll sleeps until the
 *     app is back (sound is paused with it).
 *   - The native surface goes with it: surface_lost, and surface_ready with a new one. su_window_follow does what the
 *     renderer needs for that, and for size changes.
 *   - Fingers arrive as touch contacts (SuInputState.touches), not as a mouse; sutekh/touch.h turns them into controls
 *     and a pointer. safe_* is the part of the window without camera holes and system bars, display_scale the size of a
 *     finger-friendly unit.
 *   - The Back button or gesture is reported in `back` instead of ending the app.
 *
 * Failure is structured: without the SDL3 library, without a Wayland or X11 display, or when SDL refuses the
 * window, su_window_create returns SU_E_UNSUPPORTED_METHOD with a plain-language message, and nothing else is
 * affected (offscreen rendering still works). Headless builds and the core never depend on this library.
 *
 * Library: su_window (static; only when the pinned SDL3 headers are present:
 * tools/bootstrap_sdl3_headers.py). Threading: SDL's video subsystem is process-global, so one window per process,
 * created, polled and destroyed on the same thread (the main thread on most platforms). */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#ifndef SUTEKH_WINDOW_H
#define SUTEKH_WINDOW_H

#include <stdint.h>

#include "sutekh/input.h"
#include "sutekh/render.h"
#include "sutekh/status.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SU_WINDOW_API
#define SU_WINDOW_API_VERSION 4u              /* 4: Android, touch, app life cycle, rumble */

typedef struct SuWindow SuWindow;

#define SU_WINDOW_RESIZABLE 0x1u    /* the user can resize the window */
#define SU_WINDOW_FULLSCREEN 0x2u   /* borderless fullscreen on the current display (a Steam Deck session). Android:
                                     * without the status and navigation bars; a swipe from the edge shows them for a
                                     * moment. Games want this, or the bars lie over the picture */
#define SU_WINDOW_NO_GAMEPADS 0x4u  /* do not start SDL's gamepad subsystem (SU_INPUT_FLAG_NO_XINPUT is then set) */
/* API 4, phones and tablets: hold the screen this way, whichever of the two sides is up; neither or both: any way. The
 * app's manifest should say the same, or the picture turns once at the start. Ignored on desktops. */
#define SU_WINDOW_LANDSCAPE 0x8u
#define SU_WINDOW_PORTRAIT 0x10u

typedef struct SuWindowDesc {
    uint32_t struct_size;   /* sizeof(SuWindowDesc) */
    uint32_t flags;         /* SU_WINDOW_* */
    const char *title;      /* UTF-8; NULL: "Sutekh" */
    uint32_t width, height; /* requested size in window coordinates (pixels at scale 1), 1..16384 */
} SuWindowDesc;

/* Opens the window (shown at once). SU_E_INVALID_ARGUMENT for a bad descriptor or when a window already exists in
 * this process; SU_E_UNSUPPORTED_METHOD when the SDL3 library cannot be loaded (or is older than 3.2.0), when
 * neither a Wayland nor an X11 display can be opened, or when SDL refuses the window. message (optional, 256 bytes)
 * says why. A missing gamepad subsystem is not an error (the window works; pads never connect). */
SU_WINDOW_API uint32_t su_window_create(const SuWindowDesc *desc, SuWindow **out, char message[256]);
/* Closes the gamepads and the window and stops the SDL subsystems su_window_create started (video, gamepad) with
 * SDL_QuitSubSystem, not SDL_Quit, so other SDL use in the process is unaffected. The renderer presenting to it
 * must be destroyed first. NULL is ignored. */
SU_WINDOW_API void su_window_destroy(SuWindow *w);

/* Fills the window fields of a renderer descriptor (struct_size must be sizeof(SuRenderDesc)): window_system,
 * window_display, window_surface, window_id, and width/height with the current size in pixels. hwnd stays NULL.
 * SU_E_INVALID_ARGUMENT otherwise. */
SU_WINDOW_API uint32_t su_window_render_desc(const SuWindow *w, SuRenderDesc *d);

/* What happened since the previous poll. */
typedef struct SuWindowEvents {
    uint32_t close_requested;  /* the user closed the window, or the process got SIGINT/SIGTERM (stays set) */
    uint32_t resized;          /* width/height differ from the previous poll's: call su_render_resize */
    uint32_t width, height;    /* drawable size in pixels; 0 x 0 while minimized, hidden or occluded, as Win32's
                                  WM_SIZE reports a minimized window, so su_render_resize pauses presentation */
    uint32_t presentable;      /* 1 when width and height are non-zero */
    uint32_t focused;          /* 1 while the window has keyboard focus */
    uint32_t pads_connected;   /* bit i: pad slot i has a controller */
    uint32_t events;           /* SDL events processed by this poll */
    int32_t pointer_x;         /* last reported pointer X in window coordinates (pixels at pixel_density == 1) */
    int32_t pointer_y;         /* last reported pointer Y in window coordinates (pixels at pixel_density == 1) */
    uint32_t pointer_inside;   /* 1 while the pointer is inside the window client area, 0 outside or unknown */
    float pixel_density;       /* drawable pixels per window coordinate; multiply pointer_x and pointer_y by
                                  pixel_density to convert window coordinates to framebuffer/drawable pixels */
    SuInputText text;          /* committed text for this poll, owned by the caller */
    /* ---- API 4 ---- */
    uint32_t suspended;        /* 1: the app left the screen since the previous poll. Save now: the next poll returns only
                                  when the app is back, and it may never come back (Android) */
    uint32_t resumed;          /* 1: the app is back on the screen since the previous poll */
    uint32_t surface_lost;     /* 1: the native surface is gone: su_render_surface_release (su_window_follow does it) */
    uint32_t surface_ready;    /* 1: there is a new one: su_render_surface_attach (su_window_follow does it) */
    uint32_t low_memory;       /* 1: the system asks for memory: drop caches, or it ends background apps first */
    uint32_t back;             /* times the Back button or gesture was used since the previous poll (Android) */
    uint32_t keyboard_shown;   /* 1 while the on-screen keyboard is open */
    uint32_t safe_x, safe_y, safe_width, safe_height; /* the part of the window free of camera holes, round corners and
                                  system bars, in window coordinates */
    float display_scale;       /* window coordinates per unit of 1/160 inch (Android) or 1/96 inch (desktops): sizes that
                                  fingers and eyes should find the same on every screen are given in such units */
} SuWindowEvents;

/* Processes every pending window-system event: window state, and keyboard, mouse and gamepad events into the
 * window's input state. Call once per frame, before su_window_sample_input. out may be NULL. */
SU_WINDOW_API uint32_t su_window_poll(SuWindow *w, SuWindowEvents *out);
/* Keeps a renderer on this window; call after su_window_poll and before drawing. Releases the surface when it is lost,
 * attaches the new one, forwards a new size. SU_OK: draw; SU_E_RESOURCE_LIMIT: nothing to draw to now (minimized or in
 * the background); otherwise what su_render_surface_attach reported. */
static inline uint32_t su_window_follow(const SuWindow *w, const SuWindowEvents *ev, SuRenderer *r) {
    uint32_t st;
    if (w == NULL || ev == NULL || r == NULL) {
        return SU_E_INVALID_ARGUMENT;
    }
    if (ev->surface_lost != 0u) {
        st = su_render_surface_release(r);
        if (st != SU_OK) {
            return st;
        }
    }
    if (ev->surface_ready != 0u) {
        SuRenderDesc d = {0};
        d.struct_size = sizeof d;
        d.device_index = -1;
        st = su_window_render_desc(w, &d);
        if (st == SU_OK) {
            st = su_render_surface_attach(r, &d);
        }
        if (st != SU_OK) {
            return st;
        }
    } else if (ev->resized != 0u) {
        su_render_resize(r, ev->width, ev->height);
    }
    return ev->presentable != 0u ? SU_OK : SU_E_RESOURCE_LIMIT;
}

/* The input state, with sample_ns = now (su_platform monotonic clock); then clears the relative quantities and
 * the per-sample flags, as su_input_win32_sample does. */
SU_WINDOW_API uint32_t su_window_sample_input(SuWindow *w, SuInputState *out);
/* Relative mouse mode (hidden, confined pointer; unaccelerated device motion): on for a mouse-driven camera.
 * SU_E_UNSUPPORTED_METHOD when the window system refuses it (the mode is then unchanged). */
SU_WINDOW_API uint32_t su_window_set_relative_mouse(SuWindow *w, int on);
/* Shows (visible != 0) or hides (visible == 0) the OS cursor. SU_E_INVALID_ARGUMENT if w is NULL;
 * SU_E_UNSUPPORTED_METHOD if the window system refuses it. Relative mouse mode keeps the cursor hidden
 * regardless of this setting; the requested visibility applies when relative mode is disabled. */
SU_WINDOW_API uint32_t su_window_set_cursor_visible(SuWindow *w, int visible);
/* Confines (confined != 0) or releases (confined == 0) the pointer to the window client area without entering
 * relative mouse mode. Cursor visibility and relative mode keep their independent settings. SU_E_INVALID_ARGUMENT if w is
 * NULL; SU_E_UNSUPPORTED_METHOD if the window system refuses it. */
SU_WINDOW_API uint32_t su_window_set_mouse_confine(SuWindow *w, int confined);

/* Opts into OS text entry for this window (off by default). Text and key state are
 * delivered through the usual poll. Returns SU_E_UNSUPPORTED_METHOD without a window
 * or when the platform refuses the request. */
SU_WINDOW_API uint32_t su_window_set_text_input(SuWindow *w, int on);
/* API 4: where the edited text is, in window coordinates, so that the on-screen keyboard (which text input opens on
 * phones) and input-method windows do not cover it. */
SU_WINDOW_API uint32_t su_window_set_text_area(SuWindow *w, int32_t x, int32_t y, uint32_t width, uint32_t height);
/* Clipboard get reports the required capacity including NUL. Pass out = NULL and
 * capacity = 0 to query it. An undersized buffer returns SU_E_RESOURCE_LIMIT with an
 * empty string. Clipboard unavailable or no window returns SU_E_UNSUPPORTED_METHOD.
 * Set takes a NUL-terminated UTF-8 string. */
SU_WINDOW_API uint32_t su_window_get_clipboard_text(SuWindow *w, char *out, size_t capacity, size_t *required);
SU_WINDOW_API uint32_t su_window_set_clipboard_text(SuWindow *w, const char *text);

SU_WINDOW_API void su_window_set_title(SuWindow *w, const char *title);
/* Requests a size (window coordinates), minimizes or restores. Requests: the window system may refuse or delay
 * them (a Wayland compositor may ignore a minimize, and never reports one), and su_window_poll reports what
 * actually happened. */
SU_WINDOW_API uint32_t su_window_set_size(SuWindow *w, uint32_t width, uint32_t height);
SU_WINDOW_API uint32_t su_window_minimize(SuWindow *w);
SU_WINDOW_API uint32_t su_window_restore(SuWindow *w);

/* ---- API 4 ---- */

/* Runs the low- and high-frequency motors of a controller at 0..1 for duration_ms (0 stops them). A controller without
 * motors is SU_OK and does nothing. SU_E_INVALID_ARGUMENT: a bad slot, no controller in it, or a strength that is not
 * in 0..1; SU_E_UNSUPPORTED_METHOD: no gamepad subsystem. */
SU_WINDOW_API uint32_t su_window_pad_rumble(SuWindow *w, uint32_t pad_index, float low_freq, float high_freq,
                                            uint32_t duration_ms);
/* Vibrates the phone itself at strength 0..1 for duration_ms, at most 5000 (0 stops). SU_E_UNSUPPORTED_METHOD where
 * there is no vibration motor (every desktop) or the app lacks android.permission.VIBRATE. */
SU_WINDOW_API uint32_t su_window_vibrate(SuWindow *w, float strength, uint32_t duration_ms);
/* While on (the default), the screen does not dim or lock while the window is open. Turn it off in menus. */
SU_WINDOW_API uint32_t su_window_keep_awake(SuWindow *w, int on);
/* Tells the display how often the host presents (30, 60, 120...; 0: no wish), so that a phone can lower its refresh rate
 * and save power, or raise it. A wish: pace the loop as well. SU_E_UNSUPPORTED_METHOD before Android 11 and elsewhere. */
SU_WINDOW_API uint32_t su_window_set_frame_rate(SuWindow *w, float frames_per_second);

typedef struct SuWindowInfo {
    char backend[32];          /* "SDL 3.4.16": the runtime library's version */
    char video_driver[16];     /* "wayland", "x11", "windows" or "android" */
    uint32_t window_system;    /* SU_RENDER_WINDOW_*; NONE on Windows (an HWND) */
    uint32_t gamepads;         /* 1 when the gamepad subsystem is running */
    uint32_t relative_mouse;   /* 1 while relative mouse mode is on */
    float pixel_density;       /* drawable pixels per window coordinate (multiply window coords by pixel_density
                                  to get framebuffer/drawable pixels) */
    float refresh_rate;        /* API 4: of the display the window is on, in Hz; 0 when unknown */
} SuWindowInfo;
SU_WINDOW_API uint32_t su_window_info(const SuWindow *w, SuWindowInfo *out);

#ifdef __cplusplus
}
#endif

#endif
