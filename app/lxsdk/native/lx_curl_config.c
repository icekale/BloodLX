#include "lx_curl_config.h"

int lx_curl_config(FILE *out, const char *url) {
    fputs("url = \"", out);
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
