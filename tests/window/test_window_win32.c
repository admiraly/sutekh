/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#include "sutekh/window.h"

#include <SDL3/SDL_events.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>

/* The app's life cycle, with the running SDL: such an event reaches only the event watchers, never the queue. Here it is
 * pushed, which calls the watchers, and then taken out of the queue. */
static int life_cycle(SuWindow *window) {
    static const Uint32 types[] = {SDL_EVENT_WILL_ENTER_BACKGROUND, SDL_EVENT_DID_ENTER_FOREGROUND, SDL_EVENT_LOW_MEMORY};
    HMODULE sdl = GetModuleHandleA("SDL3.dll");
    bool(SDLCALL * push)(SDL_Event *) = NULL;
    void(SDLCALL * flush)(Uint32) = NULL;
    FARPROC p;
    SuWindowEvents ev;
    uint32_t i;
    if (sdl == NULL) {
        fprintf(stderr, "life cycle not checked: SDL has another file name\n");
        return 1;
    }
    p = GetProcAddress(sdl, "SDL_PushEvent");
    memcpy(&push, &p, sizeof push);
    p = GetProcAddress(sdl, "SDL_FlushEvent");
    memcpy(&flush, &p, sizeof flush);
    if (push == NULL || flush == NULL) {
        return 0;
    }
    for (i = 0; i < 3u; i++) {
        SDL_Event e = {0};
        e.type = types[i];
        (void)push(&e);
        flush(types[i]);
        if (su_window_poll(window, &ev) != SU_OK || ev.suspended != (i == 0u) || ev.resumed != (i == 1u) ||
            ev.low_memory != (i == 2u) || ev.close_requested) {
            fprintf(stderr, "event %#x: suspended %u, resumed %u, low memory %u\n", (unsigned)types[i], (unsigned)ev.suspended,
                    (unsigned)ev.resumed, (unsigned)ev.low_memory);
            return 0;
        }
    }
    return su_window_poll(window, &ev) == SU_OK && !ev.suspended && !ev.resumed && !ev.low_memory; /* reported once */
}

int main(void) {
    SuWindow *window = NULL;
    const SuWindowDesc desc = {sizeof desc, SU_WINDOW_RESIZABLE | SU_WINDOW_NO_GAMEPADS,
                               "Sutekh Windows smoke", 640, 360};
    char message[256];
    const uint32_t status = su_window_create(&desc, &window, message);
    if (status == SU_E_UNSUPPORTED_METHOD) {
        fprintf(stderr, "SKIP: %s\n", message);
        return 77;
    }
    if (status != SU_OK) {
        fprintf(stderr, "Window creation failed (%u): %s\n", (unsigned)status, message);
        return 1;
    }
    SuRenderDesc renderer = {.struct_size = sizeof renderer};
    SuWindowInfo info;
    SuWindowEvents events;
    SuInputState input;
    int ok = su_window_info(window, &info) == SU_OK && strcmp(info.video_driver, "windows") == 0 &&
             su_window_render_desc(window, &renderer) == SU_OK && renderer.hwnd != NULL &&
             renderer.window_system == SU_RENDER_WINDOW_NONE && renderer.window_display == NULL &&
             renderer.window_surface == NULL && renderer.window_id == 0u &&
             renderer.width > 0u && renderer.height > 0u && su_window_poll(window, &events) == SU_OK &&
             su_window_sample_input(window, &input) == SU_OK && life_cycle(window);
    su_window_destroy(window);
    if (!ok) {
        fprintf(stderr, "Win32 window did not supply a usable renderer descriptor, input sample and life cycle\n");
    }
    return ok ? 0 : 1;
}
