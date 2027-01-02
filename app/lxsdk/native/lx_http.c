/* Requests over connections that stay open: by libcurl on macOS and Linux, and by WinHTTP on Windows, which has a curl.exe but no libcurl. */
#define _GNU_SOURCE /* strdup, strsep and nanosleep on Linux; harmless elsewhere */
#include "lx_http.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* A connection nobody used for so long is not taken again: a computer that slept, or changed its network, may not hear that it is dead. */
#define KEEP_SECONDS 60

int lx_text_add(struct lx_text *t, const void *p, size_t n) {
    if (t->n + n + 1 > t->cap) {
        size_t cap = 2 * (t->n + n) + 1024;
        char *q = realloc(t->p, cap);
        if (!q) return -1;
        t->p = q;
        t->cap = cap;
    }
    memcpy(t->p + t->n, p, n);
    t->n += n;
    t->p[t->n] = 0;
    return 0;
}

void lx_answer_free(struct lx_answer *a) {
    free(a->head.p);
    free(a->body.p);
    memset(a, 0, sizeof *a);
}

/* Whether the user told curl something in the environment or in a .curlrc, mostly a proxy. Only curl itself follows all of it. */
static int curl_is_set_up(void) {
    static const char *const names[] = {"http_proxy", "https_proxy", "HTTPS_PROXY", "all_proxy", "ALL_PROXY", "CURL_HOME", "CURL_CA_BUNDLE", "SSL_CERT_FILE", "SSL_CERT_DIR"};
    static const char *const files[][2] = {{"HOME", ".curlrc"}, {"HOME", ".config/curlrc"}, {"XDG_CONFIG_HOME", "curlrc"}, {"XDG_CONFIG_HOME", ".curlrc"},
                                           {"HOME", "_curlrc"}, {"USERPROFILE", ".curlrc"}, {"USERPROFILE", "_curlrc"}, {"APPDATA", ".curlrc"}, {"APPDATA", "_curlrc"}};
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        const char *v = getenv(names[i]);
        if (v && *v) return 1;
    }
    for (size_t i = 0; i < sizeof files / sizeof *files; i++) {
        const char *dir = getenv(files[i][0]);
        char path[1024];
        if (!dir || !*dir || snprintf(path, sizeof path, "%s/%s", dir, files[i][1]) >= (int)sizeof path) continue;
        FILE *f = fopen(path, "rb");
        if (!f) continue;
        fclose(f);
        return 1;
    }
    return 0;
}

#if defined(_WIN32)
#include <windows.h>
#include <winhttp.h>

/* One session has the open connections of all requests. It is made anew when it was not used for KEEP_SECONDS. */
static SRWLOCK session_lock = SRWLOCK_INIT;
static HINTERNET session;
static int session_users;
static ULONGLONG session_used;

/* A request on its way, as WinHTTP's threads see it. */
struct call {
    HANDLE ready;  /* its step is done, or failed with `error` */
    HANDLE closed; /* WinHTTP has let go of it */
    DWORD error;
    DWORD got; /* bytes read */
};

static void CALLBACK call_said(HINTERNET h, DWORD_PTR context, DWORD what, LPVOID info, DWORD len) {
    (void)h;
    struct call *c = (struct call *)context;
    if (!c) return;
    if (what == WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING) {
        SetEvent(c->closed); /* the last word: c is gone after it */
        return;
    }
    if (what == WINHTTP_CALLBACK_STATUS_REQUEST_ERROR) c->error = ((WINHTTP_ASYNC_RESULT *)info)->dwError;
    else if (what == WINHTTP_CALLBACK_STATUS_READ_COMPLETE) c->got = len;
    else if (what != WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE && what != WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE) return;
    SetEvent(c->ready);
}

/* Waits for the step begun last. Returns 0 when it is done, else a Windows error. */
static DWORD call_step(struct call *c, ULONGLONG end, _Atomic int *stop) {
    while (WaitForSingleObject(c->ready, 50) == WAIT_TIMEOUT) {
        if (*stop) return ERROR_CANCELLED;
        if (GetTickCount64() > end) return ERROR_WINHTTP_TIMEOUT;
    }
    return c->error;
}

static HINTERNET session_take(void) {
    AcquireSRWLockExclusive(&session_lock);
    if (session && !session_users && GetTickCount64() - session_used > KEEP_SECONDS * 1000) {
        WinHttpCloseHandle(session);
        session = NULL;
    }
    if (!session) {
        /* No proxy of the system: curl does not ask for it either. */
        session = WinHttpOpen(NULL, WINHTTP_ACCESS_TYPE_NO_PROXY, NULL, NULL, WINHTTP_FLAG_ASYNC);
        DWORD tls = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3, tls12 = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
        BOOL yes = TRUE;
        /* Without the first option (Windows 10 before 1903) a broken IPv6 holds up every new connection, and curl has its own way around that. */
        if (session && (!WinHttpSetOption(session, WINHTTP_OPTION_IPV6_FAST_FALLBACK, &yes, sizeof yes) ||
                        (!WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS, &tls, sizeof tls) && !WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS, &tls12, sizeof tls12)) ||
                        WinHttpSetStatusCallback(session, call_said, WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS | WINHTTP_CALLBACK_FLAG_HANDLES, 0) == WINHTTP_INVALID_STATUS_CALLBACK)) {
            WinHttpCloseHandle(session);
            session = NULL;
        }
    }
    if (session) session_users++;
    HINTERNET s = session;
    ReleaseSRWLockExclusive(&session_lock);
    return s;
}

static void session_give(void) {
    AcquireSRWLockExclusive(&session_lock);
    session_users--;
    session_used = GetTickCount64();
    ReleaseSRWLockExclusive(&session_lock);
}

/* Whether WinHTTP sends this address as curl does: nothing in it that curl changes (a fragment, dots in the path, a login) or that is not ASCII. */
static int plain_url(const char *url) {
    size_t scheme = strncmp(url, "http://", 7) == 0 ? 7 : strncmp(url, "https://", 8) == 0 ? 8 : 0;
    if (!scheme) return 0;
    size_t host = strcspn(url + scheme, "/?#@[\\");
    if (!host || (url[scheme + host] && url[scheme + host] != '/') || strstr(url + scheme, "/.")) return 0;
    for (const char *p = url; *p; p++)
        if (*p <= ' ' || *p > '~' || *p == '#') return 0;
    return 1;
}

static int is_name(const char *line, size_t n, const char *name) {
    return n == strlen(name) && _strnicmp(line, name, n) == 0;
}

/* The header lines of a request, with those curl adds by itself. Returns 0, or -1 for lines that WinHTTP would send in another way than curl. */
static int request_head(struct lx_text *to, const char *lines, int has_body) {
    static const char *const own[] = {"User-Agent: curl/8.16.0", "Accept: */*", "Content-Type: application/x-www-form-urlencoded"};
    int given[3] = {0, 0, !has_body};
    for (const char *p = lines; *p;) {
        const char *line = p;
        size_t len = strcspn(p, "\n");
        p += len + (p[len] == '\n');
        size_t name = strcspn(line, ":\n");
        if (*line == '@' || line[name] != ':') continue;
        for (size_t i = 0; i < len; i++)
            if ((line[i] < ' ' && line[i] != '\t') || line[i] > '~') return -1;
        if (is_name(line, name, "Content-Length") || is_name(line, name, "Transfer-Encoding") || is_name(line, name, "Expect")) return -1;
        for (int i = 0; i < 3; i++) given[i] |= is_name(line, name, i == 0 ? "User-Agent" : i == 1 ? "Accept" : "Content-Type");
        /* A name without a value takes the header away, as it does in curl. */
        if (name + 1 + strspn(line + name + 1, " \t") == len) continue;
        if (lx_text_add(to, line, len) != 0 || lx_text_add(to, "\r\n", 2) != 0) return -1;
    }
    for (int i = 0; i < 3; i++)
        if (!given[i] && (lx_text_add(to, own[i], strlen(own[i])) != 0 || lx_text_add(to, "\r\n", 2) != 0)) return -1;
    return 0;
}

/* A copy of ASCII text in Windows' wide letters; NULL when there is no memory. */
static wchar_t *wide(const char *s) {
    size_t n = strlen(s) + 1;
    wchar_t *w = malloc(n * sizeof *w);
    for (size_t i = 0; w && i < n; i++) w[i] = (wchar_t)s[i];
    return w;
}

/* The answer to the request r, which was made for c. Returns a Windows error, or ERROR_NOT_SUPPORTED for an answer that is left to curl. */
static DWORD ask(HINTERNET r, struct call *c, const char *body, int is_head, ULONGLONG start, int secs, _Atomic int *stop, struct lx_answer *to) {
    ULONGLONG end = start + (ULONGLONG)secs * 1000;
    DWORD len = (DWORD)strlen(body), err;
    if (!WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, len ? (LPVOID)body : WINHTTP_NO_REQUEST_DATA, len, len, (DWORD_PTR)c)) return GetLastError();
    /* On a network that lets nothing through, it is given up in time. */
    if ((err = call_step(c, secs < 10 ? end : start + 10000, stop)) != 0) return err;
    if (!WinHttpReceiveResponse(r, NULL)) return GetLastError();
    if ((err = call_step(c, end, stop)) != 0) return err;

    DWORD status = 0, size = sizeof status;
    if (!WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, NULL, &status, &size, NULL)) return GetLastError();
    /* shortcut: curl starts again for an answer that leads elsewhere, since it knows what to send there; upgrade when a platform's answers do. */
    size = 0;
    if (status / 100 == 3 && (WinHttpQueryHeaders(r, WINHTTP_QUERY_LOCATION, NULL, NULL, &size, NULL) || GetLastError() == ERROR_INSUFFICIENT_BUFFER)) return ERROR_NOT_SUPPORTED;
    to->status = (int)status;

    size = 0;
    WinHttpQueryHeaders(r, WINHTTP_QUERY_RAW_HEADERS_CRLF, NULL, NULL, &size, NULL);
    wchar_t *head = malloc(size + sizeof *head);
    if (!head || !WinHttpQueryHeaders(r, WINHTTP_QUERY_RAW_HEADERS_CRLF, NULL, head, &size, NULL)) {
        free(head);
        return ERROR_OUTOFMEMORY;
    }
    for (DWORD i = 0; i < size / sizeof *head && err == 0; i++) {
        /* Which bytes were behind a letter that is not ASCII is not to be seen here. */
        char b = (char)head[i];
        if (head[i] > '~' || lx_text_add(&to->head, &b, 1) != 0) err = ERROR_NOT_SUPPORTED;
    }
    free(head);
    if (err != 0 || is_head) return err;

    unsigned long long whole = 0;
    size = sizeof whole;
    BOOL said = WinHttpQueryHeaders(r, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER64, NULL, &whole, &size, NULL);
    if (said && whole > LX_BODY_MAX) return ERROR_FILE_TOO_LARGE;
    char part[16384];
    do {
        if (!WinHttpReadData(r, part, sizeof part, NULL)) return GetLastError();
        if ((err = call_step(c, end, stop)) != 0) return err;
        if (to->body.n + c->got > LX_BODY_MAX) return ERROR_FILE_TOO_LARGE;
        if (lx_text_add(&to->body, part, c->got) != 0) return ERROR_OUTOFMEMORY;
    } while (c->got);
    return said && to->body.n != whole ? ERROR_NOT_SUPPORTED : 0;
}

int lx_http(const char *url, const char *method, const char *headers, const char *body, int secs, _Atomic int *stop, struct lx_answer *to) {
    int is_head = strcmp(method, "HEAD") == 0;
    if (curl_is_set_up() || !plain_url(url) || (is_head && *body)) return LX_HTTP_CURL;
    ULONGLONG start = GetTickCount64();
    struct lx_text lines = {0};
    HINTERNET s = request_head(&lines, headers, *body != 0) == 0 ? session_take() : NULL;
    if (!s) {
        free(lines.p);
        return LX_HTTP_CURL;
    }
    DWORD err = ERROR_OUTOFMEMORY;
    wchar_t *w_url = wide(url), *w_method = wide(method), *w_lines = lines.p ? wide(lines.p) : NULL, host[256];
    struct call c = {CreateEventA(NULL, FALSE, FALSE, NULL), CreateEventA(NULL, FALSE, FALSE, NULL), 0, 0};
    HINTERNET con = NULL, r = NULL;
    URL_COMPONENTS u;
    memset(&u, 0, sizeof u);
    u.dwStructSize = sizeof u;
    u.lpszHostName = host;
    u.dwHostNameLength = sizeof host / sizeof *host;
    u.dwUrlPathLength = 1; /* it points into w_url, and goes on to its end */
    if (w_url && w_method && w_lines && c.ready && c.closed && WinHttpCrackUrl(w_url, 0, 0, &u)) con = WinHttpConnect(s, host, u.nPort, 0);
    if (con) r = WinHttpOpenRequest(con, w_method, u.lpszUrlPath, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                    WINHTTP_FLAG_ESCAPE_DISABLE | (u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0));
    DWORD_PTR context = (DWORD_PTR)&c;
    if (r && !WinHttpSetOption(r, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof context)) {
        WinHttpCloseHandle(r);
        r = NULL;
    }
    if (r) {
        /* What curl does not do stays off, and what it checks is checked: whether a certificate was called back. */
        DWORD off = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_AUTHENTICATION, on = WINHTTP_ENABLE_SSL_REVOCATION;
        if (WinHttpSetOption(r, WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof off) &&
            (u.nScheme != INTERNET_SCHEME_HTTPS || WinHttpSetOption(r, WINHTTP_OPTION_ENABLE_FEATURE, &on, sizeof on)) &&
            WinHttpSetTimeouts(r, 0, 10000, 60000, 60000) && WinHttpAddRequestHeaders(r, w_lines, (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD))
            err = ask(r, &c, body, is_head, start, secs, stop, to);
        WinHttpCloseHandle(r);
        WaitForSingleObject(c.closed, INFINITE);
    }
    if (con) WinHttpCloseHandle(con);
    session_give();
    if (c.ready) CloseHandle(c.ready);
    if (c.closed) CloseHandle(c.closed);
    free(w_url);
    free(w_method);
    free(w_lines);
    free(lines.p);
    if (err == 0) return 0;
    lx_answer_free(to);
    /* Anything else is asked once more, by curl: a connection the server closed just then is no error, and curl has the words for one that is. */
    return err == ERROR_CANCELLED ? 42 : err == ERROR_WINHTTP_TIMEOUT ? 28 : err == ERROR_FILE_TOO_LARGE ? 63 : LX_HTTP_CURL;
}

#else
#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <time.h>

/* libcurl as it was when the system was built: its numbers and functions do not change. It is opened while the program runs, since Linux has its
 * headers only where somebody put them, and a system without it still has curl. */
typedef struct {
    int msg;
    void *easy;
    union {
        void *other;
        int result;
    } data;
} curl_msg;
enum {
    MSG_DONE = 1,
    GLOBAL_ALL = 3,
    HTTP_AND_HTTPS = 3,
    INFO_STATUS = 0x200000 + 2,
    MULTI_MAXCONNECTS = 6,
    OPT_TIMEOUT = 13,
    OPT_NOBODY = 44,
    OPT_FOLLOWLOCATION = 52,
    OPT_MAXREDIRS = 68,
    OPT_CONNECTTIMEOUT = 78,
    OPT_NOSIGNAL = 99,
    OPT_MAXFILESIZE = 114,
    OPT_PROTOCOLS = 181,
    OPT_REDIR_PROTOCOLS = 182,
    OPT_TCP_KEEPALIVE = 213,
    OPT_WRITEDATA = 10001,
    OPT_URL = 10002,
    OPT_POSTFIELDS = 10015,
    OPT_USERAGENT = 10018,
    OPT_HTTPHEADER = 10023,
    OPT_HEADERDATA = 10029,
    OPT_CUSTOMREQUEST = 10036,
    OPT_WRITEFUNCTION = 20011,
    OPT_HEADERFUNCTION = 20079,
    OPT_SOCKOPTFUNCTION = 20148
};
static struct {
    int (*global_init)(long);
    char *(*version)(void);
    void *(*easy_init)(void);
    int (*easy_setopt)(void *, int, ...);
    int (*easy_getinfo)(void *, int, ...);
    void (*easy_cleanup)(void *);
    void *(*slist_append)(void *, const char *);
    void (*slist_free_all)(void *);
    void *(*multi_init)(void);
    int (*multi_setopt)(void *, int, ...);
    int (*multi_add_handle)(void *, void *);
    int (*multi_remove_handle)(void *, void *);
    int (*multi_perform)(void *, int *);
    int (*multi_wait)(void *, void *, unsigned, int, int *);
    curl_msg *(*multi_info_read)(void *, int *);
    int (*multi_cleanup)(void *);
} lib;
static int lib_there;
static char lib_agent[64]; /* the name curl gives itself to a server */
static pthread_once_t lib_once = PTHREAD_ONCE_INIT;

static void lib_open(void) {
#if defined(__APPLE__)
    void *so = dlopen("/usr/lib/libcurl.4.dylib", RTLD_NOW | RTLD_LOCAL);
#else
    void *so = dlopen("libcurl.so.4", RTLD_NOW | RTLD_LOCAL);
#endif
    static const struct { void *to; const char *name; } all[] = {
        {&lib.global_init, "curl_global_init"}, {&lib.version, "curl_version"}, {&lib.easy_init, "curl_easy_init"}, {&lib.easy_setopt, "curl_easy_setopt"},
        {&lib.easy_getinfo, "curl_easy_getinfo"}, {&lib.easy_cleanup, "curl_easy_cleanup"}, {&lib.slist_append, "curl_slist_append"},
        {&lib.slist_free_all, "curl_slist_free_all"}, {&lib.multi_init, "curl_multi_init"}, {&lib.multi_setopt, "curl_multi_setopt"},
        {&lib.multi_add_handle, "curl_multi_add_handle"}, {&lib.multi_remove_handle, "curl_multi_remove_handle"}, {&lib.multi_perform, "curl_multi_perform"},
        {&lib.multi_wait, "curl_multi_wait"}, {&lib.multi_info_read, "curl_multi_info_read"}, {&lib.multi_cleanup, "curl_multi_cleanup"}};
    for (size_t i = 0; so && i < sizeof all / sizeof *all; i++) {
        void *f = dlsym(so, all[i].name);
        if (!f) return;
        memcpy(all[i].to, &f, sizeof f);
    }
    char number[48];
    if (!so || lib.global_init(GLOBAL_ALL) != 0 || sscanf(lib.version(), "libcurl/%47s", number) != 1) return;
    snprintf(lib_agent, sizeof lib_agent, "curl/%s", number);
    lib_there = 1;
}

/* The open connections nobody uses just now: each is the one a libcurl handle keeps, to the server the handle talked to last. */
struct kept {
    void *multi;
    char server[256]; /* scheme, host and port, as they stand in the address */
    time_t used;      /* by the clock on the wall, which goes on while the computer sleeps */
};
static struct kept kept[6];
static pthread_mutex_t kept_lock = PTHREAD_MUTEX_INITIALIZER;

/* The connection to this server, or a handle without one. */
static struct kept kept_take(const char *url) {
    struct kept k = {0};
    const char *host = strstr(url, "://");
    host = host ? host + 3 : url;
    snprintf(k.server, sizeof k.server, "%.*s", (int)(host - url + strcspn(host, "/?#")), url);
    time_t now = time(NULL);
    void *old[6];
    int n = 0;
    pthread_mutex_lock(&kept_lock);
    for (int i = 0; i < 6; i++) {
        if (!kept[i].multi) continue;
        if (now - kept[i].used > KEEP_SECONDS || now < kept[i].used) old[n++] = kept[i].multi;
        else if (!k.multi && strcmp(kept[i].server, k.server) == 0) k.multi = kept[i].multi;
        else continue;
        kept[i].multi = NULL;
    }
    pthread_mutex_unlock(&kept_lock);
    while (n) lib.multi_cleanup(old[--n]);
    if (!k.multi && (k.multi = lib.multi_init())) lib.multi_setopt(k.multi, MULTI_MAXCONNECTS, 1L);
    return k;
}

/* Keeps it for the next request, in place of the one that was used longest ago. */
static void kept_give(struct kept k) {
    k.used = time(NULL);
    pthread_mutex_lock(&kept_lock);
    int at = 0;
    for (int i = 1; i < 6 && kept[at].multi; i++)
        if (!kept[i].multi || kept[i].used < kept[at].used) at = i;
    void *old = kept[at].multi;
    kept[at] = k;
    pthread_mutex_unlock(&kept_lock);
    if (old) lib.multi_cleanup(old);
}

static size_t on_head(char *p, size_t one, size_t n, void *to) {
    return lx_text_add(to, p, one * n) == 0 ? one * n : 0;
}

/* Too much ends the request with curl's 23, which lx_http makes its 63. */
static size_t on_body(char *p, size_t one, size_t n, void *to) {
    struct lx_text *t = to;
    return t->n + one * n <= LX_BODY_MAX && lx_text_add(t, p, one * n) == 0 ? one * n : 0;
}

/* A curl started for a song must not inherit the connection. */
static int on_socket(void *none, int fd, int purpose) {
    (void)none;
    (void)purpose;
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    return 0;
}

int lx_http(const char *url, const char *method, const char *headers, const char *body, int secs, _Atomic int *stop, struct lx_answer *to) {
    int is_head = strcmp(method, "HEAD") == 0;
    if (curl_is_set_up() || (is_head && *body)) return LX_HTTP_CURL;
    pthread_once(&lib_once, lib_open);
    if (!lib_there) return LX_HTTP_CURL;
    struct kept k = kept_take(url);
    void *e = k.multi ? lib.easy_init() : NULL;
    char *lines = e ? strdup(headers) : NULL;
    if (!lines) {
        if (e) lib.easy_cleanup(e);
        if (k.multi) lib.multi_cleanup(k.multi);
        return LX_HTTP_CURL;
    }
    void *list = NULL;
    for (char *p = lines, *line; (line = strsep(&p, "\n"));)
        if (*line && *line != '@') list = lib.slist_append(list, line);
    lib.easy_setopt(e, OPT_URL, url);
    lib.easy_setopt(e, OPT_PROTOCOLS, (long)HTTP_AND_HTTPS);
    lib.easy_setopt(e, OPT_REDIR_PROTOCOLS, (long)HTTP_AND_HTTPS);
    lib.easy_setopt(e, OPT_FOLLOWLOCATION, 1L);
    lib.easy_setopt(e, OPT_MAXREDIRS, 50L);
    lib.easy_setopt(e, OPT_TIMEOUT, (long)secs);
    lib.easy_setopt(e, OPT_CONNECTTIMEOUT, 10L); /* on a network that lets nothing through, the song is given up in time */
    lib.easy_setopt(e, OPT_MAXFILESIZE, (long)LX_BODY_MAX);
    lib.easy_setopt(e, OPT_TCP_KEEPALIVE, 1L);
    lib.easy_setopt(e, OPT_NOSIGNAL, 1L);
    lib.easy_setopt(e, OPT_USERAGENT, lib_agent);
    lib.easy_setopt(e, OPT_HTTPHEADER, list);
    lib.easy_setopt(e, OPT_SOCKOPTFUNCTION, on_socket);
    lib.easy_setopt(e, OPT_HEADERFUNCTION, on_head);
    lib.easy_setopt(e, OPT_HEADERDATA, &to->head);
    lib.easy_setopt(e, OPT_WRITEFUNCTION, on_body);
    lib.easy_setopt(e, OPT_WRITEDATA, &to->body);
    if (*body) lib.easy_setopt(e, OPT_POSTFIELDS, body);
    if (is_head) lib.easy_setopt(e, OPT_NOBODY, 1L);
    else lib.easy_setopt(e, OPT_CUSTOMREQUEST, method);

    int rc = lib.multi_add_handle(k.multi, e) == 0 ? 0 : 2, running = rc == 0;
    while (running) {
        int fds = 0;
        if (lib.multi_perform(k.multi, &running) != 0) rc = 2;
        else if (*stop) rc = 42;
        if (rc != 0 || !running) break;
        /* Without a connection to wait for, while the name is looked up, it returns at once. */
        lib.multi_wait(k.multi, NULL, 0, 50, &fds);
        if (!fds) nanosleep(&(struct timespec){0, 1000000}, NULL);
    }
    int left = 0;
    curl_msg *m = rc == 0 ? lib.multi_info_read(k.multi, &left) : NULL;
    if (m && m->msg == MSG_DONE) rc = m->data.result;
    long status = 0;
    lib.easy_getinfo(e, INFO_STATUS, &status);
    to->status = (int)status;
    lib.multi_remove_handle(k.multi, e);
    lib.easy_cleanup(e);
    lib.slist_free_all(list);
    free(lines);
    kept_give(k);
    if (rc != 0) lx_answer_free(to);
    return rc == 23 ? 63 : rc;
}
#endif
