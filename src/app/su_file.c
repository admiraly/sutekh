/* See su_file.h. */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#include "su_file.h"

#include <errno.h>
#include <string.h>

#if defined(_WIN32)
#include <io.h>
#include <windows.h>

#define PATH_WCHARS 1024

static int widen(const char *path, wchar_t out[PATH_WCHARS]) {
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, out, PATH_WCHARS) > 0;
}

FILE *su_file_open(const char *path, const char *mode) {
    wchar_t w[PATH_WCHARS], m[8];
    size_t i;
    if (!widen(path, w)) {
        return NULL;
    }
    for (i = 0; mode[i] != '\0' && i < 7u; i++) {
        m[i] = (wchar_t)mode[i];
    }
    m[i] = L'\0';
    return _wfopen(w, m);
}

int su_file_size(const char *path, uint64_t *size) {
    wchar_t w[PATH_WCHARS];
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!widen(path, w) || !GetFileAttributesExW(w, GetFileExInfoStandard, &a) ||
        (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0u) {
        return -1;
    }
    *size = ((uint64_t)a.nFileSizeHigh << 32) | a.nFileSizeLow;
    return 0;
}

int su_file_commit(FILE *f) {
    const int bad = ferror(f) != 0 || fflush(f) != 0 || _commit(_fileno(f)) != 0;
    return fclose(f) != 0 || bad ? -1 : 0;
}

int su_file_replace(const char *from, const char *to) {
    wchar_t a[PATH_WCHARS], b[PATH_WCHARS];
    if (!widen(from, a) || !widen(to, b)) {
        return -1;
    }
    return MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) ? 0 : -1;
}

int su_file_remove(const char *path) {
    wchar_t w[PATH_WCHARS];
    DWORD e;
    if (!widen(path, w)) {
        return -1;
    }
    if (DeleteFileW(w)) {
        return 0;
    }
    e = GetLastError();
    return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND ? 0 : -1;
}

static int make_one(const char *path) {
    wchar_t w[PATH_WCHARS];
    DWORD a;
    if (!widen(path, w)) {
        return -1;
    }
    if (CreateDirectoryW(w, NULL)) {
        return 0;
    }
    a = GetFileAttributesW(w); /* also for "C:" and a parent this user may not write to */
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) != 0u ? 0 : -1;
}
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

FILE *su_file_open(const char *path, const char *mode) {
    const int update = strchr(mode, '+') != NULL;
    FILE *f;
    int flags, fd;
    if (mode[0] == 'r') {
        flags = update ? O_RDWR : O_RDONLY;
    } else {
        flags = (update ? O_RDWR : O_WRONLY) | O_CREAT | (mode[0] == 'a' ? O_APPEND : O_TRUNC);
    }
    fd = open(path, flags | O_CLOEXEC, 0600);
    if (fd < 0) {
        return NULL;
    }
    f = fdopen(fd, mode);
    if (f == NULL) {
        (void)close(fd);
    }
    return f;
}

int su_file_size(const char *path, uint64_t *size) {
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
        return -1;
    }
    *size = (uint64_t)st.st_size;
    return 0;
}

int su_file_commit(FILE *f) {
    const int bad = ferror(f) != 0 || fflush(f) != 0 || fsync(fileno(f)) != 0;
    return fclose(f) != 0 || bad ? -1 : 0;
}

int su_file_replace(const char *from, const char *to) {
    char dir[4096];
    const char *slash = strrchr(to, '/');
    size_t n = slash == NULL ? 0u : (size_t)(slash - to);
    int fd;
    if (n >= sizeof dir || rename(from, to) != 0) {
        return -1;
    }
    memcpy(dir, to, n);
    dir[n] = '\0';
    fd = open(slash == NULL ? "." : n == 0u ? "/" : dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd >= 0) {
        (void)fsync(fd); /* some file systems do not support it on directories; the new file itself is safe */
        (void)close(fd);
    }
    return 0;
}

int su_file_remove(const char *path) {
    return unlink(path) == 0 || errno == ENOENT ? 0 : -1;
}

static int make_one(const char *path) {
    struct stat st;
    if (mkdir(path, 0700) == 0) {
        return 0;
    }
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode) ? 0 : -1;
}
#endif

int su_dir_make(const char *path) {
    char p[4096];
    size_t i, n = strlen(path);
    if (n == 0u || n >= sizeof p) {
        return -1;
    }
    memcpy(p, path, n + 1u);
    for (i = 1; i < n; i++) {
        if (p[i] == '/' && p[i - 1u] != '/' && p[i - 1u] != ':') {
            p[i] = '\0';
            if (make_one(p) != 0) {
                return -1;
            }
            p[i] = '/';
        }
    }
    return p[n - 1u] == '/' ? 0 : make_one(p);
}
