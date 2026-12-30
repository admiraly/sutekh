/* sutekh/app.h: app services on Android (through JNI and the NDK), Windows and Linux. */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#if !defined(_WIN32) && !defined(__ANDROID__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#include "sutekh/app.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform/su_platform.h"
#include "su_file.h"

#if defined(__ANDROID__)
#include <android/asset_manager.h>
#include <android/asset_manager_jni.h>
#include <android/log.h>
#include <pthread.h>
#include <sys/system_properties.h>
#include <time.h>
#include <unistd.h>

#include "su_jni.h"
#elif defined(_WIN32)
#include <windows.h>

#include <shellapi.h>
#else
#include <dlfcn.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>
#endif

#define DIR_CAP 1024u
#define NAME_MAX_LEN 64u
#define PATH_MAX_LEN 256u

struct SuApp {
    char name[NAME_MAX_LEN + 1u];
    char data_dir[DIR_CAP];
    char cache_dir[DIR_CAP];
    char asset_dir[DIR_CAP]; /* desktops */
#if defined(__ANDROID__)
    AAssetManager *assets;
    jobject assets_ref;      /* keeps the manager alive */
#endif
};

/* ---------- names and paths ---------- */

static int name_char(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
}

/* A name of the description: may have inner spaces. */
static int title_ok(const char *s) {
    size_t i, n = s != NULL ? strlen(s) : 0u;
    if (n == 0u || n > NAME_MAX_LEN || s[0] == '.' || s[0] == ' ' || s[n - 1u] == '.' || s[n - 1u] == ' ') {
        return 0;
    }
    for (i = 0; i < n; i++) {
        if (!name_char(s[i]) && s[i] != ' ') {
            return 0;
        }
    }
    return 1;
}

static int file_name_ok(const char *s) {
    return title_ok(s) && strchr(s, ' ') == NULL;
}

static int asset_path_ok(const char *s) {
    size_t i, start = 0, n = s != NULL ? strlen(s) : 0u;
    if (n == 0u || n > PATH_MAX_LEN) {
        return 0;
    }
    for (i = 0; i <= n; i++) {
        if (i == n || s[i] == '/') {
            const size_t len = i - start;
            if (len == 0u || (len == 1u && s[start] == '.') || (len == 2u && s[start] == '.' && s[start + 1u] == '.')) {
                return 0;
            }
            start = i + 1u;
        } else if ((unsigned char)s[i] < 0x20u || s[i] == '\\' || s[i] == ':') {
            return 0;
        }
    }
    return 1;
}

static void say(char message[256], const char *text, const char *what) {
    if (message != NULL) {
        snprintf(message, 256, "%s%s%.180s", text, what[0] != '\0' ? ": " : "", what);
    }
}

/* Copies a directory with '/' separators and one at the end. 0 when it does not fit. */
static int set_dir(char out[DIR_CAP], const char *dir) {
    size_t i, n = strlen(dir);
    if (n == 0u || n + 2u > DIR_CAP) {
        return 0;
    }
    memcpy(out, dir, n + 1u);
#if defined(_WIN32)
    for (i = 0; i < n; i++) {
        if (out[i] == '\\') {
            out[i] = '/';
        }
    }
#else
    (void)i;
#endif
    if (out[n - 1u] != '/') {
        out[n] = '/';
        out[n + 1u] = '\0';
    }
    return 1;
}

/* a then b then c; 0 when it does not fit. */
static int join(char *out, size_t cap, const char *a, const char *b, const char *c) {
    const int n = snprintf(out, cap, "%s%s%s", a, b, c);
    return n > 0 && (size_t)n < cap;
}

/* ---------- logging ---------- */

#if defined(__ANDROID__)
static char g_log_tag[NAME_MAX_LEN + 1u]; /* written before the thread starts */

/* Lines of stdout and stderr to the system log; runs as long as the process. */
static void *stdio_to_log(void *arg) {
    const int fd = (int)(intptr_t)arg;
    char line[1024];
    size_t n = 0;
    for (;;) {
        ssize_t got = read(fd, line + n, sizeof line - 1u - n);
        size_t from = 0, i;
        if (got <= 0) {
            break;
        }
        n += (size_t)got;
        for (i = 0; i < n; i++) {
            if (line[i] == '\n') {
                line[i] = '\0';
                (void)__android_log_write(ANDROID_LOG_INFO, g_log_tag, line + from);
                from = i + 1u;
            }
        }
        if (from == 0u && n == sizeof line - 1u) {
            line[n] = '\0';
            (void)__android_log_write(ANDROID_LOG_INFO, g_log_tag, line);
            from = n;
        }
        memmove(line, line + from, n - from);
        n -= from;
    }
    return NULL;
}

static void redirect_stdio(const char *tag) {
    static int done; /* once per process: SDL_main can run again in the same one */
    int p[2];
    pthread_t t;
    if (done) {
        return;
    }
    snprintf(g_log_tag, sizeof g_log_tag, "%s", tag);
    if (pipe(p) != 0) {
        return;
    }
    if (pthread_create(&t, NULL, stdio_to_log, (void *)(intptr_t)p[0]) != 0) {
        (void)close(p[0]);
        (void)close(p[1]);
        return;
    }
    (void)pthread_detach(t);
    (void)dup2(p[1], STDOUT_FILENO);
    (void)dup2(p[1], STDERR_FILENO);
    (void)close(p[1]);
    (void)setvbuf(stdout, NULL, _IOLBF, 1024);
    done = 1;
}
#endif

void su_app_log(const SuApp *app, uint32_t level, const char *format, ...) {
    char line[1024];
    va_list ap;
    if (format == NULL) {
        return;
    }
    va_start(ap, format);
    (void)vsnprintf(line, sizeof line, format, ap);
    va_end(ap);
#if defined(__ANDROID__)
    (void)__android_log_write(level == SU_APP_LOG_DEBUG  ? ANDROID_LOG_DEBUG
                              : level == SU_APP_LOG_INFO ? ANDROID_LOG_INFO
                              : level == SU_APP_LOG_WARN ? ANDROID_LOG_WARN
                                                         : ANDROID_LOG_ERROR,
                              app != NULL ? app->name : "sutekh", line);
#else
    {
        static const char *const names[4] = {"debug", "info", "warning", "error"};
        fprintf(stderr, "%s: %s: %s\n", app != NULL ? app->name : "sutekh", names[level < 3u ? level : 3u], line);
    }
#endif
}

/* ---------- create ---------- */

#if defined(__ANDROID__)
static int find_places(SuApp *app, const SuAppDesc *desc, char message[256]) {
    SuJni j;
    char files[DIR_CAP - 2u], cache[DIR_CAP - 2u];
    jobject manager;
    (void)desc;
    if (!su_jni_begin(&j)) {
        say(message, "su_app needs an app that runs SDL's activity", "");
        return 0;
    }
    su_jni_text(&j, su_jni_object(&j, su_jni_object(&j, j.activity, "getFilesDir", "()Ljava/io/File;"), "getAbsolutePath",
                                  "()Ljava/lang/String;"), files, sizeof files);
    su_jni_text(&j, su_jni_object(&j, su_jni_object(&j, j.activity, "getCacheDir", "()Ljava/io/File;"), "getAbsolutePath",
                                  "()Ljava/lang/String;"), cache, sizeof cache);
    manager = su_jni_object(&j, j.activity, "getAssets", "()Landroid/content/res/AssetManager;");
    if (!su_jni_failed(&j)) {
        app->assets_ref = (*j.env)->NewGlobalRef(j.env, manager);
        app->assets = app->assets_ref != NULL ? AAssetManager_fromJava(j.env, app->assets_ref) : NULL;
    }
    su_jni_end(&j);
    if (app->assets == NULL || !set_dir(app->data_dir, files) || !set_dir(app->cache_dir, cache)) {
        say(message, "the app's directories could not be found", j.error);
        return 0;
    }
    return 1;
}
#else
static int find_places(SuApp *app, const SuAppDesc *desc, char message[256]) {
    char base[DIR_CAP];
    base[0] = '\0';
    if (desc->data_dir != NULL) {
        if (!set_dir(app->data_dir, desc->data_dir)) {
            say(message, "data_dir is empty or too long", "");
            return 0;
        }
    } else {
#if defined(_WIN32)
        wchar_t w[DIR_CAP];
        const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", w, DIR_CAP);
        if (n == 0u || n >= DIR_CAP ||
            WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, w, -1, base, (int)sizeof base, NULL, NULL) <= 0) {
            say(message, "LOCALAPPDATA is not set", "");
            return 0;
        }
#else
        const char *data = getenv("XDG_DATA_HOME"), *home = getenv("HOME");
        if (data != NULL && data[0] == '/') {
            (void)join(base, sizeof base, data, "", "");
        } else if (home != NULL && home[0] == '/') {
            (void)join(base, sizeof base, home, "/.local/share", "");
        } else {
            say(message, "neither XDG_DATA_HOME nor HOME is set", "");
            return 0;
        }
#endif
        {
            char full[DIR_CAP + 2u * NAME_MAX_LEN + 4u];
            if (!join(full, sizeof full, base, "/", desc->organisation) || strlen(full) + strlen(desc->name) + 2u > sizeof full) {
                say(message, "the path of the private storage is too long", "");
                return 0;
            }
            strcat(full, "/");
            strcat(full, desc->name);
            if (!set_dir(app->data_dir, full)) {
                say(message, "the path of the private storage is too long", "");
                return 0;
            }
        }
    }
    if (!join(app->cache_dir, sizeof app->cache_dir, app->data_dir, "cache/", "")) {
        say(message, "the path of the private storage is too long", "");
        return 0;
    }
    if (desc->asset_dir != NULL) {
        if (!set_dir(app->asset_dir, desc->asset_dir)) {
            say(message, "asset_dir is empty or too long", "");
            return 0;
        }
    } else {
        char *slash;
        if (su_platform_self_exe(base, sizeof base) != 0 || (slash = strrchr(base, '/')) == NULL) {
            say(message, "the executable's directory could not be found", "");
            return 0;
        }
        slash[1] = '\0';
        if (!join(app->asset_dir, sizeof app->asset_dir, base, "assets/", "")) {
            say(message, "the executable's path is too long", "");
            return 0;
        }
    }
    return 1;
}
#endif

uint32_t su_app_create(const SuAppDesc *desc, SuApp **out, char message[256]) {
    SuApp *app;
    if (message != NULL) {
        message[0] = '\0';
    }
    if (out == NULL) {
        return SU_E_INVALID_ARGUMENT;
    }
    *out = NULL;
    if (desc == NULL || desc->struct_size < sizeof *desc || (desc->flags & ~SU_APP_LOG_STDIO) != 0u ||
        !title_ok(desc->organisation) || !title_ok(desc->name)) {
        say(message, "invalid description (see SuAppDesc: names of 1..64 letters, digits, spaces and ._-)", "");
        return SU_E_INVALID_ARGUMENT;
    }
    app = calloc(1, sizeof *app);
    if (app == NULL) {
        return SU_E_RESOURCE_LIMIT;
    }
    memcpy(app->name, desc->name, strlen(desc->name) + 1u);
#if defined(__ANDROID__)
    if ((desc->flags & SU_APP_LOG_STDIO) != 0u) {
        redirect_stdio(app->name);
    }
#endif
    if (!find_places(app, desc, message)) {
        su_app_destroy(app);
        return SU_E_UNSUPPORTED_METHOD;
    }
    if (su_dir_make(app->data_dir) != 0 || su_dir_make(app->cache_dir) != 0) {
        say(message, "the private storage could not be created", app->data_dir);
        su_app_destroy(app);
        return SU_E_IO;
    }
    *out = app;
    return SU_OK;
}

void su_app_destroy(SuApp *app) {
    if (app == NULL) {
        return;
    }
#if defined(__ANDROID__)
    if (app->assets_ref != NULL) {
        SuJni j;
        if (su_jni_begin(&j)) {
            (*j.env)->DeleteGlobalRef(j.env, app->assets_ref);
            su_jni_end(&j);
        }
    }
#endif
    free(app);
}

const char *su_app_data_dir(const SuApp *app) {
    return app != NULL ? app->data_dir : "";
}

const char *su_app_cache_dir(const SuApp *app) {
    return app != NULL ? app->cache_dir : "";
}

/* ---------- private files ---------- */

#define FILE_CAP (DIR_CAP + NAME_MAX_LEN + 8u)

uint32_t su_app_save(SuApp *app, const char *name, const void *bytes, size_t len) {
    char path[FILE_CAP], fresh[FILE_CAP];
    FILE *f;
    if (app == NULL || !file_name_ok(name) || (bytes == NULL && len != 0u)) {
        return SU_E_INVALID_ARGUMENT;
    }
    /* '~' is in no valid name, so this never meets another saved file */
    if (!join(path, sizeof path, app->data_dir, name, "") || !join(fresh, sizeof fresh, app->data_dir, name, "~new")) {
        return SU_E_IO;
    }
    f = su_file_open(fresh, "wb");
    if (f == NULL) {
        return SU_E_IO;
    }
    if (len != 0u && fwrite(bytes, 1, len, f) != len) {
        (void)fclose(f);
        (void)su_file_remove(fresh);
        return SU_E_IO;
    }
    if (su_file_commit(f) != 0 || su_file_replace(fresh, path) != 0) {
        (void)su_file_remove(fresh);
        return SU_E_IO;
    }
    return SU_OK;
}

uint32_t su_app_load(SuApp *app, const char *name, size_t max_len, void **bytes, size_t *len) {
    char path[FILE_CAP];
    uint64_t size = 0;
    uint8_t *p;
    FILE *f;
    if (bytes != NULL) {
        *bytes = NULL;
    }
    if (len != NULL) {
        *len = 0u;
    }
    if (app == NULL || !file_name_ok(name) || bytes == NULL || len == NULL || max_len == SIZE_MAX) {
        return SU_E_INVALID_ARGUMENT;
    }
    if (!join(path, sizeof path, app->data_dir, name, "") || su_file_size(path, &size) != 0) {
        return SU_E_IO;
    }
    if (size > max_len) {
        return SU_E_RESOURCE_LIMIT;
    }
    p = malloc((size_t)size + 1u);
    if (p == NULL) {
        return SU_E_RESOURCE_LIMIT;
    }
    f = su_file_open(path, "rb");
    if (f == NULL || fread(p, 1, (size_t)size, f) != (size_t)size) {
        if (f != NULL) {
            (void)fclose(f);
        }
        free(p);
        return SU_E_IO;
    }
    (void)fclose(f);
    p[size] = 0u;
    *bytes = p;
    *len = (size_t)size;
    return SU_OK;
}

void su_app_free(void *bytes) {
    free(bytes);
}

int su_app_saved(SuApp *app, const char *name) {
    char path[FILE_CAP];
    uint64_t size;
    return app != NULL && file_name_ok(name) && join(path, sizeof path, app->data_dir, name, "") &&
           su_file_size(path, &size) == 0;
}

uint32_t su_app_remove(SuApp *app, const char *name) {
    char path[FILE_CAP];
    if (app == NULL || !file_name_ok(name)) {
        return SU_E_INVALID_ARGUMENT;
    }
    return join(path, sizeof path, app->data_dir, name, "") && su_file_remove(path) == 0 ? SU_OK : SU_E_IO;
}

/* ---------- packaged files ---------- */

static uint8_t *alloc16(size_t len) {
#if defined(_WIN32)
    return _aligned_malloc(len != 0u ? len : 1u, 16);
#else
    void *p = NULL;
    return posix_memalign(&p, 16, len != 0u ? len : 1u) == 0 ? p : NULL;
#endif
}

static void free16(void *p) {
#if defined(_WIN32)
    _aligned_free(p);
#else
    free(p);
#endif
}

uint32_t su_app_asset_open(SuApp *app, const char *path, SuAppAsset *out) {
    if (out != NULL) {
        memset(out, 0, sizeof *out);
    }
    if (app == NULL || out == NULL || !asset_path_ok(path)) {
        return SU_E_INVALID_ARGUMENT;
    }
#if defined(__ANDROID__)
    {
        AAsset *a = AAssetManager_open(app->assets, path, AASSET_MODE_BUFFER);
        const void *b;
        uint8_t *copy;
        size_t len;
        if (a == NULL) {
            return SU_E_IO;
        }
        len = (size_t)AAsset_getLength64(a);
        b = AAsset_getBuffer(a);
        if (b == NULL) {
            AAsset_close(a);
            return len == 0u ? SU_E_IO : SU_E_RESOURCE_LIMIT;
        }
        if (((uintptr_t)b & 15u) == 0u) {
            out->bytes = b;
            out->mapped = AAsset_isAllocated(a) ? 0u : 1u;
            out->opaque[0] = a;
        } else {
            copy = alloc16(len);
            if (copy == NULL) {
                AAsset_close(a);
                return SU_E_RESOURCE_LIMIT;
            }
            memcpy(copy, b, len);
            AAsset_close(a);
            out->bytes = copy;
            out->opaque[1] = copy;
        }
        out->len = len;
        return SU_OK;
    }
#else
    {
        char full[DIR_CAP + PATH_MAX_LEN + 1u];
        uint64_t size = 0;
        uint8_t *copy;
        FILE *f;
        if (!join(full, sizeof full, app->asset_dir, path, "") || su_file_size(full, &size) != 0) {
            return SU_E_IO;
        }
        copy = size < SIZE_MAX ? alloc16((size_t)size) : NULL;
        if (copy == NULL) {
            return SU_E_RESOURCE_LIMIT;
        }
        f = su_file_open(full, "rb");
        if (f == NULL || fread(copy, 1, (size_t)size, f) != (size_t)size) {
            if (f != NULL) {
                (void)fclose(f);
            }
            free16(copy);
            return SU_E_IO;
        }
        (void)fclose(f);
        out->bytes = copy;
        out->opaque[1] = copy;
        out->len = (size_t)size;
        return SU_OK;
    }
#endif
}

void su_app_asset_close(SuAppAsset *asset) {
    if (asset == NULL) {
        return;
    }
#if defined(__ANDROID__)
    if (asset->opaque[0] != NULL) {
        AAsset_close(asset->opaque[0]);
    }
#endif
    if (asset->opaque[1] != NULL) {
        free16(asset->opaque[1]);
    }
    memset(asset, 0, sizeof *asset);
}

/* ---------- the device ---------- */

#if !defined(_WIN32)
/* MemTotal and MemAvailable, in bytes. */
static void read_meminfo(SuAppDevice *out) {
    char line[128];
    FILE *f = fopen("/proc/meminfo", "re");
    if (f == NULL) {
        return;
    }
    while (fgets(line, sizeof line, f) != NULL) {
        unsigned long long kib;
        if (sscanf(line, "MemTotal: %llu", &kib) == 1) {
            out->memory_total = (uint64_t)kib * 1024u;
        } else if (sscanf(line, "MemAvailable: %llu", &kib) == 1) {
            out->memory_available = (uint64_t)kib * 1024u;
        }
    }
    (void)fclose(f);
}
#endif

#if defined(__ANDROID__)
static jobject service(SuJni *j, const char *name) {
    return su_jni_object(j, j->activity, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;", su_jni_string(j, name));
}

static void ask_system(SuAppDevice *out) {
    char brand[PROP_VALUE_MAX] = "", model[PROP_VALUE_MAX] = "", release[PROP_VALUE_MAX] = "";
    const int api = android_get_device_api_level();
    SuJni j;
    (void)__system_property_get("ro.product.manufacturer", brand);
    (void)__system_property_get("ro.product.model", model);
    (void)__system_property_get("ro.build.version.release", release);
    snprintf(out->model, sizeof out->model, "%.24s%s%.36s", brand, brand[0] != '\0' ? " " : "", model);
    snprintf(out->os, sizeof out->os, "Android %.8s (API %d)", release, api);
    read_meminfo(out);
    if (!su_jni_begin(&j)) {
        return;
    }
    /* each block stands alone: one refused question does not take the others away */
    {
        jobject res = su_jni_object(&j, j.activity, "getResources", "()Landroid/content/res/Resources;");
        jobject conf = su_jni_object(&j, res, "getConfiguration", "()Landroid/content/res/Configuration;");
        jobject list = su_jni_object(&j, conf, "getLocales", "()Landroid/os/LocaleList;");
        jobject first = su_jni_object(&j, list, "get", "(I)Ljava/util/Locale;", (jint)0);
        su_jni_text(&j, su_jni_object(&j, first, "toLanguageTag", "()Ljava/lang/String;"), out->locale, sizeof out->locale);
        (void)su_jni_failed(&j);
    }
    {
        jobject m = service(&j, "activity");
        out->low_memory = su_jni_bool(&j, m, "isLowRamDevice", "()Z") ? 1u : 0u;
        (void)su_jni_failed(&j);
    }
    {
        jobject m = service(&j, "batterymanager");
        const jint percent = su_jni_int(&j, m, "getIntProperty", "(I)I", (jint)4 /* BATTERY_PROPERTY_CAPACITY */);
        out->charging = su_jni_bool(&j, m, "isCharging", "()Z") ? 1u : 0u;
        out->battery_percent = !su_jni_failed(&j) && percent >= 0 && percent <= 100 ? percent : -1;
    }
    {
        jobject m = service(&j, "power");
        jint state;
        out->power_save = su_jni_bool(&j, m, "isPowerSaveMode", "()Z") ? 1u : 0u;
        state = su_jni_int(&j, m, "getCurrentThermalStatus", "()I");
        out->thermal = state > 0 ? (uint32_t)state : 0u;
        if (!su_jni_failed(&j) && api >= 30) {
            const float room = su_jni_float(&j, m, "getThermalHeadroom", "(I)F", (jint)0);
            if (!su_jni_failed(&j) && isfinite(room) && room >= 0.0f) {
                out->thermal_headroom = room;
            }
        }
    }
    {
        jobject m = service(&j, "connectivity");
        jobject net = su_jni_object(&j, m, "getActiveNetwork", "()Landroid/net/Network;");
        const jboolean metered = su_jni_bool(&j, m, "isActiveNetworkMetered", "()Z");
        out->network = su_jni_failed(&j) ? SU_APP_NETWORK_UNKNOWN
                       : net == NULL     ? SU_APP_NETWORK_NONE
                       : metered         ? SU_APP_NETWORK_METERED
                                         : SU_APP_NETWORK_FREE;
    }
    su_jni_end(&j);
}
#elif defined(_WIN32)
static void ask_system(SuAppDevice *out) {
    MEMORYSTATUSEX m;
    SYSTEM_POWER_STATUS p;
    wchar_t w[LOCALE_NAME_MAX_LENGTH];
    snprintf(out->os, sizeof out->os, "Windows");
    m.dwLength = sizeof m;
    if (GlobalMemoryStatusEx(&m)) {
        out->memory_total = m.ullTotalPhys;
        out->memory_available = m.ullAvailPhys;
    }
    if (GetSystemPowerStatus(&p)) {
        out->battery_percent = (p.BatteryFlag & 128u) == 0u && p.BatteryLifePercent <= 100u ? (int32_t)p.BatteryLifePercent : -1;
        out->charging = p.ACLineStatus == 1u && out->battery_percent >= 0 ? 1u : 0u;
        out->power_save = p.SystemStatusFlag == 1u ? 1u : 0u;
    }
    if (GetUserDefaultLocaleName(w, LOCALE_NAME_MAX_LENGTH) > 0) {
        char s[4 * LOCALE_NAME_MAX_LENGTH];
        if (WideCharToMultiByte(CP_UTF8, 0, w, -1, s, (int)sizeof s, NULL, NULL) > 0 && strlen(s) < sizeof out->locale) {
            memcpy(out->locale, s, strlen(s) + 1u);
        }
    }
}
#else
static void ask_system(SuAppDevice *out) {
    struct utsname u;
    const char *lang = getenv("LC_ALL");
    FILE *f;
    size_t i;
    if (uname(&u) == 0) {
        snprintf(out->os, sizeof out->os, "%.15s %.15s", u.sysname, u.release);
    }
    read_meminfo(out);
    if (lang == NULL || lang[0] == '\0') {
        lang = getenv("LANG");
    }
    if (lang != NULL && strcmp(lang, "C") != 0 && strncmp(lang, "C.", 2) != 0 && strcmp(lang, "POSIX") != 0) {
        for (i = 0; lang[i] != '\0' && lang[i] != '.' && lang[i] != '@' && i + 1u < sizeof out->locale; i++) {
            out->locale[i] = lang[i] == '_' ? '-' : lang[i];
        }
        out->locale[i] = '\0';
    }
    f = fopen("/sys/class/power_supply/BAT0/capacity", "re");
    if (f != NULL) {
        int percent;
        if (fscanf(f, "%d", &percent) == 1 && percent >= 0 && percent <= 100) {
            out->battery_percent = percent;
        }
        (void)fclose(f);
    }
    f = fopen("/sys/class/power_supply/BAT0/status", "re");
    if (f != NULL) {
        char s[32] = "";
        out->charging = fgets(s, sizeof s, f) != NULL && strncmp(s, "Discharging", 11) != 0 ? 1u : 0u;
        (void)fclose(f);
    }
}
#endif

uint32_t su_app_device(SuApp *app, SuAppDevice *out) {
    if (app == NULL || out == NULL) {
        return SU_E_INVALID_ARGUMENT;
    }
    memset(out, 0, sizeof *out);
    out->battery_percent = -1;
    out->thermal_headroom = -1.0f;
    out->cpu_count = su_platform_cpu_count();
    ask_system(out);
    return SU_OK;
}

/* ---------- web pages ---------- */

uint32_t su_app_open_url(SuApp *app, const char *url) {
    size_t i;
    if (app == NULL || url == NULL || (strncmp(url, "https://", 8) != 0 && strncmp(url, "mailto:", 7) != 0)) {
        return SU_E_INVALID_ARGUMENT;
    }
    for (i = 0; url[i] != '\0'; i++) {
        if (url[i] <= 0x20 || url[i] > 0x7e || url[i] == '"' || url[i] == '\\' || i >= 2000u) {
            return SU_E_INVALID_ARGUMENT;
        }
    }
#if defined(_WIN32)
    {
        wchar_t w[2001];
        if (MultiByteToWideChar(CP_UTF8, 0, url, -1, w, 2001) <= 0) {
            return SU_E_INVALID_ARGUMENT;
        }
        return (INT_PTR)ShellExecuteW(NULL, L"open", w, NULL, NULL, SW_SHOWNORMAL) > 32 ? SU_OK : SU_E_UNSUPPORTED_METHOD;
    }
#else
    {
        _Bool (*open_url)(const char *) = NULL;
#if defined(__ANDROID__)
        *(void **)&open_url = su_jni_sdl("SDL_OpenURL");
#else
        void *lib = dlopen("libSDL3.so.0", RTLD_NOW | RTLD_LOCAL);
        if (lib != NULL) {
            *(void **)&open_url = dlsym(lib, "SDL_OpenURL");
        }
#endif
        return open_url != NULL && open_url(url) ? SU_OK : SU_E_UNSUPPORTED_METHOD;
    }
#endif
}

/* ---------- frame pacing ---------- */

static void sleep_until(uint64_t when_ns, uint64_t now_ns) {
#if defined(_WIN32)
    /* a high-resolution timer (Windows 10 1803); without one, Sleep rounds up to its coarser tick */
    HANDLE t = CreateWaitableTimerExW(NULL, NULL, 0x2u /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
    LARGE_INTEGER due;
    due.QuadPart = -(LONGLONG)((when_ns - now_ns) / 100u);
    if (t != NULL && due.QuadPart != 0 && SetWaitableTimer(t, &due, 0, NULL, NULL, FALSE)) {
        (void)WaitForSingleObject(t, INFINITE);
    } else if (t == NULL) {
        Sleep((DWORD)((when_ns - now_ns + 999999u) / 1000000u));
    }
    if (t != NULL) {
        CloseHandle(t);
    }
#else
    struct timespec ts;
    (void)now_ns;
    ts.tv_sec = (time_t)(when_ns / UINT64_C(1000000000));
    ts.tv_nsec = (long)(when_ns % UINT64_C(1000000000));
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) != 0) {
        /* interrupted by a signal: the end time stays */
    }
#endif
}

uint64_t su_app_pace(SuAppPacer *pacer, double fps) {
    uint64_t now = 0, step;
    (void)su_platform_monotonic_ns(&now);
    if (pacer == NULL || !(fps >= 1.0 && fps <= 1000.0)) {
        if (pacer != NULL) {
            pacer->next_ns = 0u;
        }
        return now;
    }
    step = (uint64_t)(1e9 / fps);
    if (pacer->next_ns == 0u || now > pacer->next_ns + step || pacer->next_ns > now + 2u * step) {
        pacer->next_ns = now + step; /* the start, a stall, or a rate that just went up */
        return now;
    }
    if (pacer->next_ns > now) {
        sleep_until(pacer->next_ns, now);
        (void)su_platform_monotonic_ns(&now);
    }
    pacer->next_ns += step;
    return now;
}
