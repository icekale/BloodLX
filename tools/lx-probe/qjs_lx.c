#include "quickjs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *SHIM =
"globalThis.__inited = null;"
"globalThis.__handler = null;"
"globalThis.setTimeout = function(fn, ms) { return 0; };"
"globalThis.clearTimeout = function(id) {};"
"globalThis.lx = {"
"  version: '1.0.0', env: 'desktop',"
"  currentScriptInfo: { name: '', description: '', version: '', author: '', homepage: '', rawScript: '' },"
"  EVENT_NAMES: { request: 'request', inited: 'inited', updateAlert: 'updateAlert' },"
"  on: function(name, h) { if (name === 'request') globalThis.__handler = h; },"
"  send: function(name, data) { if (name === 'inited') globalThis.__inited = data; },"
"  request: function(url, options, cb) { cb(new Error('stub'), null, null); return function() {}; },"
"  utils: {"
"    buffer: { from: function(x) { return x; }, bufToString: function(b) { return String(b); } },"
"    crypto: { aesEncrypt: function() { return new ArrayBuffer(0); }, md5: function() { return ''; }, randomBytes: function() { return ''; }, rsaEncrypt: function() { return new ArrayBuffer(0); } },"
"    zlib: { inflate: function(b) { return Promise.resolve(b); }, deflate: function(b) { return Promise.resolve(b); } }"
"  }"
"};";

static char g_out[16384];

static void describe_error(JSContext *ctx, const char *prefix) {
    JSValue e = JS_GetException(ctx);
    const char *s = JS_ToCString(ctx, e);
    snprintf(g_out, sizeof g_out, "%s: %s", prefix, s ? s : "(no message)");
    if (s) JS_FreeCString(ctx, s);
    JS_FreeValue(ctx, e);
}

const char *lx_probe(const char *script_path) {
    g_out[0] = 0;
    FILE *f = fopen(script_path, "rb");
    if (!f) { snprintf(g_out, sizeof g_out, "cannot open %s", script_path); return g_out; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    char *src = malloc((size_t)n + 1);
    if (!src || fread(src, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(src); snprintf(g_out, sizeof g_out, "read failed"); return g_out; }
    src[n] = 0; fclose(f);

    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(rt);
    JSValue r = JS_Eval(ctx, SHIM, strlen(SHIM), "<shim>", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(r)) { describe_error(ctx, "shim"); goto done; }
    JS_FreeValue(ctx, r);
    r = JS_Eval(ctx, src, (size_t)n, script_path, JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(r)) { describe_error(ctx, "script"); goto done; }
    JS_FreeValue(ctx, r);
    for (;;) {
        JSContext *c1 = NULL;
        int e = JS_ExecutePendingJob(rt, &c1);
        if (e <= 0) { if (e < 0) describe_error(ctx, "job"); break; }
    }
    const char *q = "JSON.stringify({inited: globalThis.__inited, handler: typeof globalThis.__handler})";
    JSValue s = JS_Eval(ctx, q, strlen(q), "<probe>", JS_EVAL_TYPE_GLOBAL);
    const char *str = JS_ToCString(ctx, s);
    snprintf(g_out, sizeof g_out, "%s", str ? str : "(null)");
    if (str) JS_FreeCString(ctx, str);
    JS_FreeValue(ctx, s);
done:
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    free(src);
    return g_out;
}
