#include "lx_curl_config.h"

int lx_curl_config(FILE *out, const char *url) {
    /* The address may come from a source script: without this, file:///... would give it the files of this computer. */
    fputs("proto = \"=http,https\"\nproto-redir = \"=http,https\"\nurl = \"", out);
    for (const char *p = url; *p; p++) {
        if (*p == '\n') {
            fputs("\\n", out);
        } else if (*p == '\r') {
            fputs("\\r", out);
        } else {
            if (*p == '"' || *p == '\\') fputc('\\', out);
            fputc(*p, out);
        }
    }
    fputs("\"\n", out);
    return ferror(out) ? -1 : 0;
}
