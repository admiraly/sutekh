/* sutekh/http.h: the queue, the worker threads, and what happens to an answer; the backends do the network part. */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#include "su_http_int.h"

#include <stdlib.h>
#include <string.h>

#include "su_file.h"

#define WORKERS 2u
#define DEFAULT_MEMORY_LIMIT (UINT64_C(4) << 20)
#define MAX_BODY ((size_t)64 << 20)

struct SuHttp {
    SuMutex lock;
    SuCond wake;
    SuThread threads[WORKERS];
    uint32_t thread_count;
    int stop;
    uint64_t next_id;
    uint32_t live;            /* started and not yet polled */
    SuHttpJob *waiting;       /* in order */
    SuHttpJob *running[WORKERS];
    SuHttpJob *done;          /* in order */
};

typedef struct WorkerArg {
    SuHttp *http;
    uint32_t index;
} WorkerArg;

/* ---------- jobs ---------- */

static char *copy_text(const char *s) {
    const size_t n = strlen(s) + 1u;
    char *p = malloc(n);
    if (p != NULL) {
        memcpy(p, s, n);
    }
    return p;
}

static void job_free(SuHttpJob *job) {
    uint32_t i;
    if (job == NULL) {
        return;
    }
    for (i = 0; i < job->header_count; i++) {
        free(job->header_names[i]);
        free(job->header_values[i]);
    }
    free(job->url);
    free(job->body);
    free(job->file);
    free(job->part);
    free(job->data);
    su_mutex_destroy(&job->lock);
    free(job);
}

static void append(SuHttpJob **list, SuHttpJob *job) {
    while (*list != NULL) {
        list = &(*list)->next;
    }
    job->next = NULL;
    *list = job;
}

static int fail(SuHttpJob *job, uint32_t status, const char *why) {
    if (job->result.status == SU_OK) {
        job->result.status = status;
        snprintf(job->result.message, sizeof job->result.message, "%s", why);
    }
    return 0;
}

int su_http_offer(SuHttpJob *job, void *native) {
    int ok;
    su_mutex_lock(&job->lock);
    ok = atomic_load(&job->canceled) == 0;
    if (ok) {
        job->native = native;
    }
    su_mutex_unlock(&job->lock);
    return ok;
}

int su_http_take_back(SuHttpJob *job) {
    int mine;
    su_mutex_lock(&job->lock);
    mine = job->native != NULL;
    job->native = NULL;
    su_mutex_unlock(&job->lock);
    return mine;
}

static void job_cancel(SuHttpJob *job) {
    su_mutex_lock(&job->lock);
    atomic_store(&job->canceled, 1);
    if (job->native != NULL) {
        su_http_backend_break(job);
    }
    su_mutex_unlock(&job->lock);
}

/* ---------- the answer ---------- */

/* Feeds what an earlier download left to the hash. Returns 0 when it cannot be read. */
static int hash_part(SuHttpJob *job) {
    uint8_t buf[16384];
    uint64_t left = job->resume_from;
    FILE *f = su_file_open(job->part, "rb");
    if (f == NULL) {
        return 0;
    }
    while (left != 0u) {
        const size_t want = left < sizeof buf ? (size_t)left : sizeof buf;
        if (fread(buf, 1, want, f) != want) {
            break;
        }
        su_sha256_update(&job->hash, buf, want);
        left -= want;
    }
    (void)fclose(f);
    return left == 0u;
}

int su_http_on_answer(SuHttpJob *job, uint32_t http_status, uint64_t length, const char *content_type, const char *etag) {
    uint64_t have = 0;
    if (strcmp(job->method, "HEAD") == 0) {
        length = 0u; /* of the body that GET would give */
    }
    job->result.http_status = http_status;
    snprintf(job->result.content_type, sizeof job->result.content_type, "%s", content_type);
    snprintf(job->result.etag, sizeof job->result.etag, "%s", etag);
    if (job->file != NULL && (http_status == 200u || (http_status == 206u && job->resume_from != 0u))) {
        job->to_file = 1;
        su_sha256_init(&job->hash);
        if (http_status == 206u) {
            have = job->resume_from;
            if (!hash_part(job)) {
                return fail(job, SU_E_IO, "the earlier part of the download could not be read");
            }
        }
        job->out = su_file_open(job->part, have != 0u ? "ab" : "wb");
        if (job->out == NULL) {
            return fail(job, SU_E_IO, "the file could not be written");
        }
    }
    atomic_store(&job->received, have);
    atomic_store(&job->total, length != 0u ? have + length : 0u);
    if (length > job->max_response || have + length > job->max_response) {
        return fail(job, SU_E_RESOURCE_LIMIT, "the answer is longer than max_response");
    }
    return 1;
}

int su_http_on_data(SuHttpJob *job, const void *bytes, size_t len) {
    if (atomic_load(&job->canceled) != 0) {
        return 0;
    }
    /* what goes to memory instead of the file (an error page) keeps the limit for memory */
    if (len > job->max_response - atomic_load(&job->received) ||
        (!job->to_file && (uint64_t)job->len + len > DEFAULT_MEMORY_LIMIT && job->file != NULL)) {
        return fail(job, SU_E_RESOURCE_LIMIT, "the answer is longer than max_response");
    }
    if (job->to_file) {
        if (fwrite(bytes, 1, len, job->out) != len) {
            return fail(job, SU_E_RESOURCE_LIMIT, "the file could not be written (is there space?)");
        }
        su_sha256_update(&job->hash, bytes, len);
    } else {
        if (len + 1u > job->cap - job->len) {
            size_t cap = job->cap != 0u ? job->cap : 4096u;
            uint8_t *p;
            while (cap - job->len < len + 1u) {
                if (cap > SIZE_MAX / 2u) {
                    return fail(job, SU_E_RESOURCE_LIMIT, "no memory for the answer");
                }
                cap *= 2u;
            }
            p = realloc(job->data, cap);
            if (p == NULL) {
                return fail(job, SU_E_RESOURCE_LIMIT, "no memory for the answer");
            }
            job->data = p;
            job->cap = cap;
        }
        memcpy(job->data + job->len, bytes, len);
        job->len += len;
    }
    atomic_fetch_add(&job->received, len);
    return 1;
}

/* Puts a complete download in place. */
static void finish_file(SuHttpJob *job) {
    uint8_t digest[32];
    FILE *f = job->out;
    job->out = NULL;
    if (su_file_commit(f) != 0) {
        (void)fail(job, SU_E_IO, "the file could not be written (is there space?)");
        return;
    }
    su_sha256_final(&job->hash, digest);
    if (job->has_sha256 && memcmp(digest, job->sha256, 32) != 0) {
        (void)su_file_remove(job->part);
        (void)fail(job, SU_E_PARSE, "the downloaded file is not the expected one (its SHA-256 differs)");
        return;
    }
    if (su_file_replace(job->part, job->file) != 0) {
        (void)fail(job, SU_E_IO, "the downloaded file could not be renamed");
        return;
    }
    job->result.http_status = 200u; /* also when the last part came as 206 */
}

static void run(SuHttpJob *job) {
    uint32_t attempt;
    for (attempt = 0; attempt < 2u; attempt++) {
        int whole;
        job->resume_from = 0u;
        if (job->has_sha256 && attempt == 0u) {
            uint64_t size = 0;
            if (su_file_size(job->part, &size) == 0 && size <= job->max_response) {
                job->resume_from = size;
            }
        }
        whole = atomic_load(&job->canceled) == 0 && su_http_backend_run(job);
        if (whole && atomic_load(&job->total) != 0u && atomic_load(&job->received) != atomic_load(&job->total)) {
            whole = fail(job, SU_E_IO, "the connection ended before the whole answer was there");
        }
        if (whole && job->to_file) {
            finish_file(job);
        } else if (whole && job->resume_from != 0u && job->result.http_status == 416u) {
            /* nothing after what is there: it is complete, or of another version. Once more from the start decides. */
        } else if (!whole) {
            if (atomic_load(&job->canceled) != 0) {
                job->result.status = SU_E_IO;
                snprintf(job->result.message, sizeof job->result.message, "canceled");
            } else if (job->result.status == SU_OK) {
                char why[256];
                memcpy(why, job->result.message, sizeof why);
                (void)fail(job, SU_E_IO, why[0] != '\0' ? why : "the connection failed");
            }
        }
        if (job->out != NULL) {
            (void)fclose(job->out);
            job->out = NULL;
            if (!job->has_sha256) {
                (void)su_file_remove(job->part); /* without a hash it is never continued */
            }
        }
        if (attempt == 0u && job->resume_from != 0u && atomic_load(&job->canceled) == 0 &&
            (job->result.http_status == 416u || job->result.status == SU_E_PARSE)) {
            /* the continued file was of another version */
            memset(&job->result, 0, sizeof job->result);
            job->to_file = 0;
            job->len = 0u;
            atomic_store(&job->received, 0u);
            atomic_store(&job->total, 0u);
            continue;
        }
        break;
    }
    job->result.id = job->id;
    if (job->result.status == SU_OK && !job->to_file) {
        if (job->data == NULL) {
            job->data = calloc(1, 1);
            if (job->data == NULL) {
                (void)fail(job, SU_E_RESOURCE_LIMIT, "no memory for the answer");
                return;
            }
        }
        job->data[job->len] = 0u;
        job->result.body = job->data;
        job->result.body_len = job->len;
        job->data = NULL;
    }
    if (job->result.status == SU_OK) {
        job->result.message[0] = '\0';
    }
}

static void *worker(void *user) {
    WorkerArg arg = *(WorkerArg *)user;
    SuHttp *h = arg.http;
    free(user);
    su_mutex_lock(&h->lock);
    for (;;) {
        SuHttpJob *job;
        while (h->waiting == NULL && !h->stop) {
            su_cond_wait(&h->wake, &h->lock);
        }
        if (h->stop) {
            break;
        }
        job = h->waiting;
        h->waiting = job->next;
        job->next = NULL;
        h->running[arg.index] = job;
        su_mutex_unlock(&h->lock);
        run(job);
        su_mutex_lock(&h->lock);
        h->running[arg.index] = NULL;
        append(&h->done, job);
    }
    su_mutex_unlock(&h->lock);
    return NULL;
}

/* ---------- the interface ---------- */

uint32_t su_http_create(SuHttp **out, char message[256]) {
    char unused[256];
    SuHttp *h;
    uint32_t i;
    if (message == NULL) {
        message = unused;
    }
    message[0] = '\0';
    if (out == NULL) {
        return SU_E_INVALID_ARGUMENT;
    }
    *out = NULL;
    if (!su_http_backend_check(message)) {
        return SU_E_UNSUPPORTED_METHOD;
    }
    h = calloc(1, sizeof *h);
    if (h == NULL) {
        return SU_E_RESOURCE_LIMIT;
    }
    if (su_mutex_init(&h->lock) != 0) {
        free(h);
        return SU_E_RESOURCE_LIMIT;
    }
    if (su_cond_init(&h->wake) != 0) {
        su_mutex_destroy(&h->lock);
        free(h);
        return SU_E_RESOURCE_LIMIT;
    }
    for (i = 0; i < WORKERS; i++) {
        WorkerArg *arg = malloc(sizeof *arg);
        if (arg != NULL) {
            arg->http = h;
            arg->index = i;
        }
        if (arg == NULL || su_thread_create(&h->threads[i], worker, arg) != 0) {
            free(arg);
            snprintf(message, 256, "a worker thread could not be started");
            su_http_destroy(h);
            return SU_E_RESOURCE_LIMIT;
        }
        h->thread_count++;
    }
    *out = h;
    return SU_OK;
}

static void free_list(SuHttpJob *job) {
    while (job != NULL) {
        SuHttpJob *next = job->next;
        free(job->result.body);
        job_free(job);
        job = next;
    }
}

void su_http_destroy(SuHttp *h) {
    uint32_t i;
    if (h == NULL) {
        return;
    }
    su_mutex_lock(&h->lock);
    h->stop = 1;
    for (i = 0; i < WORKERS; i++) {
        if (h->running[i] != NULL) {
            job_cancel(h->running[i]);
        }
    }
    su_cond_broadcast(&h->wake);
    su_mutex_unlock(&h->lock);
    for (i = 0; i < h->thread_count; i++) {
        (void)su_thread_join(h->threads[i]);
    }
    free_list(h->waiting);
    free_list(h->done);
    su_cond_destroy(&h->wake);
    su_mutex_destroy(&h->lock);
    free(h);
}

static int url_ok(const char *url) {
    static const char *const local[2] = {"http://127.0.0.1", "http://localhost"};
    size_t i, n = strlen(url), host;
    if (n > SU_HTTP_MAX_URL) {
        return 0;
    }
    for (i = 0; i < n; i++) {
        if (url[i] <= 0x20 || url[i] > 0x7e) {
            return 0;
        }
    }
    if (strncmp(url, "https://", 8) == 0) {
        host = 8;
    } else {
        for (i = 0; i < 2u; i++) {
            const size_t len = strlen(local[i]);
            if (strncmp(url, local[i], len) == 0 && (url[len] == ':' || url[len] == '/' || url[len] == '\0')) {
                break;
            }
        }
        if (i == 2u) {
            return 0;
        }
        host = 7;
    }
    if (url[host] == '\0' || url[host] == '/' || url[host] == ':') {
        return 0;
    }
    /* no user:password@, which also disguises the real host */
    for (i = host; url[i] != '\0' && url[i] != '/' && url[i] != '?' && url[i] != '#'; i++) {
        if (url[i] == '@') {
            return 0;
        }
    }
    return 1;
}

static int header_ok(const SuHttpHeader *h) {
    size_t i;
    if (h->name == NULL || h->value == NULL || h->name[0] == '\0' || strlen(h->name) > 64u || strlen(h->value) > 4096u) {
        return 0;
    }
    for (i = 0; h->name[i] != '\0'; i++) {
        const char c = h->name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-')) {
            return 0;
        }
    }
    for (i = 0; h->value[i] != '\0'; i++) {
        if (h->value[i] < 0x20 || h->value[i] > 0x7e) {
            return 0;
        }
    }
    return 1;
}

static int request_ok(const SuHttpRequest *r) {
    static const char *const methods[5] = {"GET", "HEAD", "POST", "PUT", "DELETE"};
    uint32_t i;
    if (r->url == NULL || !url_ok(r->url) || r->header_count > SU_HTTP_MAX_HEADERS ||
        (r->headers == NULL && r->header_count != 0u) || (r->body == NULL && r->body_len != 0u) || r->body_len > MAX_BODY ||
        (r->sha256 != NULL && r->file == NULL) || (r->file != NULL && (r->file[0] == '\0' || strlen(r->file) > 1000u)) ||
        r->timeout_ms > 600000u) {
        return 0;
    }
    if (r->method != NULL) {
        for (i = 0; i < 5u && strcmp(r->method, methods[i]) != 0; i++) {
        }
        /* a body with GET or HEAD means nothing to servers, and Java turns it into POST */
        if (i == 5u || (i < 2u && r->body_len != 0u)) {
            return 0;
        }
    }
    for (i = 0; i < r->header_count; i++) {
        if (!header_ok(&r->headers[i])) {
            return 0;
        }
    }
    return 1;
}

uint32_t su_http_start(SuHttp *h, const SuHttpRequest *r, uint64_t *id) {
    SuHttpJob *job;
    uint32_t i;
    int ok;
    if (id != NULL) {
        *id = 0u;
    }
    if (h == NULL || r == NULL || r->struct_size < sizeof *r || !request_ok(r)) {
        return SU_E_INVALID_ARGUMENT;
    }
    su_mutex_lock(&h->lock);
    ok = h->live < SU_HTTP_MAX_REQUESTS;
    su_mutex_unlock(&h->lock);
    job = ok ? calloc(1, sizeof *job) : NULL;
    if (job == NULL) {
        return SU_E_RESOURCE_LIMIT;
    }
    if (su_mutex_init(&job->lock) != 0) {
        free(job);
        return SU_E_RESOURCE_LIMIT;
    }
    snprintf(job->method, sizeof job->method, "%s", r->method != NULL ? r->method : r->body_len != 0u ? "POST" : "GET");
    job->timeout_ms = r->timeout_ms != 0u ? r->timeout_ms : 15000u;
    job->max_response = r->max_response != 0u ? r->max_response : r->file != NULL ? UINT64_MAX : DEFAULT_MEMORY_LIMIT;
    job->url = copy_text(r->url);
    ok = job->url != NULL;
    for (i = 0; ok && i < r->header_count; i++) {
        job->header_names[i] = copy_text(r->headers[i].name);
        job->header_values[i] = copy_text(r->headers[i].value);
        job->header_count = i + 1u;
        ok = job->header_names[i] != NULL && job->header_values[i] != NULL;
    }
    if (ok && r->body_len != 0u) {
        job->body = malloc(r->body_len);
        ok = job->body != NULL;
        if (ok) {
            memcpy(job->body, r->body, r->body_len);
            job->body_len = r->body_len;
        }
    }
    if (ok && r->file != NULL) {
        const size_t n = strlen(r->file);
        job->file = copy_text(r->file);
        job->part = malloc(n + 6u);
        ok = job->file != NULL && job->part != NULL;
        if (ok) {
            memcpy(job->part, r->file, n);
            memcpy(job->part + n, "~part", 6);
        }
        if (r->sha256 != NULL) {
            memcpy(job->sha256, r->sha256, 32);
            job->has_sha256 = 1;
        }
    }
    if (!ok) {
        job_free(job);
        return SU_E_RESOURCE_LIMIT;
    }
    su_mutex_lock(&h->lock);
    job->id = ++h->next_id;
    if (id != NULL) {
        *id = job->id;
    }
    h->live++;
    append(&h->waiting, job);
    su_cond_signal(&h->wake);
    su_mutex_unlock(&h->lock);
    return SU_OK;
}

uint32_t su_http_cancel(SuHttp *h, uint64_t id) {
    SuHttpJob **p, *job;
    uint32_t i, st = SU_E_INVALID_ARGUMENT;
    if (h == NULL) {
        return st;
    }
    su_mutex_lock(&h->lock);
    for (p = &h->waiting; *p != NULL; p = &(*p)->next) {
        if ((*p)->id == id) {
            job = *p;
            *p = job->next;
            job->result.id = id;
            (void)fail(job, SU_E_IO, "canceled");
            append(&h->done, job);
            st = SU_OK;
            break;
        }
    }
    for (i = 0; i < WORKERS && st != SU_OK; i++) {
        if (h->running[i] != NULL && h->running[i]->id == id) {
            job_cancel(h->running[i]);
            st = SU_OK;
        }
    }
    for (job = h->done; job != NULL && st != SU_OK; job = job->next) {
        if (job->id == id) {
            st = SU_OK;
        }
    }
    su_mutex_unlock(&h->lock);
    return st;
}

static SuHttpJob *find(SuHttpJob *job, uint64_t id) {
    while (job != NULL && job->id != id) {
        job = job->next;
    }
    return job;
}

uint32_t su_http_progress(SuHttp *h, uint64_t id, uint64_t *received, uint64_t *total) {
    SuHttpJob *job;
    uint32_t i;
    if (h == NULL || received == NULL || total == NULL) {
        return SU_E_INVALID_ARGUMENT;
    }
    *received = *total = 0u;
    su_mutex_lock(&h->lock);
    job = find(h->waiting, id);
    for (i = 0; job == NULL && i < WORKERS; i++) {
        job = h->running[i] != NULL && h->running[i]->id == id ? h->running[i] : NULL;
    }
    job = job != NULL ? job : find(h->done, id);
    if (job != NULL) {
        *received = atomic_load(&job->received);
        *total = atomic_load(&job->total);
    }
    su_mutex_unlock(&h->lock);
    return job != NULL ? SU_OK : SU_E_INVALID_ARGUMENT;
}

int su_http_poll(SuHttp *h, SuHttpResult *out) {
    SuHttpJob *job;
    if (h == NULL || out == NULL) {
        return 0;
    }
    su_mutex_lock(&h->lock);
    job = h->done;
    if (job != NULL) {
        h->done = job->next;
        h->live--;
    }
    su_mutex_unlock(&h->lock);
    if (job == NULL) {
        memset(out, 0, sizeof *out);
        return 0;
    }
    *out = job->result;
    job_free(job);
    return 1;
}

void su_http_result_free(SuHttpResult *r) {
    if (r != NULL) {
        free(r->body);
        memset(r, 0, sizeof *r);
    }
}

#if !defined(_WIN32) && !defined(__ANDROID__)
int su_http_backend_check(char message[256]) {
    snprintf(message, 256, "su_http has no backend on this platform (Windows and Android have one)");
    return 0;
}

int su_http_backend_run(SuHttpJob *job) {
    return fail(job, SU_E_UNSUPPORTED_METHOD, "no backend");
}

void su_http_backend_break(SuHttpJob *job) {
    job->native = NULL;
}
#endif
