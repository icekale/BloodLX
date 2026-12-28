#define _GNU_SOURCE /* mkstemp, strdup, nanosleep, environ on Linux; macOS has them by default */
#include "quickjs.h"

#include <ctype.h>
#include <fcntl.h>
#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

/* shortcut: lx.request runs the system curl and blocks the loop while it waits, and it has no cookies or proxy;
 * upgrade to libcurl or WinHTTP before any platform needs them. */
/* shortcut: utils.crypto throws (not implemented), so platforms that need AES/RSA fail with a message;
 * upgrade before wy or tx are used. utils.zlib passes its input through. */
/* shortcut: the loop waits for one request at a time and gives up after DEADLINE_MS; upgrade to a real event loop
 * when the player needs several sources at once. */

#define DEADLINE_MS 30000

/* The host: `lx` as a source script expects it, timers the loop runs, and `lx.request` through `__http`. */
static const char *SHIM =
"globalThis.__inited = null;"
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
"globalThis.lx = {"
"  version: '1.0.0', env: 'desktop',"
"  currentScriptInfo: { name: '', description: '', version: '', author: '', homepage: '', rawScript: '' },"
"  EVENT_NAMES: { request: 'request', inited: 'inited', updateAlert: 'updateAlert' },"
"  on: function (name, h) { if (name === 'request') globalThis.__handler = h; },"
"  send: function (name, data) { if (name === 'inited') globalThis.__inited = data; },"
"  request: function (url, options, cb) {"
"    var o = options || {};"
"    var headers = Object.keys(o.headers || {}).map(function (k) { return k + ': ' + o.headers[k]; }).join('\\n');"
"    var body = (o.body === undefined || o.body === null) ? '' : (typeof o.body === 'string' ? o.body : JSON.stringify(o.body));"
"    var r = globalThis.__http(String(url), String(o.method || 'GET'), headers, body, Number(o.timeout) || 30000);"
"    setTimeout(function () {"
"      if (r.error) cb(new Error(r.error), null, null);"
"      else cb(null, { statusCode: r.status, headers: r.headers, bytes: r.bytes, body: r.body, raw: r.body }, r.body);"
"    }, 0);"
"    return function () {};"
"  },"
"  utils: {"
"    buffer: { from: function (x) { return x; }, bufToString: function (b) { return String(b); } },"
"    crypto: {"
"      aesEncrypt: function () { throw new Error('crypto not implemented'); },"
"      md5: function () { throw new Error('crypto not implemented'); },"
"      randomBytes: function () { throw new Error('crypto not implemented'); },"
"      rsaEncrypt: function () { throw new Error('crypto not implemented'); }"
"    },"
"    zlib: { inflate: function (b) { return Promise.resolve(b); }, deflate: function (b) { return Promise.resolve(b); } }"
"  }"
"};"
"globalThis.__start = function (req) {"
"  var p;"
"  try { p = globalThis.__handler({ action: 'musicUrl', source: req.source, info: { type: req.quality, musicInfo: req.musicInfo } }); }"
"  catch (e) { globalThis.__result = { ok: false, error: String(e && e.message || e) }; return; }"
"  Promise.resolve(p).then(function (v) { globalThis.__result = { ok: true, value: v }; },"
"    function (e) { globalThis.__result = { ok: false, error: String(e && e.message || e) }; });"
"};";

static char g_out[65536];
static char g_err[2048];

static long long mono_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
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
    JSValue r = JS_Eval(ctx, code, len, name, JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(r)) {
        take_exception(ctx, name);
        return -1;
    }
    JS_FreeValue(ctx, r);
    return 0;
}

/* Writes {"ok":false,"error":msg} into g_out. */
static void out_error(JSContext *ctx, const char *msg) {
    JSValue g = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, g, "__errmsg", JS_NewString(ctx, msg));
    JS_FreeValue(ctx, g);
    const char *code = "JSON.stringify({ ok: false, error: __errmsg })";
    JSValue v = JS_Eval(ctx, code, strlen(code), "<out>", JS_EVAL_TYPE_GLOBAL);
    const char *s = JS_IsException(v) ? NULL : JS_ToCString(ctx, v);
    snprintf(g_out, sizeof g_out, "%s", s ? s : "{\"ok\":false,\"error\":\"output\"}");
    if (s) JS_FreeCString(ctx, s);
    JS_FreeValue(ctx, v);
}

/* Evaluates an expression and copies its string value into g_out. */
static void out_js(JSContext *ctx, const char *code) {
    JSValue v = JS_Eval(ctx, code, strlen(code), "<out>", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(v)) {
        take_exception(ctx, "output");
        out_error(ctx, g_err);
        return;
    }
    const char *s = JS_ToCString(ctx, v);
    snprintf(g_out, sizeof g_out, "%s", s ? s : "null");
    if (s) JS_FreeCString(ctx, s);
    JS_FreeValue(ctx, v);
}

static int js_bool(JSContext *ctx, const char *code) {
    JSValue v = JS_Eval(ctx, code, strlen(code), "<check>", JS_EVAL_TYPE_GLOBAL);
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
    JSValue v = JS_Eval(ctx, code, strlen(code), "<check>", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(v)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return -1;
    }
    JS_ToInt64(ctx, &x, v);
    JS_FreeValue(ctx, v);
    return x;
}

/* Runs the jobs that are ready (promise reactions). An exception in one is kept in g_err and does not stop the rest. */
static void pump(JSRuntime *rt, JSContext *ctx) {
    for (;;) {
        JSContext *c1 = NULL;
        int e = JS_ExecutePendingJob(rt, &c1);
        if (e == 0) return;
        if (e < 0) take_exception(ctx, "job");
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

/* Runs `curl` with argv (no shell). Its stdout is copied into out; the result is curl's exit code, or -1. */
static int run_curl(char **argv, char *out, size_t cap) {
    int fds[2];
    if (pipe(fds) != 0) return -1;
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, fds[1], 1);
    posix_spawn_file_actions_addclose(&fa, fds[0]);
    pid_t pid;
    int rc = posix_spawnp(&pid, "curl", &fa, NULL, argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    close(fds[1]);
    if (rc != 0) {
        close(fds[0]);
        return -1;
    }
    size_t n = 0;
    ssize_t k;
    while (n + 1 < cap && (k = read(fds[0], out + n, cap - 1 - n)) > 0) n += (size_t)k;
    out[n] = 0;
    close(fds[0]);
    int st = 0;
    if (waitpid(pid, &st, 0) < 0) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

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

/* __http(url, method, headersText, body, timeoutMs) -> {status, body} or {error}. headersText is "Name: value" lines. */
static JSValue js_http(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    (void)this_val;
    (void)argc;
    JSValue res = JS_NewObject(ctx);
    const char *url = JS_ToCString(ctx, argv[0]);
    const char *method = JS_ToCString(ctx, argv[1]);
    const char *headers = JS_ToCString(ctx, argv[2]);
    const char *body = JS_ToCString(ctx, argv[3]);
    int64_t ms = 30000;
    JS_ToInt64(ctx, &ms, argv[4]);
    char secs[32];
    snprintf(secs, sizeof secs, "%lld", (long long)((ms + 999) / 1000));

    char tmpl[] = "/tmp/lx-probe-XXXXXX";
    int tfd = mkstemp(tmpl);
    if (tfd >= 0) close(tfd);
    char hdr[] = "/tmp/lx-probe-hdr-XXXXXX";
    int hfd = mkstemp(hdr);
    if (hfd >= 0) close(hfd);
    char *hcopy = strdup(headers ? headers : "");
    char *argvc[64];
    int n = 0;
    argvc[n++] = "curl";
    argvc[n++] = "-sS";
    argvc[n++] = "-L";
    argvc[n++] = "--max-time";
    argvc[n++] = secs;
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
        if (*p) {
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
    argvc[n++] = (char *)(url ? url : "");
    argvc[n] = NULL;

    char code[64] = "";
    int rc = (tfd < 0) ? -1 : run_curl(argvc, code, sizeof code);
    if (rc == 0) {
        size_t len = 0;
        /* With -I, curl writes the headers into the output file too; a HEAD has no body, so it is not read. */
        int is_head = method && strcmp(method, "HEAD") == 0;
        char *data = is_head ? NULL : read_file(tmpl, &len);
        JSValue headers = JS_NewObject(ctx);
        add_headers(ctx, headers, hdr);
        JS_SetPropertyStr(ctx, res, "status", JS_NewInt32(ctx, atoi(code)));
        JS_SetPropertyStr(ctx, res, "headers", headers);
        JS_SetPropertyStr(ctx, res, "bytes", JS_NewInt32(ctx, (int)(data ? len : 0)));
        JS_SetPropertyStr(ctx, res, "body", JS_NewStringLen(ctx, data ? data : "", data ? len : 0));
        free(data);
    } else {
        char msg[96];
        snprintf(msg, sizeof msg, "curl exit %d", rc);
        JS_SetPropertyStr(ctx, res, "error", JS_NewString(ctx, msg));
    }
    if (getenv("LX_TRACE")) {
        if (rc == 0) {
            fprintf(stderr, "[http] %s %s -> %s\n", method ? method : "GET", url ? url : "", code);
            FILE *hf = fopen(hdr, "rb");
            char hl[512];
            while (hf && fgets(hl, sizeof hl, hf)) fprintf(stderr, "[http]   %s", hl);
            if (hf) fclose(hf);
        }
        else fprintf(stderr, "[http] %s %s -> curl exit %d\n", method ? method : "GET", url ? url : "", rc);
    }
    unlink(tmpl);
    unlink(hdr);
    free(hcopy);
    if (url) JS_FreeCString(ctx, url);
    if (method) JS_FreeCString(ctx, method);
    if (headers) JS_FreeCString(ctx, headers);
    if (body) JS_FreeCString(ctx, body);
    return res;
}

static JSContext *new_host(JSRuntime **rt_out) {
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(rt);
    JSValue g = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, g, "__http", JS_NewCFunction(ctx, js_http, "__http", 5));
    JS_FreeValue(ctx, g);
    *rt_out = rt;
    return ctx;
}

/* Loads the shim and the script. Returns 0 when both ran, else -1 with g_err set. */
static int load_script(JSRuntime *rt, JSContext *ctx, const char *path) {
    if (run_js(ctx, SHIM, strlen(SHIM), "<shim>") != 0) return -1;
    size_t n = 0;
    char *src = read_file(path, &n);
    if (!src) {
        snprintf(g_err, sizeof g_err, "cannot read %s", path);
        return -1;
    }
    int rc = run_js(ctx, src, n, path);
    free(src);
    pump(rt, ctx);
    return rc;
}

/* Handshake only: what the script sent on `inited`, and whether its request handler is registered. */
const char *lx_probe(const char *script_path) {
    g_out[0] = 0;
    g_err[0] = 0;
    JSRuntime *rt = NULL;
    JSContext *ctx = new_host(&rt);
    if (load_script(rt, ctx, script_path) != 0) {
        out_error(ctx, g_err);
    } else {
        out_js(ctx, "JSON.stringify({inited: globalThis.__inited, handler: typeof globalThis.__handler})");
    }
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    return g_out;
}

/* Calls the script's musicUrl for one song. `request_json` is {"source", "quality", "musicInfo"}.
 * Prints {"ok":true,"value":...} with the script's answer, or {"ok":false,"error":...}. */
const char *lx_resolve(const char *script_path, const char *request_json) {
    g_out[0] = 0;
    g_err[0] = 0;
    JSRuntime *rt = NULL;
    JSContext *ctx = new_host(&rt);
    if (load_script(rt, ctx, script_path) != 0) {
        out_error(ctx, g_err);
        goto done;
    }
    if (js_bool(ctx, "typeof globalThis.__handler === 'function'") == 0) {
        out_error(ctx, "the script did not register a request handler");
        goto done;
    }
    char *call = malloc(strlen(request_json) + 128);
    if (!call) {
        out_error(ctx, "out of memory");
        goto done;
    }
    sprintf(call, "globalThis.__req = (%s); __start(globalThis.__req); 0", request_json);
    if (run_js(ctx, call, strlen(call), "<request>") != 0) {
        free(call);
        out_error(ctx, g_err);
        goto done;
    }
    free(call);

    long long t0 = mono_ms();
    for (;;) {
        pump(rt, ctx);
        if (js_bool(ctx, "globalThis.__result !== null")) break;
        js_bool(ctx, "(globalThis.__runDue(), true)");
        pump(rt, ctx);
        if (js_bool(ctx, "globalThis.__result !== null")) break;
        int64_t wait = js_int(ctx, "globalThis.__nextDelay()");
        if (wait < 0) break;
        if (mono_ms() - t0 > DEADLINE_MS) break;
        struct timespec ts = {0, (wait < 20 ? wait : 20) * 1000000L};
        nanosleep(&ts, NULL);
    }
    if (!js_bool(ctx, "globalThis.__result !== null")) {
        out_error(ctx, "no answer from the script before the deadline");
    } else {
        out_js(ctx, "JSON.stringify(globalThis.__result)");
    }
done:
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    return g_out;
}
