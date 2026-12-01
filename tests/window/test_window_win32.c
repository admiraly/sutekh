/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#include "sutekh/window.h"

#include <stdio.h>
#include <string.h>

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
             su_window_sample_input(window, &input) == SU_OK;
    su_window_destroy(window);
    if (!ok) {
        fprintf(stderr, "Win32 window did not supply a usable renderer descriptor and input sample\n");
    }
    return ok ? 0 : 1;
}
