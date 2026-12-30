/* Files for su_app and su_http: UTF-8 paths on every platform, and durable replacement. Internal. */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#ifndef SUTEKH_APP_SU_FILE_H
#define SUTEKH_APP_SU_FILE_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

/* fopen; mode is a C mode of up to 3 characters. Files are created private to the user on POSIX (0600). */
FILE *su_file_open(const char *path, const char *mode);
/* Size of an existing regular file; returns 0 when it is one. */
int su_file_size(const char *path, uint64_t *size);
/* Flushes f to the storage device and closes it. Returns 0 only when every byte got there; f is closed either way. */
int su_file_commit(FILE *f);
/* Renames from over to (replacing it) in one step, and makes the renaming itself durable. 0 on success. */
int su_file_replace(const char *from, const char *to);
/* 0 on success or when there was no such file. */
int su_file_remove(const char *path);
/* Creates path and its missing parents, private to the user. 0 on success or when it exists. */
int su_dir_make(const char *path);

#endif
