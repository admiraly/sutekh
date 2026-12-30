/* Between su_http.c and its backends. Internal. */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#ifndef SUTEKH_APP_SU_HTTP_INT_H
#define SUTEKH_APP_SU_HTTP_INT_H

#include <stdatomic.h>
#include <stdio.h>

#include "platform/su_thread.h"
#include "sutekh/http.h"
#include "sutekh/sha256.h"

#define SU_HTTP_CHUNK 65536u

typedef struct SuHttpJob SuHttpJob;
struct SuHttpJob {
    SuHttpJob *next;
    /* the request (owned copies; read-only while it runs) */
    uint64_t id;
    char method[8];
    char *url;
    char *header_names[SU_HTTP_MAX_HEADERS];
    char *header_values[SU_HTTP_MAX_HEADERS];
    uint32_t header_count;
    uint32_t timeout_ms;
    uint8_t *body;
    size_t body_len;
    uint64_t max_response;   /* UINT64_MAX: none */
    char *file, *part;       /* NULL: to memory */
    uint8_t sha256[32];
    int has_sha256;
    /* ending it from another thread */
    SuMutex lock;            /* guards native */
    void *native;            /* the backend's connection while it can be broken off */
    atomic_int canceled;
    /* the answer (worker thread) */
    uint64_t resume_from;    /* the backend asks for bytes from here on when not 0 */
    int to_file;             /* this answer's body is the file's content */
    FILE *out;
    SuSha256 hash;
    uint8_t *data;
    size_t len, cap;
    _Atomic uint64_t received, total;
    SuHttpResult result;
};

/* Runs a request on the calling worker thread: connect, send, su_http_on_answer, su_http_on_data for each piece. Returns
 * 1 when the whole answer was read. Otherwise 0, with a reason in job->result.message unless one of the callbacks
 * refused, which set their own. */
int su_http_backend_run(SuHttpJob *job);
/* Any thread, job->lock held, job->native not NULL: makes the running call of the backend fail soon, and sets native to
 * NULL. */
void su_http_backend_break(SuHttpJob *job);
/* 0 with a message when the platform cannot do it. */
int su_http_backend_check(char message[256]);

/* The status line and headers are known. length: of this body, 0 when unknown. Returns 0: stop. */
int su_http_on_answer(SuHttpJob *job, uint32_t http_status, uint64_t length, const char *content_type, const char *etag);
int su_http_on_data(SuHttpJob *job, const void *bytes, size_t len);

/* Offers a native connection for breaking off; 0 when the request was canceled before (the caller then closes it). */
int su_http_offer(SuHttpJob *job, void *native);
/* Takes it back: 1 when it is still the caller's to close, 0 when su_http_backend_break had it. */
int su_http_take_back(SuHttpJob *job);

#endif
