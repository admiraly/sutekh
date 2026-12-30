/* sutekh/http.h on Windows: WinHTTP, synchronous, one session per request. */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#include "su_http_int.h"

#if defined(_WIN32)

#include <stdlib.h>
#include <windows.h>

#include <winhttp.h>

int su_http_backend_check(char message[256]) {
    (void)message;
    return 1;
}

/* WinHTTP ends a running call when its request handle is closed on another thread. */
void su_http_backend_break(SuHttpJob *job) {
    (void)WinHttpCloseHandle((HINTERNET)job->native);
    job->native = NULL;
}

static int failed(SuHttpJob *job, const char *what) {
    const DWORD e = GetLastError();
    const char *why = e == ERROR_WINHTTP_NAME_NOT_RESOLVED    ? "the server's name was not found"
                      : e == ERROR_WINHTTP_CANNOT_CONNECT     ? "no connection to the server"
                      : e == ERROR_WINHTTP_TIMEOUT            ? "the server did not answer in time"
                      : e == ERROR_WINHTTP_CONNECTION_ERROR   ? "the connection broke"
                      : e == ERROR_WINHTTP_SECURE_FAILURE     ? "the server's certificate is not valid"
                      : e == ERROR_WINHTTP_REDIRECT_FAILED    ? "a redirect was refused"
                      : e == ERROR_WINHTTP_INVALID_SERVER_RESPONSE ? "the answer is not HTTP"
                                                              : what;
    snprintf(job->result.message, sizeof job->result.message, "%s (Windows error %lu)", why, (unsigned long)e);
    return 0;
}

static int widen(const char *s, wchar_t *out, int cap) {
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, out, cap) > 0;
}

static void header_text(HINTERNET req, DWORD which, char *out, int cap) {
    wchar_t w[512];
    DWORD size = sizeof w;
    out[0] = '\0';
    if (WinHttpQueryHeaders(req, which, WINHTTP_HEADER_NAME_BY_INDEX, w, &size, WINHTTP_NO_HEADER_INDEX) &&
        WideCharToMultiByte(CP_UTF8, 0, w, -1, out, cap, NULL, NULL) <= 0) {
        out[0] = '\0';
    }
}

static int add_header(HINTERNET req, const char *name, const char *value) {
    wchar_t w[4096 + 64 + 8];
    char line[4096 + 64 + 8];
    const int n = snprintf(line, sizeof line, "%s: %s", name, value);
    return n > 0 && (size_t)n < sizeof line && widen(line, w, (int)(sizeof w / sizeof w[0])) &&
           WinHttpAddRequestHeaders(req, w, (DWORD)-1L, WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
}

static int exchange(SuHttpJob *job, HINTERNET req) {
    char type[96], etag[96], length[32];
    uint8_t *buf;
    DWORD code = 0, size = sizeof code;
    DWORD no_downgrade = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    DWORD off = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
    uint32_t i;
    int whole = 0;
    (void)WinHttpSetOption(req, WINHTTP_OPTION_REDIRECT_POLICY, &no_downgrade, sizeof no_downgrade);
    (void)WinHttpSetOption(req, WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof off);
    for (i = 0; i < job->header_count; i++) {
        if (!add_header(req, job->header_names[i], job->header_values[i])) {
            return failed(job, "a header was refused");
        }
    }
    if (job->resume_from != 0u) {
        char range[48];
        snprintf(range, sizeof range, "bytes=%llu-", (unsigned long long)job->resume_from);
        if (!add_header(req, "Range", range)) {
            return failed(job, "a header was refused");
        }
    }
    if (!WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, job->body_len != 0u ? job->body : WINHTTP_NO_REQUEST_DATA,
                            (DWORD)job->body_len, (DWORD)job->body_len, 0)) {
        return failed(job, "the request could not be sent");
    }
    if (!WinHttpReceiveResponse(req, NULL) ||
        !WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code,
                             &size, WINHTTP_NO_HEADER_INDEX)) {
        return failed(job, "no answer");
    }
    header_text(req, WINHTTP_QUERY_CONTENT_TYPE, type, (int)sizeof type);
    header_text(req, WINHTTP_QUERY_ETAG, etag, (int)sizeof etag);
    header_text(req, WINHTTP_QUERY_CONTENT_LENGTH, length, (int)sizeof length);
    if (!su_http_on_answer(job, (uint32_t)code, strtoull(length, NULL, 10), type, etag)) {
        return 0;
    }
    buf = malloc(SU_HTTP_CHUNK);
    if (buf == NULL) {
        snprintf(job->result.message, sizeof job->result.message, "no memory");
        return 0;
    }
    for (;;) {
        DWORD got = 0;
        if (!WinHttpReadData(req, buf, SU_HTTP_CHUNK, &got)) {
            (void)failed(job, "the connection broke");
            break;
        }
        if (got == 0u) {
            whole = 1;
            break;
        }
        if (!su_http_on_data(job, buf, got)) {
            break;
        }
    }
    free(buf);
    return whole;
}

int su_http_backend_run(SuHttpJob *job) {
    wchar_t url[SU_HTTP_MAX_URL + 1u], host[256], method[8];
    URL_COMPONENTS u;
    HINTERNET session = NULL, conn = NULL, req = NULL;
    const int ms = (int)job->timeout_ms;
    int whole = 0;
    ZeroMemory(&u, sizeof u);
    u.dwStructSize = sizeof u;
    u.lpszHostName = host;
    u.dwHostNameLength = 256;
    u.dwUrlPathLength = (DWORD)-1L; /* points into url, the query included */
    u.dwExtraInfoLength = (DWORD)-1L;
    if (!widen(job->url, url, (int)SU_HTTP_MAX_URL + 1) || !widen(job->method, method, 8) || !WinHttpCrackUrl(url, 0, 0, &u)) {
        return failed(job, "the URL is not valid");
    }
    session = WinHttpOpen(L"Sutekh", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (session != NULL && WinHttpSetTimeouts(session, ms, ms, ms, ms)) {
        conn = WinHttpConnect(session, host, u.nPort, 0);
    }
    if (conn != NULL) {
        wchar_t *hash = wcschr(url, L'#');
        if (hash != NULL) {
            *hash = L'\0'; /* the fragment is the browser's */
        }
        req = WinHttpOpenRequest(conn, method, u.dwUrlPathLength + u.dwExtraInfoLength != 0u && u.lpszUrlPath[0] == L'/'
                                                   ? u.lpszUrlPath : L"/",
                                 NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                 u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0u);
    }
    if (req == NULL) {
        (void)failed(job, "the request could not be made");
    } else if (!su_http_offer(job, req)) {
        (void)WinHttpCloseHandle(req);
    } else {
        whole = exchange(job, req);
        if (su_http_take_back(job)) {
            (void)WinHttpCloseHandle(req);
        }
    }
    if (conn != NULL) {
        (void)WinHttpCloseHandle(conn);
    }
    if (session != NULL) {
        (void)WinHttpCloseHandle(session);
    }
    return whole;
}

#else
typedef int su_http_windows_is_windows_only;
#endif
