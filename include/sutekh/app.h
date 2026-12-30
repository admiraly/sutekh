/* Sutekh app services (generation 1): what a game needs from the system around it, the same on phones and desktops:
 * its entry point, private storage, the files packaged with it, the log, facts about the device, frame pacing.
 *
 *   #include "sutekh/app.h"
 *   SU_APP_MAIN(argc, argv) {
 *       SuAppDesc d = {0};
 *       d.struct_size = sizeof d;
 *       d.organisation = "Example"; d.name = "Game";
 *       su_app_create(&d, &app, message);
 *       ...
 *   }
 *
 * Android: SDL's activity (org.libsdl.app.SDLActivity) loads libmain.so, which holds the game and Sutekh, and calls
 * SDL_main on a thread of its own; SU_APP_MAIN gives it that name. su_app finds the running activity through the SDL
 * library of the app package, so it works only inside such an app. Private storage is the app's files directory (removed
 * with the app; part of the system's backup unless the manifest says otherwise), packaged files are the APK's assets.
 * Desktops: private storage is %LOCALAPPDATA%\organisation\name, or $XDG_DATA_HOME (~/.local/share) on Linux; packaged
 * files are a directory, by default "assets" next to the executable. SDL is needed there only for su_app_open_url on
 * Linux.
 *
 * Threading: su_app_log, su_app_asset_* and su_app_pace may be called on any thread; the rest on one thread at a time.
 *
 * Library: su_app (static). No simulation target links it. */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#ifndef SUTEKH_APP_H
#define SUTEKH_APP_H

#include <stddef.h>
#include <stdint.h>

#include "sutekh/status.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SU_APP_API_VERSION 1u

/* Defines the program's entry point: SU_APP_MAIN(argc, argv) { ... return 0; }. On Android the process stays alive after
 * it returns and may run it again, so static variables are not zero the second time. */
#if defined(__ANDROID__)
#define SU_APP_MAIN(argc, argv)                                                  \
    __attribute__((visibility("default"))) int SDL_main(int argc, char *argv[]); \
    int SDL_main(int argc, char *argv[])
#else
#define SU_APP_MAIN(argc, argv) int main(int argc, char *argv[])
#endif

typedef struct SuApp SuApp;

/* Android: what the program prints to stdout and stderr goes to the system log (it is lost otherwise). */
#define SU_APP_LOG_STDIO 0x1u

typedef struct SuAppDesc {
    size_t struct_size;       /* sizeof(SuAppDesc) */
    const char *organisation; /* desktops: directory names of the private storage. 1..64 of [A-Za-z0-9 ._-], not starting */
    const char *name;         /* or ending with a dot or space. name is also the log's tag */
    const char *data_dir;     /* desktops: private storage at this place instead (tests, portable installs); NULL: as above */
    const char *asset_dir;    /* desktops: directory of the packaged files; NULL: "assets" next to the executable */
    uint32_t flags;           /* SU_APP_* */
    uint32_t reserved0;
} SuAppDesc;

/* message (optional, 256 bytes) says what is missing. SU_E_IO: the private storage cannot be created;
 * SU_E_UNSUPPORTED_METHOD: not inside an app with SDL's activity (Android). */
uint32_t su_app_create(const SuAppDesc *desc, SuApp **out, char message[256]);
void su_app_destroy(SuApp *app);

/* Private directories, UTF-8, '/' separators, ending with '/'. The cache may be emptied by the system at any time. */
const char *su_app_data_dir(const SuApp *app);
const char *su_app_cache_dir(const SuApp *app);

/* ---- private files: settings, progress ----
 * name is 1..64 of [A-Za-z0-9._-] and does not start with a dot.
 *
 * su_app_save writes a new file, waits until the storage has it, and only then puts it in place of the old one: whenever
 * the power goes or the system ends the app, the old or the new content is there, complete. That takes milliseconds;
 * save when something was gained, and when SuWindowEvents.suspended is set, not every frame. */
uint32_t su_app_save(SuApp *app, const char *name, const void *bytes, size_t len);
/* The whole file in memory that su_app_free releases, with a zero byte after the last (not counted). SU_E_IO: missing
 * (see su_app_saved) or unreadable; SU_E_RESOURCE_LIMIT: longer than max_len, or no memory. */
uint32_t su_app_load(SuApp *app, const char *name, size_t max_len, void **bytes, size_t *len);
void su_app_free(void *bytes);
int su_app_saved(SuApp *app, const char *name); /* 1: there is such a file */
/* SU_OK also when there was none. */
uint32_t su_app_remove(SuApp *app, const char *name);

/* ---- packaged files ----
 * path is relative with '/' separators, without empty, "." or ".." parts: "packs/town.supak". The bytes start at a
 * 16-byte boundary, so su_asset_pak_open takes them with SU_ASSET_PAK_BORROW; close the pack first, then the file.
 * Android maps files that the package stores uncompressed at such a boundary (tools/android_package.py stores packs so):
 * no copy, and the system drops and rereads the pages as it needs. Others are copied. */
typedef struct SuAppAsset {
    const uint8_t *bytes;
    size_t len;
    uint32_t mapped;    /* 1: used in place, 0: a copy */
    uint32_t reserved0;
    void *opaque[2];
} SuAppAsset;
/* SU_E_IO: there is no such file; SU_E_RESOURCE_LIMIT: no memory. */
uint32_t su_app_asset_open(SuApp *app, const char *path, SuAppAsset *out);
void su_app_asset_close(SuAppAsset *asset);

/* ---- log ---- */
#define SU_APP_LOG_DEBUG 0u
#define SU_APP_LOG_INFO 1u
#define SU_APP_LOG_WARN 2u
#define SU_APP_LOG_ERROR 3u
/* One line: logcat on Android, stderr elsewhere. printf format; longer lines are cut at 1023 bytes. */
#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 3, 4)))
#endif
void su_app_log(const SuApp *app, uint32_t level, const char *format, ...);

/* ---- the device ---- */
#define SU_APP_NETWORK_UNKNOWN 0u /* desktops; Android without android.permission.ACCESS_NETWORK_STATE */
#define SU_APP_NETWORK_NONE 1u
#define SU_APP_NETWORK_FREE 2u
#define SU_APP_NETWORK_METERED 3u /* mobile data: ask before a large download */

typedef struct SuAppDevice {
    char model[64];            /* "Google Pixel 9"; "" when unknown */
    char os[32];               /* "Android 16 (API 36)" */
    char locale[36];           /* the user's language as a BCP 47 tag: "de-CH"; "" when unknown */
    uint32_t cpu_count;
    uint64_t memory_total;     /* bytes; 0 when unknown */
    uint64_t memory_available; /* without harming other apps */
    uint32_t low_memory;       /* 1: the maker marks the device as weak in memory (Android) */
    int32_t battery_percent;   /* -1: no battery, or unknown */
    uint32_t charging;
    uint32_t power_save;       /* 1: the user asked the device to save power: draw fewer frames */
    uint32_t thermal;          /* 0 cool, 1 light, 2 moderate: do less from here, 3 severe, 4 critical, 5 emergency, 6
                                  shutdown; 0 when unknown */
    float thermal_headroom;    /* how near the device is to thermal state 3, which is 1.0; -1 when unknown (it is until a
                                  few seconds after the first question, and before Android 11) */
    uint32_t network;          /* SU_APP_NETWORK_* */
    uint32_t reserved0;
} SuAppDevice;
/* Asks the system, which can take a millisecond: every ten seconds is enough, every frame is too much. */
uint32_t su_app_device(SuApp *app, SuAppDevice *out);

/* Shows a page in the browser (privacy policy, support). Only https:// and mailto:, printable ASCII, up to 2000 bytes.
 * SU_E_UNSUPPORTED_METHOD: nothing on the system opens it. On Android the app goes to the background. */
uint32_t su_app_open_url(SuApp *app, const char *url);

/* ---- frame pacing ----
 * For hosts that want fewer frames than the display shows: sleeps until the next frame is due. Zero it to start. A frame
 * that comes more than one frame too late starts a new rhythm instead of being followed by a burst. fps 0: returns at
 * once. Returns the monotonic time in nanoseconds. */
typedef struct SuAppPacer {
    uint64_t next_ns;
} SuAppPacer;
uint64_t su_app_pace(SuAppPacer *pacer, double fps);

#ifdef __cplusplus
}
#endif

#endif
