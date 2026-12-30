/* sutekh/http.h against the local server of test_http.py: answers, errors, redirects, limits, downloads that break and go
 * on, hashes, canceling. With one more argument, instead: fetches that https URL and prints what came (by hand).
 *
 * Usage: test_http http://127.0.0.1:PORT DIRECTORY | test_http https://URL */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app/su_file.h"
#include "platform/su_platform.h"
#include "sutekh/http.h"
#include "sutekh/sha256.h"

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

#define FILE_LEN 300000u

static SuHttp *g_http;
static char g_base[256];
static char g_url[512];

static uint64_t now_ms(void) {
    uint64_t ns = 0;
    (void)su_platform_monotonic_ns(&ns);
    return ns / 1000000u;
}

static const char *at(const char *path) {
    snprintf(g_url, sizeof g_url, "%s%s", g_base, path);
    return g_url;
}

static SuHttpRequest get(const char *path) {
    SuHttpRequest r = {0};
    r.struct_size = sizeof r;
    r.url = at(path);
    r.timeout_ms = 5000;
    return r;
}

/* Waits for the next result. */
static int wait_result(SuHttpResult *out) {
    const uint64_t end = now_ms() + 20000u;
    while (!su_http_poll(g_http, out)) {
        if (now_ms() > end) {
            fprintf(stderr, "no result within 20 s\n");
            return 0;
        }
        su_platform_sleep_ms(2);
    }
    return 1;
}

static int fetch(const SuHttpRequest *r, SuHttpResult *out) {
    uint64_t id = 0;
    const uint32_t st = su_http_start(g_http, r, &id);
    memset(out, 0, sizeof *out);
    CHECK(st == SU_OK && id != 0u);
    if (st != SU_OK || !wait_result(out)) {
        CHECK(0);
        return 0;
    }
    CHECK(out->id == id);
    return 1;
}

static void test_answers(void) {
    static const SuHttpHeader headers[2] = {{"X-Game-Token", "abc 123"}, {"Content-Type", "application/json"}};
    SuHttpRequest r = get("/hello?name=a%20b#part");
    SuHttpResult a;
    fetch(&r, &a);
    CHECK(a.status == SU_OK && a.http_status == 200u && a.body_len == 16u && strcmp((char *)a.body, "hello name=a%20b") == 0);
    CHECK(strcmp(a.content_type, "text/plain; charset=utf-8") == 0 && strcmp(a.etag, "\"v1\"") == 0 && a.message[0] == '\0');
    su_http_result_free(&a);
    CHECK(a.body == NULL);
    r = get("");
    fetch(&r, &a); /* no path: "/" */
    CHECK(a.status == SU_OK && a.http_status == 200u && strcmp((char *)a.body, "root") == 0);
    su_http_result_free(&a);
    /* an error page is an answer */
    r = get("/missing");
    fetch(&r, &a);
    CHECK(a.status == SU_OK && a.http_status == 404u && strcmp((char *)a.body, "no such thing") == 0);
    su_http_result_free(&a);
    r = get("/nothing");
    fetch(&r, &a);
    CHECK(a.status == SU_OK && a.http_status == 204u && a.body != NULL && a.body_len == 0u);
    su_http_result_free(&a);
    r = get("/redirect");
    fetch(&r, &a);
    CHECK(a.status == SU_OK && a.http_status == 200u && strcmp((char *)a.body, "root") == 0);
    su_http_result_free(&a);
    r = get("/hello");
    r.method = "HEAD";
    fetch(&r, &a);
    CHECK(a.status == SU_OK && a.http_status == 200u && a.body_len == 0u && strcmp(a.etag, "\"v1\"") == 0);
    su_http_result_free(&a);
    /* method, headers and body arrive as given */
    r = get("/echo");
    r.headers = headers;
    r.header_count = 2;
    r.body = "{\"gold\":1}";
    r.body_len = 10;
    fetch(&r, &a);
    CHECK(a.status == SU_OK && strcmp((char *)a.body, "POST|abc 123|application/json|Sutekh|{\"gold\":1}") == 0);
    su_http_result_free(&a);
    r.method = "PUT";
    r.body = NULL;
    r.body_len = 0;
    fetch(&r, &a);
    CHECK(a.status == SU_OK && strcmp((char *)a.body, "PUT|abc 123|application/json|Sutekh|") == 0);
    su_http_result_free(&a);
}

static void test_failures(void) {
    SuHttpRequest r = get("/file");
    SuHttpResult a;
    uint64_t start;
    r.max_response = 1000;
    fetch(&r, &a);
    CHECK(a.status == SU_E_RESOURCE_LIMIT && a.body == NULL && a.message[0] != '\0');
    su_http_result_free(&a);
    r = get("/endless"); /* no length: found out while reading */
    r.max_response = 100000;
    fetch(&r, &a);
    CHECK(a.status == SU_E_RESOURCE_LIMIT && a.body == NULL);
    su_http_result_free(&a);
    r = get("/short"); /* promises more than it sends */
    fetch(&r, &a);
    CHECK(a.status == SU_E_IO && a.body == NULL && a.message[0] != '\0');
    su_http_result_free(&a);
    r = get("/slow");
    r.timeout_ms = 300;
    start = now_ms();
    fetch(&r, &a);
    CHECK(a.status == SU_E_IO && a.http_status == 0u && now_ms() - start < 4000u);
    printf("time-out: %s\n", a.message);
    su_http_result_free(&a);
    r = get("");
    r.url = "http://127.0.0.1:9/"; /* nothing listens */
    r.timeout_ms = 3000;
    fetch(&r, &a);
    CHECK(a.status == SU_E_IO && a.message[0] != '\0');
    printf("no server: %s\n", a.message);
    su_http_result_free(&a);
}

static void test_refused(void) {
    static const char *const urls[] = {"http://example.com/", "ftp://127.0.0.1/", "https://", "https:///x", "example.com",
                                       "http://127.0.0.1.example.com/", "http://localhost.example.com", "https://a b/",
                                       "https://user:pw@example.com/", "http://127.0.0.1@example.com/", ""};
    static const SuHttpHeader bad[3] = {{"A:b", "x"}, {"A", "x\r\nB: y"}, {"", "x"}};
    SuHttpRequest r = get("");
    uint8_t sha[32] = {0};
    uint64_t id, x, y;
    size_t i;
    for (i = 0; i < sizeof urls / sizeof urls[0]; i++) {
        r.url = urls[i];
        CHECK(su_http_start(g_http, &r, &id) == SU_E_INVALID_ARGUMENT && id == 0u);
    }
    r = get("");
    r.header_count = 1;
    for (i = 0; i < 3u; i++) {
        r.headers = &bad[i];
        CHECK(su_http_start(g_http, &r, &id) == SU_E_INVALID_ARGUMENT);
    }
    r = get("");
    r.method = "TRACE";
    CHECK(su_http_start(g_http, &r, &id) == SU_E_INVALID_ARGUMENT);
    r.method = "GET";
    r.body = "x";
    r.body_len = 1;
    CHECK(su_http_start(g_http, &r, &id) == SU_E_INVALID_ARGUMENT);
    r = get("");
    r.sha256 = sha;
    CHECK(su_http_start(g_http, &r, &id) == SU_E_INVALID_ARGUMENT);
    CHECK(su_http_cancel(g_http, 12345u) == SU_E_INVALID_ARGUMENT);
    CHECK(su_http_progress(g_http, 12345u, &x, &y) == SU_E_INVALID_ARGUMENT);
}

static int file_is(const char *path, const uint8_t *bytes, size_t len) {
    uint8_t *p = malloc(len + 1u);
    FILE *f = su_file_open(path, "rb");
    int same = 0;
    if (f != NULL && p != NULL) {
        same = fread(p, 1, len + 1u, f) == len && memcmp(p, bytes, len) == 0;
    }
    if (f != NULL) {
        (void)fclose(f);
    }
    free(p);
    return same;
}

static void test_files(const char *dir) {
    uint8_t *data = malloc(FILE_LEN);
    uint8_t sha[32], other[32];
    char path[1100], part[1110];
    SuHttpRequest r;
    SuHttpResult a;
    SuSha256 h;
    uint64_t size = 0, id = 0, got, total;
    FILE *f;
    size_t i;
    if (data == NULL) {
        CHECK(0);
        return;
    }
    for (i = 0; i < FILE_LEN; i++) {
        data[i] = (uint8_t)((i * 2654435761u) >> 24); /* as test_http.py */
    }
    su_sha256_init(&h);
    su_sha256_update(&h, data, FILE_LEN);
    su_sha256_final(&h, sha);
    memcpy(other, sha, 32);
    other[5] ^= 1u;
    snprintf(path, sizeof path, "%s/d\xc3\xa4ta.pak", dir);
    snprintf(part, sizeof part, "%s~part", path);
    r = get("/file");
    r.file = path;
    fetch(&r, &a);
    CHECK(a.status == SU_OK && a.http_status == 200u && a.body == NULL && a.body_len == 0u && file_is(path, data, FILE_LEN));
    CHECK(su_file_size(part, &size) != 0);
    su_http_result_free(&a);
    CHECK(su_file_remove(path) == 0);
    /* an error page does not become the file */
    r = get("/missing");
    r.file = path;
    fetch(&r, &a);
    CHECK(a.status == SU_OK && a.http_status == 404u && strcmp((char *)a.body, "no such thing") == 0);
    CHECK(su_file_size(path, &size) != 0 && su_file_size(part, &size) != 0);
    su_http_result_free(&a);
    /* breaks after 100000 bytes; the second request goes on from there */
    r = get("/breaks");
    r.file = path;
    r.sha256 = sha;
    fetch(&r, &a);
    CHECK(a.status == SU_E_IO && su_file_size(path, &size) != 0);
    CHECK(su_file_size(part, &size) == 0 && size != 0u && size <= 100000u);
    printf("broken off after %llu bytes: %s\n", (unsigned long long)size, a.message);
    su_http_result_free(&a);
    r = get("/file");
    r.file = path;
    r.sha256 = sha;
    CHECK(su_http_start(g_http, &r, &id) == SU_OK && wait_result(&a));
    CHECK(a.status == SU_OK && a.http_status == 200u && file_is(path, data, FILE_LEN) && su_file_size(part, &size) != 0);
    su_http_result_free(&a);
    r = get("/ranges"); /* how often the server was asked for a part */
    fetch(&r, &a);
    CHECK(a.status == SU_OK && strcmp((char *)a.body, "1") == 0);
    su_http_result_free(&a);
    /* what is left over is of another version: starts again by itself */
    f = su_file_open(part, "wb");
    CHECK(f != NULL && fwrite("wrong", 1, 5, f) == 5u && su_file_commit(f) == 0);
    r = get("/file");
    r.file = path;
    r.sha256 = sha;
    fetch(&r, &a);
    CHECK(a.status == SU_OK && file_is(path, data, FILE_LEN) && su_file_size(part, &size) != 0);
    su_http_result_free(&a);
    /* left over and already complete: the server has nothing more (416) */
    f = su_file_open(part, "wb");
    CHECK(f != NULL && fwrite(data, 1, FILE_LEN, f) == FILE_LEN && su_file_commit(f) == 0);
    fetch(&r, &a);
    CHECK(a.status == SU_OK && file_is(path, data, FILE_LEN) && su_file_size(part, &size) != 0);
    su_http_result_free(&a);
    /* another file than expected: the old one stays */
    r.sha256 = other;
    fetch(&r, &a);
    CHECK(a.status == SU_E_PARSE && file_is(path, data, FILE_LEN) && su_file_size(part, &size) != 0);
    su_http_result_free(&a);
    snprintf(part, sizeof part, "%s/none/x", dir); /* no such directory */
    r = get("/file");
    r.file = part;
    fetch(&r, &a);
    CHECK(a.status == SU_E_IO);
    su_http_result_free(&a);
    /* progress of a finished one */
    r = get("/file");
    CHECK(su_http_start(g_http, &r, &id) == SU_OK);
    for (i = 0; i < 5000u && su_http_progress(g_http, id, &got, &total) == SU_OK && got != FILE_LEN; i++) {
        su_platform_sleep_ms(1);
    }
    CHECK(got == FILE_LEN && total == FILE_LEN);
    CHECK(wait_result(&a) && a.status == SU_OK && a.body_len == FILE_LEN && memcmp(a.body, data, FILE_LEN) == 0);
    su_http_result_free(&a);
    free(data);
}

static void test_cancel(void) {
    SuHttpRequest r = get("/slow");
    SuHttpResult a;
    uint64_t ids[SU_HTTP_MAX_REQUESTS], extra, start;
    uint32_t i, seen = 0;
    r.timeout_ms = 20000;
    for (i = 0; i < SU_HTTP_MAX_REQUESTS; i++) {
        CHECK(su_http_start(g_http, &r, &ids[i]) == SU_OK);
    }
    CHECK(su_http_start(g_http, &r, &extra) == SU_E_RESOURCE_LIMIT && extra == 0u);
    su_platform_sleep_ms(100); /* two are waiting for the server */
    start = now_ms();
    for (i = 0; i < SU_HTTP_MAX_REQUESTS; i++) {
        CHECK(su_http_cancel(g_http, ids[i]) == SU_OK);
    }
    while (seen < SU_HTTP_MAX_REQUESTS && wait_result(&a)) {
        CHECK(a.status == SU_E_IO && strcmp(a.message, "canceled") == 0 && a.body == NULL);
        su_http_result_free(&a);
        seen++;
    }
    CHECK(seen == SU_HTTP_MAX_REQUESTS && now_ms() - start < 2000u);
    CHECK(su_http_poll(g_http, &a) == 0);
    /* and the workers are free again */
    r = get("");
    fetch(&r, &a);
    CHECK(a.status == SU_OK && a.http_status == 200u);
    su_http_result_free(&a);
}

int main(int argc, char **argv) {
    static const SuHttpHeader agent = {"User-Agent", "http-test"};
    char message[256];
    SuHttpRequest r;
    SuHttpResult a;
    uint64_t start;
    if (argc < 2) {
        fprintf(stderr, "usage: test_http http://127.0.0.1:PORT DIRECTORY | test_http https://URL\n");
        return 2;
    }
    if (su_http_create(&g_http, message) != SU_OK) {
        printf("SKIP: %s\n", message);
        return 77;
    }
    if (argc == 2) {
        memset(&r, 0, sizeof r);
        r.struct_size = sizeof r;
        r.url = argv[1];
        r.headers = &agent;
        r.header_count = 1;
        if (su_http_start(g_http, &r, NULL) != SU_OK || !wait_result(&a)) {
            fprintf(stderr, "refused\n");
            return 1;
        }
        printf("status %s, HTTP %u, %zu bytes, type \"%s\", message \"%s\"\n", su_status_name(a.status), a.http_status,
               a.body_len, a.content_type, a.message);
        su_http_result_free(&a);
        su_http_destroy(g_http);
        return 0;
    }
    snprintf(g_base, sizeof g_base, "%s", argv[1]);
    test_answers();
    test_failures();
    test_refused();
    test_files(argv[2]);
    test_cancel();
    /* destroyed while requests run, wait and have finished */
    r = get("/slow");
    r.timeout_ms = 20000;
    CHECK(su_http_start(g_http, &r, NULL) == SU_OK && su_http_start(g_http, &r, NULL) == SU_OK &&
          su_http_start(g_http, &r, NULL) == SU_OK);
    su_platform_sleep_ms(100);
    start = now_ms();
    su_http_destroy(g_http);
    CHECK(now_ms() - start < 2000u);
    printf("test_http: %ld checks, %ld failures\n", g_checks, g_fail);
    return g_fail == 0 ? 0 : 1;
}
