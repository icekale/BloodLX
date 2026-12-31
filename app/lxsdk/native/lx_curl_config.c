#include "lx_curl_config.h"

/* Writes the line `name = "value"`. */
static void put(FILE *out, const char *name, const char *value) {
    fprintf(out, "%s = \"", name);
    for (const char *p = value; *p; p++) {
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
}

int lx_curl_config(FILE *out, const char *url, const char *file) {
    /* curl 8.13 and later read `url = "@name"` as the name of a file with addresses in it, and 8.16 refuses the whole config over an empty one. */
    if (!*url || *url == '@') return 0;
    /* The address may come from a source script: without this, file:///... would give it the files of this computer. */
    fputs("proto = \"=http,https\"\nproto-redir = \"=http,https\"\n", out);
    put(out, "url", url);
    if (file) put(out, "output", file);
    return ferror(out) ? -1 : 0;
}
