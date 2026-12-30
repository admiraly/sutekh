/* See su_jni.h. */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#include "su_jni.h"

#if defined(__ANDROID__)

#include <dlfcn.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

void *su_jni_sdl(const char *symbol) {
    /* The activity has loaded it already; this only counts a reference. It is never unloaded. */
    void *lib = dlopen("libSDL3.so", RTLD_NOW | RTLD_LOCAL);
    return lib != NULL ? dlsym(lib, symbol) : NULL;
}

int su_jni_begin(SuJni *j) {
    void *(*get_env)(void) = NULL;
    void *(*get_activity)(void) = NULL;
    memset(j, 0, sizeof *j);
    *(void **)&get_env = su_jni_sdl("SDL_GetAndroidJNIEnv");
    *(void **)&get_activity = su_jni_sdl("SDL_GetAndroidActivity");
    if (get_env == NULL || get_activity == NULL) {
        return 0;
    }
    j->env = get_env();
    if (j->env == NULL || (*j->env)->PushLocalFrame(j->env, 64) != 0) {
        return 0;
    }
    j->activity = get_activity();
    if (j->activity == NULL) {
        (void)(*j->env)->PopLocalFrame(j->env, NULL);
        return 0;
    }
    return 1;
}

void su_jni_end(SuJni *j) {
    if ((*j->env)->ExceptionCheck(j->env)) {
        (*j->env)->ExceptionClear(j->env);
    }
    (void)(*j->env)->PopLocalFrame(j->env, NULL);
}

static void miss(SuJni *j, const char *what) {
    JNIEnv *e = j->env;
    if ((*e)->ExceptionCheck(e)) {
        jthrowable t = (*e)->ExceptionOccurred(e);
        (*e)->ExceptionClear(e);
        if (!j->failed && t != NULL) {
            jclass c = (*e)->GetObjectClass(e, t);
            jmethodID m = (*e)->GetMethodID(e, c, "toString", "()Ljava/lang/String;");
            jstring s = m != NULL ? (jstring)(*e)->CallObjectMethod(e, t, m) : NULL;
            const char *p = NULL;
            if ((*e)->ExceptionCheck(e)) {
                (*e)->ExceptionClear(e);
            } else if (s != NULL) {
                p = (*e)->GetStringUTFChars(e, s, NULL);
            }
            snprintf(j->error, sizeof j->error, "%s", p != NULL ? p : what);
            if (p != NULL) {
                (*e)->ReleaseStringUTFChars(e, s, p);
            }
        }
    } else if (!j->failed) {
        snprintf(j->error, sizeof j->error, "%s", what);
    }
    j->failed = 1;
}

int su_jni_failed(SuJni *j) {
    const int f = j->failed;
    j->failed = 0;
    return f;
}

static jmethodID method(SuJni *j, jobject o, const char *name, const char *sig) {
    jclass c;
    jmethodID m;
    if (j->failed) {
        return NULL;
    }
    if (o == NULL) {
        miss(j, name);
        return NULL;
    }
    c = (*j->env)->GetObjectClass(j->env, o);
    m = (*j->env)->GetMethodID(j->env, c, name, sig);
    (*j->env)->DeleteLocalRef(j->env, c);
    if (m == NULL) {
        miss(j, name);
    }
    return m;
}

#define CALLER(type, fname, Call)                                                  \
    type fname(SuJni *j, jobject o, const char *name, const char *sig, ...) {      \
        jmethodID m = method(j, o, name, sig);                                     \
        type r = 0;                                                                \
        va_list ap;                                                                \
        if (m == NULL) {                                                           \
            return 0;                                                              \
        }                                                                          \
        va_start(ap, sig);                                                         \
        r = (*j->env)->Call(j->env, o, m, ap);                                     \
        va_end(ap);                                                                \
        if ((*j->env)->ExceptionCheck(j->env)) {                                   \
            miss(j, name);                                                         \
            r = 0;                                                                 \
        }                                                                          \
        return r;                                                                  \
    }

CALLER(jobject, su_jni_object, CallObjectMethodV)
CALLER(jint, su_jni_int, CallIntMethodV)
CALLER(jlong, su_jni_long, CallLongMethodV)
CALLER(jboolean, su_jni_bool, CallBooleanMethodV)
CALLER(jfloat, su_jni_float, CallFloatMethodV)

void su_jni_void(SuJni *j, jobject o, const char *name, const char *sig, ...) {
    jmethodID m = method(j, o, name, sig);
    va_list ap;
    if (m == NULL) {
        return;
    }
    va_start(ap, sig);
    (*j->env)->CallVoidMethodV(j->env, o, m, ap);
    va_end(ap);
    if ((*j->env)->ExceptionCheck(j->env)) {
        miss(j, name);
    }
}

jobject su_jni_new(SuJni *j, const char *class_name, const char *sig, ...) {
    jclass c;
    jmethodID m;
    jobject o = NULL;
    va_list ap;
    if (j->failed) {
        return NULL;
    }
    c = (*j->env)->FindClass(j->env, class_name);
    m = c != NULL ? (*j->env)->GetMethodID(j->env, c, "<init>", sig) : NULL;
    if (m != NULL) {
        va_start(ap, sig);
        o = (*j->env)->NewObjectV(j->env, c, m, ap);
        va_end(ap);
    }
    if (o == NULL || (*j->env)->ExceptionCheck(j->env)) {
        miss(j, class_name);
        return NULL;
    }
    return o;
}

jstring su_jni_string(SuJni *j, const char *ascii) {
    jstring s;
    if (j->failed) {
        return NULL;
    }
    s = (*j->env)->NewStringUTF(j->env, ascii);
    if (s == NULL) {
        miss(j, "no memory for a string");
    }
    return s;
}

void su_jni_text(SuJni *j, jobject string, char *out, size_t cap) {
    const char *p;
    out[0] = '\0';
    if (j->failed || string == NULL) {
        return;
    }
    p = (*j->env)->GetStringUTFChars(j->env, string, NULL);
    if (p == NULL) {
        miss(j, "no memory for a string");
        return;
    }
    snprintf(out, cap, "%s", p);
    (*j->env)->ReleaseStringUTFChars(j->env, string, p);
}

#else
typedef int su_jni_is_android_only;
#endif
