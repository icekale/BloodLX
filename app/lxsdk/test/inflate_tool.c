/* inflate_tool: stdin to stdout through lx_inflate. usage: inflate_tool raw|zlib < in > out. Exit 1 on corrupt input. */
#include "../native/lx_inflate.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv) {
    if (argc != 2 || (strcmp(argv[1], "raw") && strcmp(argv[1], "zlib"))) {
        fprintf(stderr, "usage: inflate_tool raw|zlib < in > out\n");
        return 2;
    }
    size_t cap = 1 << 16, n = 0;
    uint8_t *in = malloc(cap);
    size_t got;
    while (in && (got = fread(in + n, 1, cap - n, stdin)) > 0) {
        n += got;
        if (n == cap) {
            cap *= 2;
            uint8_t *p = realloc(in, cap);
            if (!p) { free(in); in = NULL; break; }
            in = p;
        }
    }
    if (!in) return 1;
    uint8_t *out = NULL;
    size_t outn = 0;
    if (lx_inflate(in, n, strcmp(argv[1], "zlib") == 0, &out, &outn) != 0) {
        free(in);
        return 1;
    }
    fwrite(out, 1, outn, stdout);
    free(out);
    free(in);
    return 0;
}
