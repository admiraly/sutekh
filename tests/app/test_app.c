/* sutekh/app.h on desktops: names and paths that must be refused, private files (replacing, limits, what a crash in the
 * middle of a save leaves), packaged files at 16-byte boundaries, device facts, frame pacing.
 *
 * Usage: test_app */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app/su_file.h"
#include "platform/su_platform.h"
#include "sutekh/app.h"

static long g_checks = 0;
static long g_fail = 0;

#define CHECK(cond)                                                                  \
    do {                                                                             \
        g_checks++;                                                                  \
        if (!(cond)) {                                                               \
            g_fail++;                                                                \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                            \
    } while (0)

static void put(const char *dir, const char *name, const void *bytes, size_t len) {
    char path[1100];
    FILE *f;
    snprintf(path, sizeof path, "%s%s", dir, name);
    f = su_file_open(path, "wb");
    CHECK(f != NULL);
    if (f != NULL) {
        CHECK(fwrite(bytes, 1, len, f) == len);
        CHECK(su_file_commit(f) == 0);
    }
}

static void test_create(const char *root) {
    char message[256], long_dir[1200];
    SuAppDesc d = {0};
    SuApp *app = NULL;
    static const char *const bad[] = {"", ".", "..", ".hidden", "a/b", "a\\b", "ends.", " x", "x ", "caf\xc3\xa9", "a:b"};
    size_t i;
    d.struct_size = sizeof d;
    d.organisation = "Example Studio";
    d.name = "Test-Game 1.0";
    d.data_dir = root;
    CHECK(su_app_create(&d, NULL, message) == SU_E_INVALID_ARGUMENT);
    CHECK(su_app_create(NULL, &app, message) == SU_E_INVALID_ARGUMENT && app == NULL && message[0] != '\0');
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        d.name = bad[i];
        CHECK(su_app_create(&d, &app, NULL) == SU_E_INVALID_ARGUMENT && app == NULL);
    }
    d.name = "Test-Game 1.0";
    d.flags = 0x80u;
    CHECK(su_app_create(&d, &app, message) == SU_E_INVALID_ARGUMENT);
    d.flags = SU_APP_LOG_STDIO;
    d.struct_size = 8;
    CHECK(su_app_create(&d, &app, message) == SU_E_INVALID_ARGUMENT);
    d.struct_size = sizeof d;
    memset(long_dir, 'x', sizeof long_dir - 1u);
    long_dir[sizeof long_dir - 1u] = '\0';
    d.data_dir = long_dir;
    CHECK(su_app_create(&d, &app, message) != SU_OK && app == NULL && message[0] != '\0');
    CHECK(su_app_data_dir(NULL)[0] == '\0');
    su_app_destroy(NULL);
}

static void test_files(SuApp *app) {
    static const char *const bad[] = {"", ".x", "../x", "a/b", "a\\b", "a b", "x~new", "C:x", "x."};
    char big[70000];
    void *p = NULL;
    size_t i, len = 99;
    CHECK(!su_app_saved(app, "save1.dat"));
    CHECK(su_app_load(app, "save1.dat", 100, &p, &len) == SU_E_IO && p == NULL && len == 0u);
    CHECK(su_app_remove(app, "save1.dat") == SU_OK);
    CHECK(su_app_save(app, "save1.dat", "gold 12", 7) == SU_OK && su_app_saved(app, "save1.dat"));
    CHECK(su_app_load(app, "save1.dat", 7, &p, &len) == SU_OK && len == 7u && strcmp(p, "gold 12") == 0);
    su_app_free(p);
    CHECK(su_app_load(app, "save1.dat", 6, &p, &len) == SU_E_RESOURCE_LIMIT && p == NULL);
    /* replaced by something longer, then shorter, then empty */
    for (i = 0; i < sizeof big; i++) {
        big[i] = (char)(i * 31u);
    }
    CHECK(su_app_save(app, "save1.dat", big, sizeof big) == SU_OK);
    CHECK(su_app_load(app, "save1.dat", sizeof big, &p, &len) == SU_OK && len == sizeof big && memcmp(p, big, len) == 0);
    su_app_free(p);
    CHECK(su_app_save(app, "save1.dat", "x", 1) == SU_OK);
    CHECK(su_app_load(app, "save1.dat", 100, &p, &len) == SU_OK && len == 1u && ((char *)p)[0] == 'x');
    su_app_free(p);
    CHECK(su_app_save(app, "save1.dat", NULL, 0) == SU_OK);
    CHECK(su_app_load(app, "save1.dat", 100, &p, &len) == SU_OK && len == 0u && p != NULL && ((char *)p)[0] == '\0');
    su_app_free(p);
    /* the app ended while it wrote the new file: the old one stays, and the next save works */
    CHECK(su_app_save(app, "save1.dat", "whole", 5) == SU_OK);
    put(su_app_data_dir(app), "save1.dat~new", "ha", 2);
    CHECK(su_app_load(app, "save1.dat", 100, &p, &len) == SU_OK && len == 5u && strcmp(p, "whole") == 0);
    su_app_free(p);
    CHECK(su_app_save(app, "save1.dat", "again", 5) == SU_OK);
    CHECK(su_app_load(app, "save1.dat", 100, &p, &len) == SU_OK && strcmp(p, "again") == 0);
    su_app_free(p);
    CHECK(su_app_remove(app, "save1.dat") == SU_OK && !su_app_saved(app, "save1.dat"));
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK(su_app_save(app, bad[i], "x", 1) == SU_E_INVALID_ARGUMENT);
        CHECK(su_app_load(app, bad[i], 1, &p, &len) == SU_E_INVALID_ARGUMENT);
        CHECK(su_app_remove(app, bad[i]) == SU_E_INVALID_ARGUMENT);
        CHECK(!su_app_saved(app, bad[i]));
    }
    CHECK(su_app_save(app, "x", NULL, 1) == SU_E_INVALID_ARGUMENT);
}

static void test_assets(SuApp *app, const char *assets) {
    static const char *const bad[] = {"", "/x", "x/", "a//b", "../secret", "a/../b", "./a", "a\\b", "C:/x"};
    uint8_t data[1000];
    SuAppAsset a;
    size_t i;
    char dir[1100];
    for (i = 0; i < sizeof data; i++) {
        data[i] = (uint8_t)(i * 7u);
    }
    snprintf(dir, sizeof dir, "%spacks", assets);
    CHECK(su_dir_make(dir) == 0);
    put(assets, "packs/town.bin", data, sizeof data);
    put(assets, "empty", data, 0);
    CHECK(su_app_asset_open(app, "packs/town.bin", &a) == SU_OK);
    CHECK(a.len == sizeof data && a.bytes != NULL && ((uintptr_t)a.bytes & 15u) == 0u && memcmp(a.bytes, data, a.len) == 0);
    su_app_asset_close(&a);
    CHECK(a.bytes == NULL && a.len == 0u);
    su_app_asset_close(&a);
    CHECK(su_app_asset_open(app, "empty", &a) == SU_OK && a.len == 0u);
    su_app_asset_close(&a);
    CHECK(su_app_asset_open(app, "packs/none", &a) == SU_E_IO && a.bytes == NULL);
    CHECK(su_app_asset_open(app, "packs", &a) == SU_E_IO); /* a directory */
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK(su_app_asset_open(app, bad[i], &a) == SU_E_INVALID_ARGUMENT);
    }
}

static void test_device(SuApp *app) {
    SuAppDevice d;
    CHECK(su_app_device(app, NULL) == SU_E_INVALID_ARGUMENT);
    CHECK(su_app_device(app, &d) == SU_OK);
    printf("device: os \"%s\", locale \"%s\", %u CPUs, %llu MiB (%llu free), battery %d%s\n", d.os, d.locale, d.cpu_count,
           (unsigned long long)(d.memory_total >> 20), (unsigned long long)(d.memory_available >> 20), d.battery_percent,
           d.charging ? " (charging)" : "");
    CHECK(d.cpu_count >= 1u && d.os[0] != '\0');
    CHECK(d.memory_total != 0u && d.memory_available != 0u && d.memory_available <= d.memory_total);
    CHECK(d.battery_percent >= -1 && d.battery_percent <= 100 && d.charging <= 1u && d.power_save <= 1u);
    CHECK(d.thermal_headroom < 0.0f && d.network == SU_APP_NETWORK_UNKNOWN);
    /* refused before anything opens */
    CHECK(su_app_open_url(app, NULL) == SU_E_INVALID_ARGUMENT);
    CHECK(su_app_open_url(app, "http://example.com") == SU_E_INVALID_ARGUMENT);
    CHECK(su_app_open_url(app, "file:///etc/passwd") == SU_E_INVALID_ARGUMENT);
    CHECK(su_app_open_url(app, "https://example.com/a b") == SU_E_INVALID_ARGUMENT);
    CHECK(su_app_open_url(app, "https://example.com/\"&calc") == SU_E_INVALID_ARGUMENT);
}

static void test_pace(void) {
    SuAppPacer p = {0};
    uint64_t start, now, last;
    double ms;
    int i, attempt;
    CHECK(su_app_pace(NULL, 60.0) != 0u);
    now = su_app_pace(&p, 0.0);
    CHECK(now != 0u && p.next_ns == 0u);
    /* 20 frames at 100 per second last 200 ms: never less; a busy computer may need another try for the upper bound */
    for (attempt = 0; attempt < 5; attempt++) {
        p.next_ns = 0u;
        start = su_app_pace(&p, 100.0);
        for (i = 0, last = start; i < 20; i++) {
            now = su_app_pace(&p, 100.0);
            CHECK(now > last);
            last = now;
        }
        ms = (double)(now - start) / 1e6;
        if (ms < 215.0) {
            break;
        }
    }
    printf("pacing: 20 frames at 100/s took %.2f ms (try %d)\n", ms, attempt + 1);
    CHECK(ms >= 199.0 && ms < 215.0);
    /* after a stall one frame comes at once, then the rhythm goes on: no burst */
    su_platform_sleep_ms(80);
    start = su_app_pace(&p, 100.0);
    now = su_app_pace(&p, 100.0);
    CHECK(now - start >= 9000000u);
    /* from 1 to 200 per second does not wait out the long frame */
    p.next_ns = 0u;
    start = su_app_pace(&p, 1.0);
    now = su_app_pace(&p, 200.0);
    CHECK(now - start < 500000000u);
}

int main(void) {
    char tmpl[1024], root[1100], assets[1100], message[256];
    SuAppDesc d = {0};
    SuApp *app = NULL;
    if (su_platform_temp_dir(tmpl, sizeof tmpl - 32u) != 0) {
        fprintf(stderr, "no temporary directory\n");
        return 1;
    }
    strcat(tmpl, "/sutekh-app-XXXXXX");
    if (su_platform_mkdtemp(tmpl) == NULL) {
        fprintf(stderr, "no temporary directory\n");
        return 1;
    }
    /* deeper than what exists, and not ASCII */
    snprintf(root, sizeof root, "%s/spiel st\xc3\xa4nde/one", tmpl);
    snprintf(assets, sizeof assets, "%s/assets/", tmpl);
    test_create(root);
    d.struct_size = sizeof d;
    d.organisation = "Example";
    d.name = "Test";
    d.data_dir = root;
    d.asset_dir = assets;
    CHECK(su_app_create(&d, &app, message) == SU_OK);
    if (app == NULL) {
        fprintf(stderr, "su_app_create: %s\n", message);
        return 1;
    }
    CHECK(strncmp(su_app_data_dir(app), root, strlen(root)) == 0);
    CHECK(su_app_data_dir(app)[strlen(su_app_data_dir(app)) - 1u] == '/');
    CHECK(strcmp(su_app_cache_dir(app) + strlen(su_app_data_dir(app)), "cache/") == 0);
    test_files(app);
    test_assets(app, assets);
    test_device(app);
    test_pace();
    su_app_log(app, SU_APP_LOG_WARN, "a line with %d and %s", 42, "text");
    su_app_destroy(app);
    printf("test_app: %ld checks, %ld failures\n", g_checks, g_fail);
    return g_fail == 0 ? 0 : 1;
}
