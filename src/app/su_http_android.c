/* sutekh/http.h on Android: java.net.HttpURLConnection through JNI, on the worker thread. */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#include "su_http_int.h"

#if defined(__ANDROID__)

#include <string.h>

#include "su_jni.h"

int su_http_backend_check(char message[256]) {
    SuJni j;
    if (!su_jni_begin(&j)) {
        snprintf(message, 256, "su_http needs an app that runs SDL's activity");
        return 0;
    }
    su_jni_end(&j);
    return 1;
}

/* native is a global reference to the connection; disconnect() closes its socket, which ends a running call. */
void su_http_backend_break(SuHttpJob *job) {
    SuJni j;
    if (su_jni_begin(&j)) {
        su_jni_void(&j, job->native, "disconnect", "()V");
        (void)su_jni_failed(&j);
        (*j.env)->DeleteGlobalRef(j.env, job->native);
        su_jni_end(&j);
    }
    job->native = NULL;
}

static int failed(SuHttpJob *job, SuJni *j) {
    if (su_jni_failed(j)) {
        snprintf(job->result.message, sizeof job->result.message, "%s", j->error);
    }
    return 0;
}

static void set_header(SuJni *j, jobject c, const char *name, const char *value) {
    jstring n = su_jni_string(j, name), v = su_jni_string(j, value);
    su_jni_void(j, c, "setRequestProperty", "(Ljava/lang/String;Ljava/lang/String;)V", n, v);
}

static int exchange(SuHttpJob *job, SuJni *j, jobject c) {
    JNIEnv *e = j->env;
    char type[96], etag[96];
    jobject in;
    jbyteArray buf;
    jint code;
    jlong length;
    uint32_t i;
    int own_agent = 0, whole = 0;
    su_jni_void(j, c, "setConnectTimeout", "(I)V", (jint)job->timeout_ms);
    su_jni_void(j, c, "setReadTimeout", "(I)V", (jint)job->timeout_ms);
    su_jni_void(j, c, "setUseCaches", "(Z)V", JNI_FALSE);
    su_jni_void(j, c, "setRequestMethod", "(Ljava/lang/String;)V", su_jni_string(j, job->method));
    for (i = 0; i < job->header_count; i++) {
        set_header(j, c, job->header_names[i], job->header_values[i]);
        own_agent |= strcmp(job->header_names[i], "User-Agent") == 0;
    }
    if (!own_agent) {
        set_header(j, c, "User-Agent", "Sutekh"); /* the default one tells the phone's model */
    }
    /* the default asks for gzip and unpacks it silently, and then the length is unknown */
    set_header(j, c, "Accept-Encoding", "identity");
    if (job->resume_from != 0u) {
        char range[48];
        snprintf(range, sizeof range, "bytes=%llu-", (unsigned long long)job->resume_from);
        set_header(j, c, "Range", range);
    }
    if (job->body_len != 0u) {
        jobject out;
        jbyteArray body;
        su_jni_void(j, c, "setDoOutput", "(Z)V", JNI_TRUE);
        su_jni_void(j, c, "setFixedLengthStreamingMode", "(I)V", (jint)job->body_len);
        out = su_jni_object(j, c, "getOutputStream", "()Ljava/io/OutputStream;");
        if (j->failed) {
            return failed(job, j);
        }
        body = (*e)->NewByteArray(e, (jsize)job->body_len);
        if (body == NULL) {
            (*e)->ExceptionClear(e);
            snprintf(job->result.message, sizeof job->result.message, "no memory for the request");
            return 0;
        }
        (*e)->SetByteArrayRegion(e, body, 0, (jsize)job->body_len, (const jbyte *)job->body);
        su_jni_void(j, out, "write", "([B)V", body);
        su_jni_void(j, out, "close", "()V");
        (*e)->DeleteLocalRef(e, body);
    }
    code = su_jni_int(j, c, "getResponseCode", "()I");
    length = su_jni_long(j, c, "getContentLengthLong", "()J");
    su_jni_text(j, su_jni_object(j, c, "getContentType", "()Ljava/lang/String;"), type, sizeof type);
    su_jni_text(j, su_jni_object(j, c, "getHeaderField", "(Ljava/lang/String;)Ljava/lang/String;", su_jni_string(j, "ETag")),
                etag, sizeof etag);
    if (j->failed) {
        return failed(job, j);
    }
    if (code <= 0) {
        snprintf(job->result.message, sizeof job->result.message, "the answer is not HTTP");
        return 0;
    }
    if (strcmp(job->method, "HEAD") == 0) {
        length = 0;
    }
    if (!su_http_on_answer(job, (uint32_t)code, length > 0 ? (uint64_t)length : 0u, type, etag)) {
        return 0;
    }
    in = su_jni_object(j, c, code >= 400 ? "getErrorStream" : "getInputStream", "()Ljava/io/InputStream;");
    if (j->failed) {
        return failed(job, j);
    }
    if (in == NULL) {
        return 1; /* an error without a body */
    }
    buf = (*e)->NewByteArray(e, (jsize)SU_HTTP_CHUNK);
    if (buf == NULL) {
        (*e)->ExceptionClear(e);
        snprintf(job->result.message, sizeof job->result.message, "no memory for the answer");
        return 0;
    }
    for (;;) {
        const jint got = su_jni_int(j, in, "read", "([B)I", buf);
        jbyte *p;
        int ok;
        if (j->failed) {
            (void)failed(job, j);
            break;
        }
        if (got < 0) {
            whole = 1;
            break;
        }
        p = (*e)->GetByteArrayElements(e, buf, NULL);
        if (p == NULL) {
            (*e)->ExceptionClear(e);
            snprintf(job->result.message, sizeof job->result.message, "no memory for the answer");
            break;
        }
        ok = su_http_on_data(job, p, (size_t)got);
        (*e)->ReleaseByteArrayElements(e, buf, p, JNI_ABORT);
        if (!ok) {
            break;
        }
    }
    su_jni_void(j, in, "close", "()V");
    (void)su_jni_failed(j);
    return whole;
}

int su_http_backend_run(SuHttpJob *job) {
    SuJni j;
    jobject url, c, shared = NULL;
    int whole = 0;
    if (!su_jni_begin(&j)) {
        snprintf(job->result.message, sizeof job->result.message, "the app is not running");
        return 0;
    }
    url = su_jni_new(&j, "java/net/URL", "(Ljava/lang/String;)V", su_jni_string(&j, job->url));
    c = su_jni_object(&j, url, "openConnection", "()Ljava/net/URLConnection;");
    if (j.failed || c == NULL || (shared = (*j.env)->NewGlobalRef(j.env, c)) == NULL) {
        (void)failed(job, &j);
        su_jni_end(&j);
        return 0;
    }
    if (!su_http_offer(job, shared)) {
        (*j.env)->DeleteGlobalRef(j.env, shared);
    } else {
        whole = exchange(job, &j, c);
        if (su_http_take_back(job)) {
            if (!whole) { /* else the connection is kept for the next request */
                su_jni_void(&j, c, "disconnect", "()V");
                (void)su_jni_failed(&j);
            }
            (*j.env)->DeleteGlobalRef(j.env, shared);
        }
    }
    su_jni_end(&j);
    return whole;
}

#else
typedef int su_http_android_is_android_only;
#endif
