#include "lx_curl_config.h"

int lx_curl_config(FILE *out, const char *url) {
    /* curl 8.13 and later read `url = "@name"` as the name of a file with addresses in it, and 8.16 refuses the whole config over an empty one. */
    if (!*url || *url == '@') return 0;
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
