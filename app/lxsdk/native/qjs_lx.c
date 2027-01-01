#define _GNU_SOURCE /* mkstemp, strdup, nanosleep and environ on Linux; harmless elsewhere */
#include "quickjs.h"
#include "lx_crypto.h"
#include "lx_inflate.h"
#include "lx_curl_config.h"

#include <stdint.h>

#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if defined(_WIN32)
#include <windows.h>
#define strdup _strdup
#else
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;
#endif

/* shortcut: lx.request runs curl on the job thread with the script's timeout (20 s by default, 60 s at most) as --max-time; the host keeps
 * no cookie jar and sets no proxy of its own. upgrade to libcurl or WinHTTP before a platform needs cookies or a proxy setting. */
/* shortcut: utils.crypto has MD5, AES, random bytes and RSA with no padding only; PKCS1 padding throws, upgrade when a source needs it.
 * lx.utils.zlib.deflate writes stored blocks: a valid zlib stream that inflate reads, but not compressed, so its bytes differ
 * from zlib's; upgrade when a script needs zlib's own output. */
/* shortcut: one background request runs at a time: a second is refused while the first runs, and once the first finishes
 * a new request replaces its answer if that answer was not taken yet; upgrade to a queue when the player needs several sources at once. */

/* One call into QuickJS runs at most this long before it is interrupted. */
#define DEADLINE_MS 30000
/* One job (a search, a link answer or a probe) may wait this long: two 20 s requests fit with slack. A script that never ends burns
 * this long before it is stopped, so it stays under the test harness's 60 s case limit. The clock is checked between jobs, so the
 * last request started can run past it. */
#define ANSWER_MS 45000

/* The host: `lx` as a source script expects it, timers the loop runs, and `lx.request` through `__http`. */
static const char *SHIM =
"globalThis.__inited = null;"
"globalThis.console = { log: function () {}, info: function () {}, warn: function () {}, error: function () {}, debug: function () {}, group: function () {}, groupEnd: function () {} };"
"globalThis.__handler = null;"
"globalThis.__result = null;"
"globalThis.__timers = []; globalThis.__tid = 0;"
"globalThis.setTimeout = function (fn, ms) {"
"  var id = ++globalThis.__tid;"
"  globalThis.__timers.push({ id: id, at: Date.now() + (Number(ms) || 0), fn: fn, args: Array.prototype.slice.call(arguments, 2) });"
"  return id;"
"};"
"globalThis.clearTimeout = function (id) { globalThis.__timers = globalThis.__timers.filter(function (t) { return t.id !== id; }); };"
"globalThis.__runDue = function () {"
"  var now = Date.now();"
"  var due = globalThis.__timers.filter(function (t) { return t.at <= now; }).sort(function (a, b) { return a.at - b.at; });"
"  globalThis.__timers = globalThis.__timers.filter(function (t) { return t.at > now; });"
"  due.forEach(function (t) { try { t.fn.apply(null, t.args); } catch (e) { globalThis.__timerError = String(e && e.message || e); } });"
"};"
"globalThis.__nextDelay = function () {"
"  if (!globalThis.__timers.length) return -1;"
"  return Math.max(0, Math.min.apply(null, globalThis.__timers.map(function (t) { return t.at; })) - Date.now());"
"};"
"globalThis.__deflateStored = function (b) {"
"  var u = new Uint8Array(lx.utils.buffer.from(b)), out = [120, 1], i = 0, a = 1, s = 0, n = u.length, len, last, k;"
"  do {"
"    len = Math.min(65535, n - i); last = i + len >= n ? 1 : 0;"
"    out.push(last, len & 255, len >> 8, ~len & 255, (~len >> 8) & 255);"
"    for (k = 0; k < len; k++) out.push(u[i + k]);"
"    i += len;"
"  } while (i < n);"
"  for (k = 0; k < n; k++) { a = (a + u[k]) % 65521; s = (s + a) % 65521; }"
"  out.push(s >> 8, s & 255, a >> 8, a & 255);"
"  return new Uint8Array(out);"
"};"
"globalThis.__rsaNoPad = function (msg, pem) {"
"  var der = function (b, p) {"
"    var len = b[p + 1], q = p + 2, i, v = 0;"
"    if (len & 128) { for (i = 0; i < (len & 127); i++) v = v * 256 + b[q + i]; q += len & 127; len = v; }"
"    return { from: q, to: q + len };"
"  };"
"  var big = function (u) { var s = '0x0'; for (var i = 0; i < u.length; i++) s += (u[i] < 16 ? '0' : '') + u[i].toString(16); return BigInt(s); };"
"  var body = String(pem).split('-----')[2].replace(/[^A-Za-z0-9+/=]/g, '');"
"  var key = new Uint8Array(__decode(body, 'base64'));"
"  var outer = der(key, 0), alg = der(key, outer.from), bits = der(key, alg.to), seq = der(key, bits.from + 1);"
"  var n = der(key, seq.from), e = der(key, n.to);"
"  var m = new Uint8Array(msg), N = big(key.subarray(n.from, n.to)), E = big(key.subarray(e.from, e.to)), M = big(m);"
"  var k = (N.toString(16).length + 1) >> 1;"
"  if (!(N > BigInt(0)) || !(E > BigInt(0)) || e.to > key.length) throw new Error('RSA: bad public key');"
"  if (M >= N || m.length > k) throw new Error('RSA: the message is longer than the key');"
"  var c = BigInt(1), b = M % N;"
"  for (var x = E; x > BigInt(0); x >>= BigInt(1)) { if (x & BigInt(1)) c = c * b % N; b = b * b % N; }"
"  var hex = c.toString(16);"
"  hex = '0'.repeat(2 * k - hex.length) + hex;"
"  var out = new Uint8Array(k);"
"  for (var j = 0; j < k; j++) out[j] = parseInt(hex.substr(2 * j, 2), 16);"
"  return out;"
"};"
/* An object as a form, with nested names as a[b]=1 and a[]=1, as LX's request layer (needle) writes it. */
"globalThis.__form = function (v, name) {"
"  if (name && (v === null || v === undefined)) return name + '=';"
"  if (Array.isArray(v)) return v.map(function (x) { return __form(x, name ? name + '[]' : ''); }).join('&');"
"  if (v && typeof v === 'object') return Object.keys(v).map(function (k) { var e = encodeURIComponent(k); return __form(v[k], name ? name + '[' + e + ']' : e); }).join('&');"
"  return name ? name + '=' + encodeURIComponent(String(v)) : String(v);"
"};"
"globalThis.lx = {"
"  version: '1.0.0', env: 'desktop',"
"  currentScriptInfo: { name: '', description: '', version: '', author: '', homepage: '', rawScript: '' },"
"  EVENT_NAMES: { request: 'request', inited: 'inited', updateAlert: 'updateAlert' },"
"  on: function (name, h) { if (name === 'request') globalThis.__handler = h; },"
"  send: function (name, data) { if (name === 'inited') globalThis.__inited = data; },"
"  request: function (url, options, cb) {"
"    var o = options || {}, names = Object.keys(o.headers || {}), method = String(o.method || 'GET').toUpperCase();"
"    var headers = names.map(function (k) { return k + ': ' + o.headers[k]; }).join('\\n');"
"    var json = !!o.body && names.some(function (k) { return k.toLowerCase() === 'content-type' && /json/i.test(o.headers[k]); });"
"    var body = o.body || o.form || o.formData || '';"
"    if (typeof body !== 'string') body = json ? JSON.stringify(body) : __form(body);"
"    if (method === 'GET' && body && !json) { url = String(url).replace(/\\?.*|$/, '') + '?' + body; body = ''; }"
"    var r = globalThis.__http(String(url), method, headers, body, Number(o.timeout) || 20000);"
"    if (!r.error) { try { r.body = JSON.parse(r.body); } catch (e) {} }"
"    setTimeout(function () {"
"      if (r.error) cb(new Error(r.error), null, null);"
"      else cb(null, { statusCode: r.status, headers: r.headers, bytes: r.bytes, body: r.body, raw: r.raw }, r.body);"
"    }, 0);"
"    return function () {};"
"  },"
"  utils: {"
"    buffer: {"
"      from: function (x, enc) { return typeof x === 'string' ? __decode(x, enc || 'utf8') : x; },"
"      bufToString: function (b, enc) { return __encode(b, enc || 'utf8'); }"
"    },"
"    crypto: {"
"      md5: function (s) { return __md5(s); },"
"      aesEncrypt: function (d, mode, key, iv) { return __aes(true, d, mode, key, iv === undefined ? '' : iv); },"
"      aesDecrypt: function (d, mode, key, iv) { return __aes(false, d, mode, key, iv === undefined ? '' : iv); },"
"      randomBytes: function (n) { return __random(n); },"
"      rsaEncrypt: function (b, key) { return __rsaNoPad(b, key); }"
"    },"
"    zlib: { inflate: function (b) { return new Promise(function (ok) { ok(__inflate(b, true)); }); }, deflate: function (b) { return new Promise(function (ok) { ok(__deflateStored(b)); }); } }"
"  }"
"};"
/* What LX tells a script about itself: its text, which some scripts check against a fingerprint, and the @name lines of its first comment. */
"globalThis.__about = function (raw) {"
"  var info = lx.currentScriptInfo, head = /^\\/\\*[\\S\\s]+?\\*\\//.exec(raw);"
"  (head ? head[0].split(/\\r?\\n/) : []).forEach(function (line) {"
"    var m = /^\\s?\\*\\s?@(name|description|version|author|homepage)\\s(.+)$/.exec(line);"
"    if (m) info[m[1]] = m[2].trim();"
"  });"
"  info.rawScript = raw;"
"};"
"globalThis.__start = function (req) {"
"  var p, id = globalThis.__cur = (globalThis.__cur || 0) + 1;"
"  globalThis.__result = null;"
"  try { p = globalThis.__handler({ action: 'musicUrl', source: req.source, info: { type: req.quality, musicInfo: req.musicInfo } }); }"
"  catch (e) { globalThis.__result = { ok: false, error: String(e && e.message || e) }; return; }"
"  Promise.resolve(p).then(function (v) { if (id === globalThis.__cur) globalThis.__result = { ok: true, value: v }; },"
"    function (e) { if (id === globalThis.__cur) globalThis.__result = { ok: false, error: String(e && e.message || e) }; });"
"};";

#ifdef _MSC_VER
#define JS_TLS __declspec(thread)
#else
#define JS_TLS _Thread_local
#endif

/* A line of requests: one runs on it at a time. What a play waits for goes on the first one, the words and the cover of its song on the second, and what
 * a page shows on the third, so that they come while a source still looks for its link.
 * shortcut: an answer over 8 MB of text is cut off, so a picture over 4 MB as hex shows none; upgrade when pictures stream to the app. */
struct line {
    _Atomic int stop; /* set by lx_job_stop: the request is no longer wanted, so its script and its curl end. Cleared when it has ended. */
    int busy;         /* a thread is running; cleared with `done`, under the same lock */
    int done;         /* the answer is ready */
    char *answer;     /* the answer, until the next start */
    char out[8 << 20];
};
static struct line lines[3];
/* The line of the request this thread runs. */
static JS_TLS struct line *here = &lines[0];
#define g_out (here->out)
/* What went wrong, for the thread it went wrong on. */
static JS_TLS char g_err[2048];

static long long mono_ms(void) {
#if defined(_WIN32)
    return (long long)GetTickCount64();
#else
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
#endif
}

static void sleep_ms(long long ms) {
#if defined(_WIN32)
    Sleep((DWORD)ms);
#else
    struct timespec ts = {ms / 1000, (ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
#endif
}

/* An empty temporary file; its path goes into path. Returns 0 on success. */
static int make_temp(char *path, size_t cap) {
#if defined(_WIN32)
    char dir[MAX_PATH];
    if (!GetTempPathA(MAX_PATH, dir)) return -1;
    return GetTempFileNameA(dir, "lxp", 0, path) ? 0 : -1;
#else
    snprintf(path, cap, "/tmp/lx-probe-XXXXXX");
    int fd = mkstemp(path);
    if (fd < 0) return -1;
    close(fd);
    return 0;
#endif
}

/* Deletes a file the SDK downloaded to its temporary folder. Returns 0 when it is gone. */
int lx_remove(const char *path) {
#if defined(_WIN32)
    return DeleteFileA(path) ? 0 : -1;
#else
    return unlink(path);
#endif
}

/* A new temporary file holding the curl config for a list of addresses, each followed by the file it goes to (address NUL file NUL ...), or
 * for one address alone. So curl can read a URL with -K and a login in it stays out of argv.
 * Its path goes into path, and the caller removes it. Returns 0 on success.
 * shortcut: a kill during a request leaves the file (mode 0600, with the login) in the temp folder, upgrade to `-K -` (curl reads the config from a pipe) once run_curl can pass a pipe on Windows too. */
static int url_config(char *path, size_t cap, const char *list, size_t len) {
    if (make_temp(path, cap) != 0) return -1;
    FILE *f = fopen(path, "wb");
    if (!f) {
        lx_remove(path);
        return -1;
    }
    int wrote = 0;
    for (const char *p = list, *end = list + len; p < end;) {
        const char *url = p;
        p += strlen(p) + 1;
        const char *file = p < end ? p : NULL;
        if (file) p += strlen(p) + 1;
        wrote |= lx_curl_config(f, url, file);
    }
    if (fclose(f) != 0 || wrote != 0) {
        lx_remove(path);
        return -1;
    }
    return 0;
}

/* The time (mono_ms) when the script running now is interrupted. Each call into QuickJS gets DEADLINE_MS, and a request restarts
 * it when its download ends, so a script that never returns fails instead of holding the job thread. */
/* Thread-local: each call sets it on the thread that runs the script, so two threads never reset each other's budget. */
static JS_TLS long long js_deadline;

/* On a thread that loads a script: set when that script is no longer wanted. NULL on the others, which end with their job. */
static JS_TLS _Atomic int *load_stop;

static _Atomic int *stop_flag(void) {
    return load_stop ? load_stop : &here->stop;
}

static int js_interrupted(JSContext *ctx, void *opaque) {
    (void)ctx;
    (void)opaque;
    return *stop_flag() || mono_ms() > js_deadline;
}

static JSValue eval_js(JSContext *ctx, const char *code, size_t len, const char *name) {
    js_deadline = mono_ms() + DEADLINE_MS;
    return JS_Eval(ctx, code, len, name, JS_EVAL_TYPE_GLOBAL);
}

/* Keeps the exception text of a failed script in g_err. */
static void take_exception(JSContext *ctx, const char *name) {
    JSValue e = JS_GetException(ctx);
    const char *s = JS_ToCString(ctx, e);
    snprintf(g_err, sizeof g_err, "%s: %s", name, s ? s : "(no message)");
    if (s) JS_FreeCString(ctx, s);
    JS_FreeValue(ctx, e);
}

/* Runs code; 0 on success, -1 with g_err set on an exception. */
static int run_js(JSContext *ctx, const char *code, size_t len, const char *name) {
    JSValue r = eval_js(ctx, code, len, name);
    if (JS_IsException(r)) {
        take_exception(ctx, name);
        return -1;
    }
    JS_FreeValue(ctx, r);
    return 0;
}

/* Writes {"ok":false,"error":msg} into g_out. Built here, not by the script: a context that cannot evaluate
 * anything any more still reports the failure it was given, instead of losing it. */
static void out_error(const char *msg) {
    size_t n = 0;
    const char *head = "{\"ok\":false,\"error\":\"";
    while (*head && n + 1 < sizeof g_out) g_out[n++] = *head++;
    /* Keeps 9 bytes free: a \u00XX escape takes 6, and the closing quote, brace and NUL take 3. */
    for (const unsigned char *s = (const unsigned char *)msg; *s && n + 9 < sizeof g_out; s++) {
        if (*s == '"' || *s == '\\') { g_out[n++] = '\\'; g_out[n++] = (char)*s; }
        else if (*s == '\n') { g_out[n++] = '\\'; g_out[n++] = 'n'; }
        else if (*s == '\r') { g_out[n++] = '\\'; g_out[n++] = 'r'; }
        else if (*s == '\t') { g_out[n++] = '\\'; g_out[n++] = 't'; }
        else if (*s < 0x20) n += (size_t)snprintf(g_out + n, sizeof g_out - n, "\\u%04x", *s);
        else g_out[n++] = (char)*s;
    }
    g_out[n++] = '"';
    g_out[n++] = '}';
    g_out[n] = 0;
}

/* Evaluates an expression and copies its string value into g_out. */
static void out_js(JSContext *ctx, const char *code) {
    JSValue v = eval_js(ctx, code, strlen(code), "<out>");
    if (JS_IsException(v)) {
        take_exception(ctx, "output");
        out_error(g_err);
        return;
    }
    const char *s = JS_ToCString(ctx, v);
    snprintf(g_out, sizeof g_out, "%s", s ? s : "null");
    if (s) JS_FreeCString(ctx, s);
    JS_FreeValue(ctx, v);
}

static int js_bool(JSContext *ctx, const char *code) {
    JSValue v = eval_js(ctx, code, strlen(code), "<check>");
    if (JS_IsException(v)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return 0;
    }
    int b = JS_ToBool(ctx, v);
    JS_FreeValue(ctx, v);
    return b;
}

static int64_t js_int(JSContext *ctx, const char *code) {
    int64_t x = -1;
    JSValue v = eval_js(ctx, code, strlen(code), "<check>");
    if (JS_IsException(v)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return -1;
    }
    JS_ToInt64(ctx, &x, v);
    JS_FreeValue(ctx, v);
    return x;
}

/* Runs the jobs that are ready (promise reactions) until `until`, counting network time too, so a chain of jobs that never ends stops there.
 * An exception in one job is kept in g_err and does not stop the rest. */
static void pump(JSRuntime *rt, JSContext *ctx, long long until) {
    for (;;) {
        JSContext *c1 = NULL;
        if (*stop_flag() || mono_ms() > until) return;
        js_deadline = mono_ms() + DEADLINE_MS;
        int e = JS_ExecutePendingJob(rt, &c1);
        if (e == 0) return;
        if (e < 0) take_exception(ctx, "job");
    }
}

/* Runs the event loop until `done` is true or the deadline passes. Timers run as they come due. Returns 1 when done. */
static int wait_for(JSRuntime *rt, JSContext *ctx, const char *done) {
    long long t0 = mono_ms();
    long long until = t0 + ANSWER_MS;
    for (;;) {
        pump(rt, ctx, until);
        if (js_bool(ctx, done)) return 1;
        js_bool(ctx, "(globalThis.__runDue(), true)");
        pump(rt, ctx, until);
        if (js_bool(ctx, done)) return 1;
        int64_t wait = js_int(ctx, "globalThis.__nextDelay()");
        if (wait < 0 || *stop_flag() || mono_ms() - t0 > ANSWER_MS) return 0;
        sleep_ms(wait < 20 ? wait : 20);
    }
}

static char *read_file(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = n > 0 ? malloc((size_t)n + 1) : NULL;
    if (!buf || fread(buf, 1, (size_t)n, f) != (size_t)n) {
        fclose(f);
        free(buf);
        return NULL;
    }
    buf[n] = 0;
    fclose(f);
    *len = (size_t)n;
    return buf;
}

#if defined(_WIN32)
/* Writes one argument quoted for the Windows command line (backslashes before a quote are doubled). Writes nothing when w
 * is NULL; returns the length. */
static size_t quote_arg(char *w, const char *arg) {
    size_t n = 0;
#define PUT(c) do { if (w) w[n] = (c); n++; } while (0)
    PUT('"');
    int bs = 0;
    for (const char *q = arg;; q++) {
        if (*q == '\\') {
            bs++;
            continue;
        }
        if (*q == '"') {
            for (int k = 0; k < 2 * bs + 1; k++) PUT('\\');
            PUT('"');
            bs = 0;
            continue;
        }
        if (*q == '\0') {
            for (int k = 0; k < 2 * bs; k++) PUT('\\');
            break;
        }
        for (int k = 0; k < bs; k++) PUT('\\');
        bs = 0;
        PUT(*q);
    }
    PUT('"');
#undef PUT
    return n;
}

/* Runs curl.exe with argv (no shell), in the folder dir if one is given. Its stdout is copied into out; the result is curl's exit code,
 * or -1. It is ended once stop is set. Its stdout is read after it has ended, so it must fit the pipe: only -w writes there, a few bytes. */
static int run_curl(char **argv, char *out, size_t cap, const char *dir, _Atomic int *stop) {
    /* The folder comes as UTF-8, and Windows takes it in the code page of this computer, as it does the temporary files. */
    wchar_t wide[MAX_PATH];
    char cwd[2 * MAX_PATH];
    if (dir && !(MultiByteToWideChar(CP_UTF8, 0, dir, -1, wide, MAX_PATH) && WideCharToMultiByte(CP_ACP, 0, wide, -1, cwd, sizeof cwd, NULL, NULL))) return -1;
    /* Windows' own curl, by its full path. Found by its name alone, one that lies in the folder of the song this app was opened with would
     * run in its place. A Windows that has none of its own still finds the user's. */
    char own[MAX_PATH + 16];
    UINT sys = GetSystemDirectoryA(own, MAX_PATH);
    strcpy(own + (sys < MAX_PATH ? sys : 0), "\\curl.exe");
    BOOL has_own = sys > 0 && sys < MAX_PATH && GetFileAttributesA(own) != INVALID_FILE_ATTRIBUTES;
    size_t len = 0;
    for (char **p = argv; *p; p++) len += quote_arg(NULL, *p) + 1;
    char *cmd = malloc(len + 1);
    if (!cmd) return -1;
    size_t at = 0;
    for (char **p = argv; *p; p++) {
        at += quote_arg(cmd + at, *p);
        cmd[at++] = ' ';
    }
    cmd[at ? at - 1 : 0] = 0;

    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
    HANDLE rd = NULL, wr = NULL;
    if (!CreatePipe(&rd, &wr, &sa, 0)) {
        free(cmd);
        return -1;
    }
    /* curl gets its stdout and nothing else. Without this list it would inherit every file and pipe this program has open at that moment:
     * the other job would wait for this curl as well, and could not delete its config file, with a login in it, while this curl runs. */
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(NULL, 1, 0, &size);
    STARTUPINFOEXA si;
    memset(&si, 0, sizeof si);
    si.StartupInfo.cb = sizeof si;
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdOutput = wr;
    si.lpAttributeList = malloc(size);
    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof pi);
    BOOL ok = si.lpAttributeList && InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &size);
    if (ok) {
        ok = UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &wr, sizeof wr, NULL, NULL) &&
             CreateProcessA(has_own ? own : NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, NULL, dir ? cwd : NULL,
                            &si.StartupInfo, &pi);
        DeleteProcThreadAttributeList(si.lpAttributeList);
    }
    free(si.lpAttributeList);
    CloseHandle(wr);
    free(cmd);
    if (!ok) {
        CloseHandle(rd);
        return -1;
    }
    while (WaitForSingleObject(pi.hProcess, 50) == WAIT_TIMEOUT)
        if (*stop) TerminateProcess(pi.hProcess, 1);
    size_t n = 0;
    DWORD got = 0;
    while (n + 1 < cap && ReadFile(rd, out + n, (DWORD)(cap - 1 - n), &got, NULL) && got > 0) n += got;
    out[n] = 0;
    CloseHandle(rd);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return (int)code;
}
#else
/* Held while a curl is started: one started by the other job in between would inherit the end this one writes its stdout to, and
 * keep it open, so this job would wait for that curl as well. */
static pthread_mutex_t spawn_lock = PTHREAD_MUTEX_INITIALIZER;

/* Runs `curl` with argv (no shell), in the folder dir if one is given. Its stdout is copied into out; the result is curl's exit code,
 * or -1. It is ended once stop is set. */
static int run_curl(char **argv, char *out, size_t cap, const char *dir, _Atomic int *stop) {
    int fds[2];
    pthread_mutex_lock(&spawn_lock);
    if (pipe(fds) != 0) {
        pthread_mutex_unlock(&spawn_lock);
        return -1;
    }
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, fds[1], 1);
    posix_spawn_file_actions_addclose(&fa, fds[0]);
    if (dir) posix_spawn_file_actions_addchdir_np(&fa, dir);
    pid_t pid;
    int rc = posix_spawnp(&pid, "curl", &fa, NULL, argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    close(fds[1]);
    pthread_mutex_unlock(&spawn_lock);
    if (rc != 0) {
        close(fds[0]);
        return -1;
    }
    struct pollfd end = {fds[0], POLLIN, 0};
    while (poll(&end, 1, 50) == 0)
        if (*stop) kill(pid, SIGKILL);
    size_t n = 0;
    ssize_t k;
    while (n + 1 < cap && (k = read(fds[0], out + n, cap - 1 - n)) > 0) n += (size_t)k;
    out[n] = 0;
    close(fds[0]);
    int st = 0;
    if (waitpid(pid, &st, 0) < 0) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

#endif

/* Reads the header lines curl dumped (all redirect hops; the last value of a name wins) into a JS object, names in lower case. */
static void add_headers(JSContext *ctx, JSValue obj, const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return;
    char line[8192];
    while (fgets(line, sizeof line, f)) {
        char *colon = strchr(line, ':');
        if (!colon) continue;
        *colon = 0;
        char *val = colon + 1;
        while (*val == ' ' || *val == '\t') val++;
        size_t vl = strlen(val);
        while (vl && (val[vl - 1] == '\n' || val[vl - 1] == '\r')) val[--vl] = 0;
        for (char *k = line; *k; k++) *k = (char)tolower((unsigned char)*k);
        JS_SetPropertyStr(ctx, obj, line, JS_NewString(ctx, val));
    }
    fclose(f);
}

/* The bytes of a JS string (UTF-8), an ArrayBuffer or a typed array, as a malloc'd copy; NULL when it is none of these. */
static uint8_t *js_bytes(JSContext *ctx, JSValueConst v, size_t *n) {
    if (JS_IsString(v)) {
        size_t len = 0;
        const char *str = JS_ToCStringLen(ctx, &len, v);
        if (!str) return NULL;
        uint8_t *c = malloc(len + 1);
        if (c) memcpy(c, str, len);
        JS_FreeCString(ctx, str);
        *n = len;
        return c;
    }
    size_t size = 0, off = 0, blen = 0;
    uint8_t *p = NULL;
    if (JS_IsArrayBuffer(v)) {
        p = JS_GetArrayBuffer(ctx, &size, v);
        off = 0;
        blen = size;
    } else {
        JSValue ab = JS_GetTypedArrayBuffer(ctx, v, &off, &blen, NULL);
        if (JS_IsException(ab)) {
            JS_FreeValue(ctx, JS_GetException(ctx));
            return NULL;
        }
        p = JS_GetArrayBuffer(ctx, &size, ab);
        JS_FreeValue(ctx, ab);
        if (!p || off + blen > size) return NULL;
    }
    if (!p) return NULL;
    uint8_t *c = malloc(blen + 1);
    if (c) memcpy(c, p + off, blen);
    *n = blen;
    return c;
}

static JSValue js_md5(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    (void)this_val;
    if (argc < 1) return JS_ThrowTypeError(ctx, "md5 needs data");
    size_t n = 0;
    uint8_t *b = js_bytes(ctx, argv[0], &n);
    if (!b) return JS_ThrowTypeError(ctx, "md5 needs a string or bytes");
    char hex[33];
    lx_md5_hex(b, n, hex);
    free(b);
    return JS_NewString(ctx, hex);
}

static JSValue js_sha1(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    (void)this_val;
    if (argc < 1) return JS_ThrowTypeError(ctx, "sha1 needs data");
    size_t n = 0;
    uint8_t *b = js_bytes(ctx, argv[0], &n);
    if (!b) return JS_ThrowTypeError(ctx, "sha1 needs a string or bytes");
    char hex[41];
    lx_sha1_hex(b, n, hex);
    free(b);
    return JS_NewString(ctx, hex);
}

/* __aes(encrypt, data, mode, key, iv): mode is "aes-128-ecb", "aes-192-cbc", ... as in Node's crypto. */
static JSValue js_aes(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    (void)this_val;
    if (argc < 5) return JS_ThrowTypeError(ctx, "aes needs encrypt, data, mode, key, iv");
    int enc = JS_ToBool(ctx, argv[0]);
    const char *mode = JS_ToCString(ctx, argv[2]);
    if (!mode) return JS_EXCEPTION;
    int keylen = 0, cbc = 0;
    if (!strcmp(mode, "aes-128-ecb")) keylen = 16;
    else if (!strcmp(mode, "aes-128-cbc")) keylen = 16, cbc = 1;
    else if (!strcmp(mode, "aes-192-ecb")) keylen = 24;
    else if (!strcmp(mode, "aes-192-cbc")) keylen = 24, cbc = 1;
    else if (!strcmp(mode, "aes-256-ecb")) keylen = 32;
    else if (!strcmp(mode, "aes-256-cbc")) keylen = 32, cbc = 1;
    JS_FreeCString(ctx, mode);
    if (!keylen) return JS_ThrowTypeError(ctx, "unsupported cipher mode");

    size_t n = 0, kn = 0, ivn = 0;
    uint8_t *data = js_bytes(ctx, argv[1], &n);
    uint8_t *key = js_bytes(ctx, argv[3], &kn);
    uint8_t *iv = js_bytes(ctx, argv[4], &ivn);
    JSValue result = JS_UNDEFINED;
    if (!data || !key || !iv) {
        result = JS_ThrowTypeError(ctx, "aes needs string or bytes for data, key and iv");
    } else if ((int)kn != keylen) {
        result = JS_ThrowRangeError(ctx, "Invalid key length");
    } else if (cbc && ivn != 16) {
        result = JS_ThrowRangeError(ctx, "Invalid IV length");
    } else {
        uint8_t *out = NULL;
        size_t outn = 0;
        int rc = enc ? lx_aes_encrypt(data, n, cbc, key, kn, iv, ivn, &out, &outn)
                     : lx_aes_decrypt(data, n, cbc, key, kn, iv, ivn, &out, &outn);
        if (rc != 0) {
            result = JS_ThrowInternalError(ctx, enc ? "AES encryption failed" : "bad decrypt");
        } else {
            result = JS_NewUint8ArrayCopy(ctx, out, outn);
            free(out);
        }
    }
    free(data);
    free(key);
    free(iv);
    return result;
}

static JSValue js_random(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    (void)this_val;
    int64_t n = 0;
    if (argc < 1 || JS_ToInt64(ctx, &n, argv[0]) || n < 0 || n > (1 << 20)) return JS_ThrowRangeError(ctx, "randomBytes size");
    uint8_t *b = malloc(n ? (size_t)n : 1);
    if (!b) return JS_ThrowInternalError(ctx, "out of memory");
    if (lx_random(b, (size_t)n) != 0) {
        free(b);
        return JS_ThrowInternalError(ctx, "no random source");
    }
    JSValue v = JS_NewUint8ArrayCopy(ctx, b, (size_t)n);
    free(b);
    return v;
}

/* __inflate(bytes, zlib): the decompressed bytes, as a Uint8Array. zlib false = raw DEFLATE. */
static JSValue js_inflate(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    (void)this_val;
    if (argc < 2) return JS_ThrowTypeError(ctx, "inflate needs data and a format");
    size_t n = 0;
    uint8_t *b = js_bytes(ctx, argv[0], &n);
    if (!b) return JS_ThrowTypeError(ctx, "inflate needs bytes");
    int zlib = JS_ToBool(ctx, argv[1]);
    uint8_t *out = NULL;
    size_t outn = 0;
    int rc = lx_inflate(b, n, zlib, &out, &outn);
    free(b);
    if (rc != 0) return JS_ThrowInternalError(ctx, "invalid compressed data");
    JSValue v = JS_NewUint8ArrayCopy(ctx, out, outn);
    free(out);
    return v;
}

static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

/* __encode(bytes, enc): "hex", "base64", or else UTF-8 text. */
static JSValue js_encode(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    (void)this_val;
    if (argc < 2) return JS_ThrowTypeError(ctx, "encode needs bytes and an encoding");
    size_t n = 0;
    uint8_t *b = js_bytes(ctx, argv[0], &n);
    if (!b) return JS_ThrowTypeError(ctx, "encode needs bytes");
    const char *enc = JS_ToCString(ctx, argv[1]);
    JSValue out;
    if (enc && !strcmp(enc, "hex")) {
        char *h = malloc(2 * n + 1);
        for (size_t i = 0; h && i < n; i++) {
            static const char d[] = "0123456789abcdef";
            h[2 * i] = d[b[i] >> 4];
            h[2 * i + 1] = d[b[i] & 15];
        }
        if (h) h[2 * n] = 0;
        out = h ? JS_NewStringLen(ctx, h, 2 * n) : JS_ThrowInternalError(ctx, "out of memory");
        free(h);
    } else if (enc && !strcmp(enc, "base64")) {
        size_t cap = 4 * ((n + 2) / 3) + 1;
        char *o = malloc(cap);
        size_t k = 0;
        for (size_t i = 0; o && i < n; i += 3) {
            uint32_t v = (uint32_t)b[i] << 16;
            if (i + 1 < n) v |= (uint32_t)b[i + 1] << 8;
            if (i + 2 < n) v |= b[i + 2];
            o[k++] = B64[(v >> 18) & 63];
            o[k++] = B64[(v >> 12) & 63];
            o[k++] = i + 1 < n ? B64[(v >> 6) & 63] : '=';
            o[k++] = i + 2 < n ? B64[v & 63] : '=';
        }
        if (o) o[k] = 0;
        out = o ? JS_NewStringLen(ctx, o, k) : JS_ThrowInternalError(ctx, "out of memory");
        free(o);
    } else {
        out = JS_NewStringLen(ctx, (const char *)b, n);
    }
    if (enc) JS_FreeCString(ctx, enc);
    free(b);
    return out;
}

/* __decode(text, enc): "hex", "base64", or else the UTF-8 bytes of the text. Returns a Uint8Array. */
static JSValue js_decode(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    (void)this_val;
    if (argc < 2) return JS_ThrowTypeError(ctx, "decode needs text and an encoding");
    size_t n = 0;
    const char *t = JS_ToCStringLen(ctx, &n, argv[0]);
    if (!t) return JS_EXCEPTION;
    const char *enc = JS_ToCString(ctx, argv[1]);
    uint8_t *o = malloc(n + 1);
    size_t k = 0;
    JSValue out;
    if (o && enc && !strcmp(enc, "hex")) {
        for (size_t i = 0; i + 1 < n; i += 2) {
            unsigned v;
            if (sscanf(t + i, "%2x", &v) != 1) break;
            o[k++] = (uint8_t)v;
        }
    } else if (o && enc && !strcmp(enc, "base64")) {
        uint32_t acc = 0;
        int bits = 0;
        for (size_t i = 0; i < n; i++) {
            const char *p = strchr(B64, t[i]);
            if (!p || !t[i]) continue; /* skips padding, spaces and line breaks */
            acc = (acc << 6) | (uint32_t)(p - B64);
            bits += 6;
            if (bits >= 8) {
                bits -= 8;
                o[k++] = (uint8_t)((acc >> bits) & 0xFF);
            }
        }
    } else if (o) {
        memcpy(o, t, n);
        k = n;
    }
    out = o ? JS_NewUint8ArrayCopy(ctx, o, k) : JS_ThrowInternalError(ctx, "out of memory");
    free(o);
    if (enc) JS_FreeCString(ctx, enc);
    JS_FreeCString(ctx, t);
    return out;
}

/* __http(url, method, headersText, body, timeoutMs) -> {status, body} or {error}. headersText is "Name: value" lines. */
/* The URL for the trace, with its login (user:password@) replaced by ***. */
static void trace_url(const char *url, char *out, size_t n) {
    const char *scheme = url ? strstr(url, "://") : NULL;
    const char *at = scheme ? strchr(scheme + 3, '@') : NULL;
    const char *slash = scheme ? strchr(scheme + 3, '/') : NULL;
    if (!at || (slash && slash < at)) snprintf(out, n, "%s", url ? url : "");
    else snprintf(out, n, "%.*s***%s", (int)(scheme + 3 - url), url, at);
}

static JSValue js_http(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    (void)this_val;
    (void)argc;
    JSValue res = JS_NewObject(ctx);
    const char *url = JS_ToCString(ctx, argv[0]);
    const char *method = JS_ToCString(ctx, argv[1]);
    const char *headers = JS_ToCString(ctx, argv[2]);
    const char *body = JS_ToCString(ctx, argv[3]);
    /* Nothing else is asked while this runs, so a script gets a minute at most, as in LX. To curl a time of 0 would be no limit at all. */
    double ms = 0;
    JS_ToFloat64(ctx, &ms, argv[4]);
    char secs[32];
    snprintf(secs, sizeof secs, "%d", !(ms > 0) ? 20 : ms > 60000 ? 60 : (int)ceil(ms / 1000));

    char tmpl[512], hdr[512];
    int made_body = make_temp(tmpl, sizeof tmpl) == 0;
    int made_hdr = made_body && make_temp(hdr, sizeof hdr) == 0;
    int made = made_body && made_hdr;
    char cfg[512] = "";
    int made_cfg = made && url_config(cfg, sizeof cfg, url ? url : "", url ? strlen(url) + 1 : 1) == 0;
    char *hcopy = strdup(headers ? headers : "");
    char *argvc[64];
    int n = 0;
    argvc[n++] = "curl";
    argvc[n++] = "-sS";
    argvc[n++] = "-g"; /* brackets and braces in an address are sent as they are, not read as a list of addresses */
    argvc[n++] = "-L";
    argvc[n++] = "--max-time";
    argvc[n++] = secs;
    argvc[n++] = "--connect-timeout"; /* on a network that lets nothing through, the song is given up in time */
    argvc[n++] = "10";
    argvc[n++] = "--max-filesize"; /* 64 MB: the whole answer is read into memory */
    argvc[n++] = "67108864";
    /* HEAD must be sent with -I: with -X HEAD curl keeps waiting for a body that never comes. */
    if (method && strcmp(method, "HEAD") == 0) {
        argvc[n++] = "-I";
    } else {
        argvc[n++] = "-X";
        argvc[n++] = (char *)(method ? method : "GET");
    }
    for (char *p = hcopy; p && *p && n < 52;) {
        char *nl = strchr(p, '\n');
        if (nl) *nl = 0;
        /* curl reads a header that starts with @ from the file it names. */
        if (*p && *p != '@') {
            argvc[n++] = "-H";
            argvc[n++] = p;
        }
        p = nl ? nl + 1 : NULL;
    }
    if (body && *body) {
        argvc[n++] = "--data-raw";
        argvc[n++] = (char *)body;
    }
    argvc[n++] = "-D";
    argvc[n++] = hdr;
    argvc[n++] = "-o";
    argvc[n++] = tmpl;
    argvc[n++] = "-w";
    argvc[n++] = "%{http_code}";
    argvc[n++] = "-K";
    argvc[n++] = cfg;
    argvc[n] = NULL;

    char code[64] = "";
    char *data_for_trace = NULL;
    size_t body_len_trace = 0;
    int rc = !made_cfg ? -1 : run_curl(argvc, code, sizeof code, NULL, stop_flag());
    if (rc == 0) {
        size_t len = 0;
        /* With -I, curl writes the headers into the output file too; a HEAD has no body, so it is not read. */
        int is_head = method && strcmp(method, "HEAD") == 0;
        char *data = is_head ? NULL : read_file(tmpl, &len);
        data_for_trace = data;
        body_len_trace = len;
        JSValue headers = JS_NewObject(ctx);
        add_headers(ctx, headers, hdr);
        JS_SetPropertyStr(ctx, res, "status", JS_NewInt32(ctx, atoi(code)));
        JS_SetPropertyStr(ctx, res, "headers", headers);
        JS_SetPropertyStr(ctx, res, "bytes", JS_NewInt32(ctx, (int)(data ? len : 0)));
        JS_SetPropertyStr(ctx, res, "body", JS_NewStringLen(ctx, data ? data : "", data ? len : 0));
        JS_SetPropertyStr(ctx, res, "raw", JS_NewUint8ArrayCopy(ctx, (const uint8_t *)(data ? data : ""), data ? len : 0));
        /* Kept until the trace has read it; freeing here made the trace read freed memory. */
    } else {
        char msg[96];
        snprintf(msg, sizeof msg, "curl exit %d", rc);
        JS_SetPropertyStr(ctx, res, "error", JS_NewString(ctx, msg));
    }
    if (getenv("LX_TRACE")) {
        char shown[1024];
        trace_url(url, shown, sizeof shown);
        if (rc == 0) {
            fprintf(stderr, "[http] %s %s -> %s\n", method ? method : "GET", shown, code);
            FILE *hf = fopen(hdr, "rb");
            char hl[512];
            while (hf && fgets(hl, sizeof hl, hf)) fprintf(stderr, "[http]   %s", hl);
            if (hf) fclose(hf);
            if (data_for_trace && getenv("LX_TRACE_BODY")) {
                FILE *bf = fopen(getenv("LX_TRACE_BODY"), "wb");
                if (bf) {
                    fwrite(data_for_trace, 1, body_len_trace, bf);
                    fclose(bf);
                }
            }
            if (data_for_trace) {
                fprintf(stderr, "[http]   body: %zu bytes, first:", body_len_trace);
                for (size_t i = 0; i < 8 && i < body_len_trace; i++) fprintf(stderr, " %02x", (unsigned char)data_for_trace[i]);
                fprintf(stderr, "\n");
            }
        }
        else fprintf(stderr, "[http] %s %s -> curl exit %d\n", method ? method : "GET", shown, rc);
    }
    free(data_for_trace);
    if (made_body) lx_remove(tmpl);
    if (made_hdr) lx_remove(hdr);
    if (made_cfg) lx_remove(cfg);
    free(hcopy);
    if (url) JS_FreeCString(ctx, url);
    if (method) JS_FreeCString(ctx, method);
    if (headers) JS_FreeCString(ctx, headers);
    if (body) JS_FreeCString(ctx, body);
    js_deadline = mono_ms() + DEADLINE_MS;
    return res;
}

static JSContext *new_host(JSRuntime **rt_out) {
    JSRuntime *rt = JS_NewRuntime();
    JS_SetMemoryLimit(rt, 512u << 20); /* a script that takes ever more would else take the memory of the whole computer */
    JS_SetInterruptHandler(rt, js_interrupted, NULL);
    JSContext *ctx = JS_NewContext(rt);
    JSValue g = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, g, "__http", JS_NewCFunction(ctx, js_http, "__http", 5));
    JS_SetPropertyStr(ctx, g, "__md5", JS_NewCFunction(ctx, js_md5, "__md5", 1));
    JS_SetPropertyStr(ctx, g, "__sha1", JS_NewCFunction(ctx, js_sha1, "__sha1", 1));
    JS_SetPropertyStr(ctx, g, "__inflate", JS_NewCFunction(ctx, js_inflate, "__inflate", 2));
    JS_SetPropertyStr(ctx, g, "__aes", JS_NewCFunction(ctx, js_aes, "__aes", 5));
    JS_SetPropertyStr(ctx, g, "__random", JS_NewCFunction(ctx, js_random, "__random", 1));
    JS_SetPropertyStr(ctx, g, "__encode", JS_NewCFunction(ctx, js_encode, "__encode", 2));
    JS_SetPropertyStr(ctx, g, "__decode", JS_NewCFunction(ctx, js_decode, "__decode", 2));
    JS_FreeValue(ctx, g);
    *rt_out = rt;
    return ctx;
}

/* Loads the shim and the script, and waits until it has declared its platforms: some scripts ask their server first. A script that
 * declares nothing and waits for nothing returns at once. Returns 0 when both ran, else -1 with g_err set. */
static int load_script(JSRuntime *rt, JSContext *ctx, const char *path) {
    if (run_js(ctx, SHIM, strlen(SHIM), "<shim>") != 0) return -1;
    size_t n = 0;
    char *src = read_file(path, &n);
    if (!src) {
        snprintf(g_err, sizeof g_err, "cannot read %s", path);
        return -1;
    }
    JSValue g = JS_GetGlobalObject(ctx), about = JS_GetPropertyStr(ctx, g, "__about"), raw = JS_NewStringLen(ctx, src, n);
    JS_FreeValue(ctx, JS_Call(ctx, about, g, 1, &raw));
    JS_FreeValue(ctx, raw);
    JS_FreeValue(ctx, about);
    JS_FreeValue(ctx, g);
    int rc = run_js(ctx, src, n, path);
    free(src);
    if (rc == 0) wait_for(rt, ctx, "globalThis.__inited !== null");
    return rc;
}

/* ---- background requests -----------------------------------------------------
 * The window thread starts a request, polls it on a timer and takes the answer. The request runs on its own thread, one on each line. */
#if defined(_WIN32)
/* An SRWLOCK has a static initialiser; a CRITICAL_SECTION needs InitializeCriticalSection before its first use. */
static SRWLOCK job_lock = SRWLOCK_INIT;
#define JOB_LOCK() AcquireSRWLockExclusive(&job_lock)
#define JOB_UNLOCK() ReleaseSRWLockExclusive(&job_lock)
#else
static pthread_mutex_t job_lock = PTHREAD_MUTEX_INITIALIZER;
#define JOB_LOCK() pthread_mutex_lock(&job_lock)
#define JOB_UNLOCK() pthread_mutex_unlock(&job_lock)
#endif

struct job {
    void (*run)(struct job *);
    int op;
    struct line *line;
    char *a;
    char *b;
    size_t len; /* of b, when it is a list of pictures or a song */
    struct song *song;
    struct script *script;
};

static void job_free(struct job *j) {
    free(j->a);
    free(j->b);
    free(j);
}

#if defined(_WIN32)
static DWORD WINAPI job_main(LPVOID arg) {
    struct job *j = (struct job *)arg;
    j->run(j);
    job_free(j);
    return 0;
}
#else
static void *job_main(void *arg) {
    struct job *j = (struct job *)arg;
    j->run(j);
    job_free(j);
    return NULL;
}
#endif

/* Runs j on a thread of its own, which frees it. Returns 0 when it started. */
static int job_thread(struct job *j) {
#if defined(_WIN32)
    HANDLE t = CreateThread(NULL, 0, job_main, j, 0, NULL);
    if (!t) return -1;
    CloseHandle(t);
#else
    /* QuickJS stops a script at 1 MB of stack, and a macOS thread has 512 KB unless asked for more. */
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 8 << 20);
    pthread_t t;
    int failed = pthread_create(&t, &attr, job_main, j);
    pthread_attr_destroy(&attr);
    if (failed) return -1;
    pthread_detach(t);
#endif
    return 0;
}

/* ---- source scripts ----------------------------------------------------------
 * A script is loaded on a thread of its own, which can begin before a song needs it (lx_script_load), and goes on when the request that waits for
 * it ends. It is kept for the requests that follow.
 * shortcut: three scripts are kept, and another one takes the place of the one that was used longest ago; upgrade when someone plays from more. */
struct script {
    char *path;       /* NULL in a free place, and once nobody wants the script any more */
    JSRuntime *rt;    /* they are its thread's own while it loads, and the request's while that uses them */
    JSContext *ctx;
    int loading;
    int in_use;
    int failed;       /* it did not load, as `why` says */
    int ready;        /* it has declared its platforms */
    _Atomic int stop; /* ends its loading */
    long long used;
    char why[sizeof g_err];
};
static struct script scripts[3];

/* Takes a script out of its place, with the lock held. One that is at work leaves as soon as its thread, or the request, is done. */
static void script_drop(struct script *s) {
    free(s->path);
    s->path = NULL;
    if (s->loading) s->stop = 1;
    if (s->loading || s->in_use) return;
    if (s->ctx) JS_FreeContext(s->ctx);
    if (s->rt) JS_FreeRuntime(s->rt);
    s->ctx = NULL;
    s->rt = NULL;
}

static struct script *script_kept(const char *path) {
    for (int i = 0; i < 3; i++)
        if (scripts[i].path && strcmp(scripts[i].path, path) == 0) return &scripts[i];
    return NULL;
}

static void script_run(struct job *j) {
    struct script *s = j->script;
    load_stop = &s->stop;
    JSRuntime *rt = NULL;
    JSContext *ctx = new_host(&rt);
    int rc = load_script(rt, ctx, j->a);
    int ready = rc == 0 && js_bool(ctx, "globalThis.__inited !== null");
    JOB_LOCK();
    s->rt = rt;
    s->ctx = ctx;
    s->loading = 0;
    s->failed = rc != 0;
    s->ready = ready;
    snprintf(s->why, sizeof s->why, "%s", g_err);
    if (!s->path) script_drop(s);
    JOB_UNLOCK();
}

/* Starts loading the script at path, with the lock held: in a free place, or with `push` in that of the script used longest ago. NULL when there is
 * no place, or no thread for it. */
static struct script *script_start(const char *path, int push) {
    struct script *s = NULL;
    for (int i = 0; i < 3; i++) {
        struct script *x = &scripts[i];
        if (x->loading || x->in_use || (x->path && !push)) continue;
        if (!s || (s->path && (!x->path || x->used < s->used))) s = x;
    }
    struct job *j = s ? calloc(1, sizeof *j) : NULL;
    if (!j) return NULL;
    script_drop(s);
    j->run = script_run;
    j->script = s;
    j->a = strdup(path);
    s->path = strdup(path);
    s->stop = 0;
    s->failed = 0;
    s->loading = 1;
    s->used = mono_ms();
    if (j->a && s->path && job_thread(j) == 0) return s;
    job_free(j);
    s->loading = 0;
    script_drop(s);
    return NULL;
}

/* Loads the script at path ahead of its first request, unless it is there already. It takes the place of no other script. */
void lx_script_load(const char *path) {
    JOB_LOCK();
    if (!script_kept(path)) script_start(path, 0);
    JOB_UNLOCK();
}

/* The file at `from` now is the one at `to`: the script loaded from it answers for `to`, in place of the one that did. */
void lx_script_moved(const char *from, const char *to) {
    JOB_LOCK();
    struct script *old = script_kept(to), *s = script_kept(from);
    if (old) script_drop(old);
    if (s) {
        free(s->path);
        s->path = strdup(to);
        if (!s->path) script_drop(s);
    }
    JOB_UNLOCK();
}

/* Ends the loading of all scripts. Returns 1 while one of their threads still runs. */
int32_t lx_scripts_end(void) {
    int on = 0;
    JOB_LOCK();
    for (int i = 0; i < 3; i++) {
        if (scripts[i].loading) scripts[i].stop = on = 1;
    }
    JOB_UNLOCK();
    return on;
}

/* Whether the request running now still waits for its script, which takes longer to load than to answer. */
static _Atomic int loading;

int32_t lx_loading(void) {
    return loading;
}

/* The script at path for the request running now, until script_done: the kept one when reuse is set, else a new one. NULL with g_err set when it does
 * not load, or the request is stopped. One that did not load before is tried again, and so is one that declared nothing: its server may not have been
 * there when it asked. */
static struct script *script_at(const char *path, int reuse) {
    JOB_LOCK();
    struct script *s = script_kept(path);
    if (s && (!reuse || (!s->loading && !s->ready))) script_drop(s);
    for (;;) {
        s = script_kept(path);
        if (!s) s = script_start(path, 1);
        if (s && !s->loading) break;
        loading = 1;
        JOB_UNLOCK();
        if (here->stop) {
            loading = 0;
            snprintf(g_err, sizeof g_err, "stopped");
            return NULL;
        }
        sleep_ms(10);
        JOB_LOCK();
    }
    loading = 0;
    if (s->failed) {
        snprintf(g_err, sizeof g_err, "%s", s->why);
        script_drop(s);
        s = NULL;
    } else {
        s->in_use = 1;
        s->used = mono_ms();
        JS_UpdateStackTop(s->rt); /* each job has its own thread, and QuickJS measures its stack use from this address */
    }
    JOB_UNLOCK();
    return s;
}

/* The request is done with the script. One that was stopped halfway is loaded again at once, for the next song. */
static void script_done(struct script *s) {
    JOB_LOCK();
    s->in_use = 0;
    char *path = here->stop && s->path ? strdup(s->path) : NULL;
    if (here->stop || !s->path) script_drop(s);
    if (path) script_start(path, 0);
    JOB_UNLOCK();
    free(path);
}

/* The SDK bundle, compiled in from resources/lx-sdk.js by sdk/build.mjs (native/lx_sdk_bundle.c). */
extern const unsigned char lx_sdk_bundle[];
extern const size_t lx_sdk_bundle_len;

/* Handshake only. Prints {"ok":true,"value":{"inited":...,"handler":...}}: what the script sent on `inited`, and whether its request
 * handler is registered; or {"ok":false,"error":...}. The script is loaded fresh and kept for the requests that follow. */
const char *lx_probe(const char *script_path) {
    g_out[0] = 0;
    g_err[0] = 0;
    struct script *s = script_at(script_path, 0);
    if (!s) {
        out_error(g_err);
    } else {
        out_js(s->ctx, "JSON.stringify({ok: true, value: {inited: globalThis.__inited, handler: typeof globalThis.__handler}})");
        script_done(s);
    }
    return g_out;
}

/* Calls the script's musicUrl for one song. `request_json` is {"source", "quality", "musicInfo"}.
 * Prints {"ok":true,"value":...} with the script's answer, or {"ok":false,"error":...}. */
static const char *lx_resolve(const char *script_path, const char *request_json) {
    g_out[0] = 0;
    g_err[0] = 0;
    struct script *s = script_at(script_path, 1);
    if (!s) {
        out_error(g_err);
        return g_out;
    }
    JSContext *ctx = s->ctx;
    char *call = malloc(strlen(request_json) + 128);
    if (js_bool(ctx, "typeof globalThis.__handler === 'function'") == 0) {
        out_error("the script did not register a request handler");
        goto done;
    }
    if (!call) {
        out_error("out of memory");
        goto done;
    }
    sprintf(call, "globalThis.__req = (%s); __start(globalThis.__req); 0", request_json);
    if (run_js(ctx, call, strlen(call), "<request>") != 0) {
        out_error(g_err);
    } else if (!wait_for(s->rt, ctx, "globalThis.__result !== null")) {
        out_error("no answer from the script before the deadline");
    } else {
        out_js(ctx, "JSON.stringify(globalThis.__result)");
    }
done:
    free(call);
    script_done(s);
    return g_out;
}

/* Calls one function of the compiled-in LX platform SDK. call_json is
 * {"module":"kw.musicSearch","method":"search","args":[...]}. Prints {"ok":true,"value":...} or {"ok":false,"error":...}. */
const char *lx_sdk(const char *call_json) {
    g_out[0] = 0;
    g_err[0] = 0;
    JSRuntime *rt = NULL;
    JSContext *ctx = new_host(&rt);
    if (run_js(ctx, SHIM, strlen(SHIM), "<shim>") != 0 ||
        run_js(ctx, (const char *)lx_sdk_bundle, (size_t)lx_sdk_bundle_len, "<lx-sdk>") != 0) {
        out_error(g_err);
        goto done;
    }
    pump(rt, ctx, mono_ms() + DEADLINE_MS);
    char *call = malloc(strlen(call_json) + 128);
    if (!call) {
        out_error("out of memory");
        goto done;
    }
    sprintf(call, "globalThis.__sdkCall(%s); 0", call_json);
    if (run_js(ctx, call, strlen(call), "<call>") != 0) {
        free(call);
        out_error(g_err);
        goto done;
    }
    free(call);
    if (!wait_for(rt, ctx, "globalThis.__sdkResult !== null")) {
        out_error("no answer from the SDK before the deadline");
    } else {
        out_js(ctx, "JSON.stringify(globalThis.__sdkResult)");
    }
done:
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    return g_out;
}

/* The file of the download running now on the first line ("" when there is none) and the file of its headers, and what is known of its bytes: how many have come,
 * and how many it has. Under the lock, as the window's thread asks for them. */
static char fetch_file[512], fetch_head[512];
static int64_t fetch_got, fetch_whole;

/* Downloads `url` into a new temporary file; the answer's value is that file's path. Redirects are followed. Fails on an HTTP error,
 * after two minutes, or above 200 MB, and the empty file is removed. */
static const char *lx_fetch(const char *url) {
    char path[512], head[512], cfg[512];
    int made = make_temp(path, sizeof path) == 0;
    int made_head = made && make_temp(head, sizeof head) == 0;
    if (!made_head || url_config(cfg, sizeof cfg, url ? url : "", url ? strlen(url) + 1 : 1) != 0) {
        if (made) lx_remove(path);
        if (made_head) lx_remove(head);
        snprintf(g_out, sizeof g_out, "{\"ok\":false,\"error\":\"could not make a temporary file\"}");
        return g_out;
    }
    int counted = here == &lines[0];
    JOB_LOCK();
    if (counted) snprintf(fetch_file, sizeof fetch_file, "%s", path);
    if (counted) snprintf(fetch_head, sizeof fetch_head, "%s", head);
    JOB_UNLOCK();
    char *argv[] = {"curl", "-gfsSL", "--connect-timeout", "10", "--max-time", "120", "--max-filesize", "209715200", "-D", head, "-o", path, "-K", cfg, NULL};
    char sink[256];
    int rc = run_curl(argv, sink, sizeof sink, NULL, &here->stop);
    /* From here on lx_fetched opens neither file: Windows does not delete one that is open. */
    JOB_LOCK();
    if (counted) fetch_file[0] = 0;
    JOB_UNLOCK();
    lx_remove(head);
    lx_remove(cfg);
    if (rc != 0) {
        remove(path);
        snprintf(g_out, sizeof g_out, "{\"ok\":false,\"error\":\"download failed: curl exit %d\"}", rc);
        return g_out;
    }
    /* The path goes into JSON as text: backslashes (Windows) and quotes are escaped. */
    char esc[1024];
    size_t n = 0;
    for (const char *p = path; *p && n + 2 < sizeof esc; p++) {
        if (*p == '\\' || *p == '"') esc[n++] = '\\';
        esc[n++] = *p;
    }
    esc[n] = 0;
    snprintf(g_out, sizeof g_out, "{\"ok\":true,\"value\":\"%s\"}", esc);
    return g_out;
}

/* How many bytes the file has whose headers curl writes to `path`; 0 while that is not known. */
static int64_t head_length(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    char line[1024];
    int64_t length = 0;
    int found = 0; /* an address that leads to another one answers first, and its own length is not the file's */
    while (fgets(line, sizeof line, f)) {
        for (char *k = line; *k; k++) *k = (char)tolower((unsigned char)*k);
        /* curl may be writing the last line just now, and after its body a server can add lines that curl does not check */
        long long n = strncmp(line, "content-length:", 15) == 0 && strchr(line, '\n') ? atoll(line + 15) : 0;
        if (strncmp(line, "http/", 5) == 0) found = strstr(line, " 200") != NULL;
        else if (found && n > 0 && n <= 209715200) length = n;
    }
    fclose(f);
    return length;
}

/* How many bytes of the download running now have come, or with `whole` how many it has; 0 while that is not known. The numbers stay when it
 * ends, until the next request starts. */
int64_t lx_fetched(int32_t whole) {
    JOB_LOCK();
    FILE *f = !fetch_file[0] || whole ? NULL : fopen(fetch_file, "rb");
    if (fetch_file[0] && whole && !fetch_whole) fetch_whole = head_length(fetch_head);
    if (f && fseek(f, 0, SEEK_END) == 0) fetch_got = ftell(f);
    if (f) fclose(f);
    int64_t n = whole ? fetch_whole : fetch_got;
    JOB_UNLOCK();
    return n;
}

/* Publishes the answer and frees the line in one step. The thread must not clear `busy` after this: a new job may have started. */
static void job_finish(char *answer) {
    JOB_LOCK();
    here->answer = answer;
    here->done = 1;
    here->busy = 0;
    here->stop = 0;
    JOB_UNLOCK();
}

/* What a job runs: an SDK call (JOB_SDK), or the handshake (JOB_PROBE), the link (JOB_RESOLVE) and the download (JOB_FETCH) of a source. */
enum { JOB_SDK, JOB_PROBE, JOB_RESOLVE, JOB_FETCH };

static const char *run_job(int op, const char *a, const char *b) {
    return op == JOB_PROBE ? lx_probe(a) : op == JOB_RESOLVE ? lx_resolve(a, b) : op == JOB_FETCH ? lx_fetch(a) : lx_sdk(a);
}

/* A job that could not start: the line it took is freed here, since no thread ever will. */
static void job_refused(struct job *j) {
    JOB_LOCK();
    j->line->busy = 0;
    JOB_UNLOCK();
    job_free(j);
}

static void job_run(struct job *j) {
    here = j->line;
    job_finish(strdup(run_job(j->op, j->a, j->b)));
}

/* Starts a job on a thread, on line `at`. Returns 0 when it started, -1 when another request still runs on that line or it could not start. */
int32_t lx_job_start(int32_t op, const char *a, const char *b, int32_t at) {
    struct line *l = &lines[at];
    struct job *j = malloc(sizeof *j);
    if (!j) return -1;
    j->run = job_run;
    j->op = op;
    j->line = l;
    j->a = strdup(a);
    j->b = strdup(b ? b : "");
    if (!j->a || !j->b) {
        free(j->a);
        free(j->b);
        free(j);
        return -1;
    }
    JOB_LOCK();
    if (l->busy) {
        JOB_UNLOCK();
        free(j->a);
        free(j->b);
        free(j);
        return -1;
    }
    l->busy = 1;
    l->done = 0;
    if (at == 0) fetch_got = fetch_whole = 0;
    free(l->answer);
    l->answer = NULL;
    JOB_UNLOCK();
    if (job_thread(j) != 0) {
        job_refused(j);
        return -1;
    }
    return 0;
}

/* Starts the SDK call `call` on a thread. Returns 0 when it started, -1 when another request still runs on that line or it could not start. */
int32_t lx_sdk_start(const char *call, int32_t at) {
    return lx_job_start(JOB_SDK, call, NULL, at);
}

/* Ends the job running now on line `at`, if any: its answer is a failure, and comes at once. */
void lx_job_stop(int32_t at) {
    JOB_LOCK();
    if (lines[at].busy) lines[at].stop = 1;
    JOB_UNLOCK();
}

/* 1 when the answer is ready, else 0. */
int32_t lx_sdk_poll(int32_t at) {
    JOB_LOCK();
    int32_t done = lines[at].done;
    JOB_UNLOCK();
    return done;
}

/* The answer of the finished request. Valid until the next start on that line. */
const char *lx_sdk_take(int32_t at) {
    JOB_LOCK();
    const char *answer = lines[at].answer ? lines[at].answer : "";
    JOB_UNLOCK();
    return answer;
}

/* ---- a batch of pictures, beside the request above ---------------------------
 * One curl downloads the whole batch on a thread of its own, so covers come while the SDK answers. It shares nothing with that request, and
 * these two flags are all the window's thread and the batch's thread share. */
static _Atomic int pics_busy; /* a batch is running */
static _Atomic int pics_stop; /* nobody wants the batch running now any more */

/* A picture that fails (an HTTP error, over 8 MB, too slow) leaves no file, and the others go on.
 * shortcut: a stop, and a curl before 7.83, can leave a part of a picture, so the reader must refuse one that is cut short; upgrade when a
 * reader takes one for whole. */
static void pics_run(struct job *j) {
    char cfg[512], none[1];
    if (url_config(cfg, sizeof cfg, j->b, j->len) == 0) {
        /* A server that sends nothing is given up after 5 seconds, because the next batch waits for this one; one that is only slow has 30.
         * Without --parallel-immediate the first picture of a server holds up the others until its answer begins. */
        char *argv[] = {"curl", "-gfsL", "--connect-timeout", "5", "--speed-time", "5", "--max-time", "30", "--max-filesize", "8388608", "-K", cfg,
                        "--parallel", "--parallel-immediate", "--parallel-max", "8", "--remove-on-error", NULL};
        /* A curl that does not know an option ends with 2, and gets the batch again without it: Macs and Windows still have some from before
         * --remove-on-error (7.83), and Windows even some from before --parallel (7.66), which load one picture after the other. */
        static const int shorter[] = {16, 12};
        for (int i = 0; run_curl(argv, none, sizeof none, j->a, &pics_stop) == 2 && i < 2; i++) argv[shorter[i]] = NULL;
        lx_remove(cfg);
    }
    pics_busy = 0;
}

/* Starts downloading a batch of pictures into the folder dir; list is `address NUL file name NUL` for each. The names are ASCII, and the
 * folder is the one curl runs in and no part of them: which encoding curl reads a path in its config as differs between Windows builds.
 * Returns 0 when it started, -1 when a batch is still running or it could not start. */
int32_t lx_pics_start(const char *dir, const uint8_t *list, size_t len) {
    if (pics_busy) return -1;
    struct job *j = calloc(1, sizeof *j);
    if (!j) return -1;
    j->run = pics_run;
    j->a = strdup(dir);
    j->b = malloc(len + 1);
    j->len = len;
    if (!j->a || !j->b) {
        job_free(j);
        return -1;
    }
    memcpy(j->b, list, len);
    j->b[len] = 0;
    pics_stop = 0;
    pics_busy = 1;
    if (job_thread(j) != 0) {
        pics_busy = 0;
        job_free(j);
        return -1;
    }
    return 0;
}

/* 1 while the batch is running, else 0. */
int32_t lx_pics_poll(void) {
    return pics_busy;
}

/* Ends the batch running now, if any, and returns at once: poll says when it has ended. */
void lx_pics_stop(void) {
    pics_stop = 1;
}

/* ---- songs, beside both ------------------------------------------------------
 * A song is played while it comes, so it must not wait for the words or the covers, nor they for it. Each download is an object of its own: a new
 * song starts at once, while the curl of the one before still ends. */
static _Atomic int songs_on; /* how many of them have a thread, those that were let go of too */
struct song {
    _Atomic int stop;   /* nobody wants it any more */
    _Atomic int result; /* -1 while it runs, then curl's exit code, 0 when the file is whole */
    _Atomic int owners; /* the thread and the caller: the last one frees it */
    int64_t whole;      /* under the lock, as `head` */
    char head[512];     /* the file of its headers, "" when there is none */
};

static void song_release(struct song *s) {
    if (--s->owners == 0) free(s);
}

/* Deletes the file `name` of the folder `dir`, which is UTF-8. A player may still have it open. */
static void remove_in(const char *dir, const char *name) {
    size_t n = strlen(dir) + strlen(name) + 2;
    char *path = malloc(n);
    if (!path) return;
    snprintf(path, n, "%s/%s", dir, name);
#if defined(_WIN32)
    wchar_t *wide = malloc(n * sizeof *wide);
    if (wide && MultiByteToWideChar(CP_UTF8, 0, path, -1, wide, (int)n)) DeleteFileW(wide);
    free(wide);
#else
    unlink(path);
#endif
    free(path);
}

/* A line that breaks is taken up again where it broke, three times at most, so the song plays on: the server sends the rest when it can. A file
 * that does not become whole is deleted. */
static void song_run(struct job *j) {
    struct song *s = j->song;
    const char *name = j->b + strlen(j->b) + 1;
    char cfg[512], none[1];
    int rc = -1;
    if (url_config(cfg, sizeof cfg, j->b, j->len) == 0) {
        /* A server that sends nothing for 20 seconds is given up. The last two are for the later runs only. */
        char *argv[] = {"curl", "-gfsSL", "--connect-timeout", "10", "--speed-time", "20", "--max-time", "3600", "--max-filesize", "209715200",
                        "-D", s->head, "-K", cfg, NULL, "-", NULL};
        for (int i = 0; i < 4 && !s->stop; i++) {
            rc = run_curl(argv, none, sizeof none, j->a, &s->stop);
            JOB_LOCK();
            if (!s->whole) s->whole = head_length(s->head);
            int64_t whole = s->whole;
            JOB_UNLOCK();
            /* 6, 7, 28, 35, 52 and 56 are a line that fails, 18 is one that ends early. */
            if (!whole || !(rc == 6 || rc == 7 || rc == 18 || rc == 28 || rc == 35 || rc == 52 || rc == 56)) break;
            argv[14] = "-C";
            sleep_ms(300);
        }
        lx_remove(cfg);
    }
    JOB_LOCK();
    lx_remove(s->head);
    s->head[0] = 0;
    JOB_UNLOCK();
    if (s->stop || rc != 0) {
        remove_in(j->a, name);
        if (rc <= 0) rc = 1000;
    }
    s->result = rc;
    song_release(s);
    songs_on--;
}

/* Starts downloading a song; `what` is `address NUL file name NUL`, the name in ASCII, and the file goes into the folder dir, as in
 * lx_pics_start. Returns its handle, for lx_song_end, or 0 when it could not start. */
uint64_t lx_song_start(const char *dir, const uint8_t *what, size_t len) {
    struct song *s = calloc(1, sizeof *s);
    struct job *j = calloc(1, sizeof *j);
    if (s && j) {
        j->run = song_run;
        j->song = s;
        j->a = strdup(dir);
        j->b = malloc(len + 2);
        j->len = len;
        s->result = -1;
        s->owners = 2;
    }
    if (!s || !j || !j->a || !j->b || make_temp(s->head, sizeof s->head) != 0) {
        if (j) job_free(j);
        free(s);
        return 0;
    }
    memcpy(j->b, what, len);
    j->b[len] = j->b[len + 1] = 0;
    songs_on++;
    if (job_thread(j) != 0) {
        songs_on--;
        lx_remove(s->head);
        job_free(j);
        free(s);
        return 0;
    }
    return (uint64_t)(uintptr_t)s;
}

/* -1 while it runs, 0 when the file is whole, else what went wrong: curl's exit code, or 1000 for anything else. */
int32_t lx_song_poll(uint64_t song) { return ((struct song *)(uintptr_t)song)->result; }

/* How many bytes the file will have; 0 while that is not known. */
int64_t lx_song_whole(uint64_t song) {
    struct song *s = (struct song *)(uintptr_t)song;
    JOB_LOCK();
    if (!s->whole && s->head[0]) s->whole = head_length(s->head);
    int64_t whole = s->whole;
    JOB_UNLOCK();
    return whole;
}

/* Lets go of it: a download that still runs ends, and its file is deleted soon after. The handle is no longer valid. */
void lx_song_end(uint64_t song) {
    struct song *s = (struct song *)(uintptr_t)song;
    s->stop = 1;
    song_release(s);
}

/* How many downloads have not ended yet. A program that closes before they have leaves their curl running, and the file it reads its address from,
 * with the login of the user's server in it. */
int32_t lx_songs_on(void) { return songs_on; }

/* ---- a small file of the user's server, beside all of these -------------------
 * A file is read from a WebDAV server or written there, or a folder is made or listed on it. The material goes through a file and never through argv, which
 * Windows keeps to 32767 characters and everybody on the computer can read. */
enum { DAV_GET, DAV_PUT, DAV_MKCOL, DAV_LIST };
static _Atomic int dav_busy; /* a request is running */
static _Atomic int dav_stop; /* nobody wants it any more */
static _Atomic int dav_said; /* what the last one came to, as lx_dav_poll says it */

static void dav_run(struct job *j) {
    const char *name = j->b + strlen(j->b) + 1;
    char cfg[512], sink[512], code[64] = "";
    int rc = -1, reads = j->op == DAV_GET || j->op == DAV_LIST;
    if (make_temp(sink, sizeof sink) == 0) {
        if (url_config(cfg, sizeof cfg, j->b, strlen(j->b) + 1) == 0) {
            char *argv[32] = {"curl", "-gsS", "--connect-timeout", "10", "--speed-time", "20", "--max-time", "300", "-w", "%{http_code}", "-K", cfg, "-o",
                              reads ? (char *)name : sink};
            int n = 14;
            if (reads) {
                argv[n++] = "-L";
                argv[n++] = "--max-filesize";
                argv[n++] = "67108864";
                if (j->op == DAV_LIST) {
                    argv[n++] = "-X";
                    argv[n++] = "PROPFIND";
                    argv[n++] = "-H";
                    argv[n++] = "Depth: 1";
                }
            } else if (j->op == DAV_PUT) {
                /* No -L: after some redirects curl would write an empty file. And no wait for a "100 Continue", which some servers never send. */
                argv[n++] = "-T";
                argv[n++] = (char *)name;
                argv[n++] = "-H";
                argv[n++] = "Expect:";
                argv[n++] = "-H";
                argv[n++] = "Content-Type: application/json";
            } else {
                argv[n++] = "-X";
                argv[n++] = "MKCOL";
            }
            argv[n] = NULL;
            rc = run_curl(argv, code, sizeof code, j->a, &dav_stop);
            lx_remove(cfg);
        }
        lx_remove(sink);
    }
    int status = atoi(code);
    if (rc != 0 && reads) remove_in(j->a, name);
    dav_said = rc > 0 ? -rc : rc == 0 && status > 0 ? status : -1000;
    dav_busy = 0;
}

/* Starts a request; `what` is `address NUL file name NUL`, the name in ASCII, of a file in the folder dir, as in lx_pics_start: the answer is
 * written to it (DAV_GET, DAV_LIST), or it is sent (DAV_PUT). Returns 0 when it started, -1 when one is still running or it could not start. */
int32_t lx_dav_start(int32_t op, const char *dir, const uint8_t *what, size_t len) {
    if (dav_busy) return -1;
    struct job *j = calloc(1, sizeof *j);
    if (!j) return -1;
    j->run = dav_run;
    j->op = op;
    j->a = strdup(dir);
    j->b = malloc(len + 2);
    if (!j->a || !j->b) {
        job_free(j);
        return -1;
    }
    memcpy(j->b, what, len);
    j->b[len] = j->b[len + 1] = 0;
    dav_stop = 0;
    dav_busy = 1;
    if (job_thread(j) != 0) {
        dav_busy = 0;
        job_free(j);
        return -1;
    }
    return 0;
}

/* 0 while it runs, then the server's HTTP status, or what went wrong below 0: curl's exit code, or 1000 for anything else. */
int32_t lx_dav_poll(void) { return dav_busy ? 0 : dav_said; }

/* Ends the request running now, if any, and returns at once: poll says when it has ended. */
void lx_dav_stop(void) { dav_stop = 1; }
