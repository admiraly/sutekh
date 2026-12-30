/* Calls into the Android system through JNI, for su_app and su_http. Internal; Android only.
 *
 * A call is: su_jni_begin, any number of su_jni_*, su_jni_end. Every helper is a no-op returning 0 or NULL once an
 * exception was thrown or a class or method was missing, so a sequence is written straight and checked at its end with
 * su_jni_failed, which also clears the exception. */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#ifndef SUTEKH_APP_SU_JNI_H
#define SUTEKH_APP_SU_JNI_H
#if defined(__ANDROID__)

#include <jni.h>
#include <stddef.h>

typedef struct SuJni {
    JNIEnv *env;
    jobject activity;  /* the running SDLActivity (a Context) */
    int failed;
    char error[160];   /* the first failure: the exception's text, or what was missing */
} SuJni;

/* Attaches the calling thread if necessary (SDL detaches it when it ends). Returns 0 when there is no SDL or activity. */
int su_jni_begin(SuJni *j);
void su_jni_end(SuJni *j); /* releases every object of the sequence */
int su_jni_failed(SuJni *j); /* 1: something failed since begin or the previous call; clears it (error stays) */

/* Instance methods, looked up in the object's class; sig as javap -s prints it. */
jobject su_jni_object(SuJni *j, jobject o, const char *method, const char *sig, ...);
jint su_jni_int(SuJni *j, jobject o, const char *method, const char *sig, ...);
jlong su_jni_long(SuJni *j, jobject o, const char *method, const char *sig, ...);
jboolean su_jni_bool(SuJni *j, jobject o, const char *method, const char *sig, ...);
jfloat su_jni_float(SuJni *j, jobject o, const char *method, const char *sig, ...);
void su_jni_void(SuJni *j, jobject o, const char *method, const char *sig, ...);
/* A new object of a system class. */
jobject su_jni_new(SuJni *j, const char *class_name, const char *sig, ...);
jstring su_jni_string(SuJni *j, const char *ascii);
/* Copies a Java string (modified UTF-8), cut at the size of out; "" for NULL. */
void su_jni_text(SuJni *j, jobject string, char *out, size_t cap);
/* A symbol of the app's SDL library, or NULL. */
void *su_jni_sdl(const char *symbol);

#endif
#endif
