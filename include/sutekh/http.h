/* Sutekh HTTPS client (generation 1): sign-in, news, purchases checked by your server, downloads of new content; done by
 * the operating system's own HTTP stack, on worker threads, polled by the host. Not for the running match: that is
 * sutekh/net.h.
 *
 * Backends: WinHTTP on Windows, HttpURLConnection on Android (inside an app with SDL's activity, as sutekh/app.h; the
 * manifest needs android.permission.INTERNET). They check certificates against the system's store and use its proxy
 * settings; neither can be switched off here. There is none on Linux yet: su_http_create reports
 * SU_E_UNSUPPORTED_METHOD.
 *
 * Only https:// is accepted, and http:// to this machine itself (127.0.0.1, localhost) for tests; Android refuses the
 * latter too unless the app's network security configuration allows it. A redirect from https to http is not followed.
 *
 * Large files: with `file` the body goes to storage instead of memory, under file + "~part" until it is complete. With
 * `sha256` as well, a broken download is continued where it stopped, and the file appears under its name only when its
 * content has that hash.
 *
 * Threading: use an SuHttp on one thread at a time.
 *
 * Library: su_app (static). No simulation target links it. */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#ifndef SUTEKH_HTTP_H
#define SUTEKH_HTTP_H

#include <stddef.h>
#include <stdint.h>

#include "sutekh/status.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SU_HTTP_API_VERSION 1u

#define SU_HTTP_MAX_REQUESTS 32u /* started and not yet returned by su_http_poll */
#define SU_HTTP_MAX_URL 2048u
#define SU_HTTP_MAX_HEADERS 32u

typedef struct SuHttp SuHttp;

/* Starts two worker threads. message is optional (256 bytes). */
uint32_t su_http_create(SuHttp **out, char message[256]);
/* Cancels what is running and waits for the workers, normally a few milliseconds and at worst the connection timeout of a
 * request that is still looking for its server. Results already returned stay valid. */
void su_http_destroy(SuHttp *http);

typedef struct SuHttpHeader {
    const char *name;  /* letters, digits and '-' */
    const char *value; /* printable ASCII */
} SuHttpHeader;

typedef struct SuHttpRequest {
    size_t struct_size;          /* sizeof(SuHttpRequest) */
    const char *method;          /* GET, HEAD, POST, PUT or DELETE; NULL: GET, or POST with a body */
    const char *url;
    const SuHttpHeader *headers;
    uint32_t header_count;
    uint32_t timeout_ms;         /* for connecting, and for each wait for more data; 0: 15000 */
    const void *body;            /* copied */
    size_t body_len;             /* up to 64 MiB */
    size_t max_response;         /* a longer body fails with SU_E_RESOURCE_LIMIT; 0: 4 MiB in memory, no limit in a file */
    const char *file;            /* optional: UTF-8 path that receives the body of a 200 answer */
    const uint8_t *sha256;       /* optional, with file: 32 bytes, what the file must be */
} SuHttpRequest;

/* Queues a request; everything it points to is copied. SU_E_INVALID_ARGUMENT, SU_E_RESOURCE_LIMIT (SU_HTTP_MAX_REQUESTS,
 * memory). id (never 0) names it. */
uint32_t su_http_start(SuHttp *http, const SuHttpRequest *request, uint64_t *id);
/* Ends a request early; su_http_poll still returns it, with SU_E_IO and "canceled" (or finished, if it just was). */
uint32_t su_http_cancel(SuHttp *http, uint64_t id);
/* Bytes of the body so far (including those of an earlier, broken download), and in total; total 0: not known. */
uint32_t su_http_progress(SuHttp *http, uint64_t id, uint64_t *received, uint64_t *total);

typedef struct SuHttpResult {
    uint64_t id;
    uint32_t status;       /* SU_OK: the server answered, with whatever http_status; SU_E_IO: no answer, or it broke off;
                              SU_E_RESOURCE_LIMIT: too long, or no space; SU_E_PARSE: the file has another hash */
    uint32_t http_status;  /* 200, 404...; 0 without an answer */
    uint8_t *body;         /* with a zero byte after the last; NULL when it went to the file, and never NULL otherwise
                              with SU_OK */
    size_t body_len;
    char content_type[96]; /* "" when the server sent none */
    char etag[96];
    char message[256];     /* why, when status is not SU_OK */
} SuHttpResult;

/* The next finished request, in the order they finished: 1 and *out, which su_http_result_free releases; 0: none now. */
int su_http_poll(SuHttp *http, SuHttpResult *out);
void su_http_result_free(SuHttpResult *result);

#ifdef __cplusplus
}
#endif

#endif
