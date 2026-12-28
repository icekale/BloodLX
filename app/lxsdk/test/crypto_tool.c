/* crypto_tool: a command-line front for lx_crypto.c, used by crypto_check.sh to compare against openssl and md5sum.
 *   crypto_tool md5|sha1 HEX                  MD5 or SHA-1 of the bytes, as hex
 *   crypto_tool enc ecb|cbc KEYHEX IVHEX HEX  AES encryption, hex out (IVHEX "-" for ecb)
 *   crypto_tool dec ecb|cbc KEYHEX IVHEX HEX  AES decryption, hex out; prints ERR on bad padding */
#include "../native/lx_crypto.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t *from_hex(const char *s, size_t *n) {
    if (strcmp(s, "-") == 0) s = "";
    size_t len = strlen(s);
    uint8_t *b = malloc(len / 2 + 1);
    if (!b) return NULL;
    for (size_t i = 0; i < len / 2; i++) {
        unsigned v;
        if (sscanf(s + 2 * i, "%2x", &v) != 1) {
            free(b);
            return NULL;
        }
        b[i] = (uint8_t)v;
    }
    *n = len / 2;
    return b;
}

static void to_hex(const uint8_t *b, size_t n) {
    for (size_t i = 0; i < n; i++) printf("%02x", b[i]);
    printf("\n");
}

int main(int argc, char **argv) {
    if (argc >= 3 && (strcmp(argv[1], "md5") == 0 || strcmp(argv[1], "sha1") == 0)) {
        size_t n = 0;
        uint8_t *b = from_hex(argv[2], &n);
        char hex[41];
        if (strcmp(argv[1], "md5") == 0) lx_md5_hex(b ? b : (const uint8_t *)"", n, hex);
        else lx_sha1_hex(b ? b : (const uint8_t *)"", n, hex);
        printf("%s\n", hex);
        free(b);
        return 0;
    }
    if (argc == 6 && (strcmp(argv[1], "enc") == 0 || strcmp(argv[1], "dec") == 0)) {
        int cbc = strcmp(argv[2], "cbc") == 0;
        size_t kn = 0, ivn = 0, dn = 0;
        uint8_t *key = from_hex(argv[3], &kn);
        uint8_t *iv = from_hex(argv[4], &ivn);
        uint8_t *data = from_hex(argv[5], &dn);
        if (!key || !iv || !data) return 2;
        uint8_t *out = NULL;
        size_t outn = 0;
        int rc = strcmp(argv[1], "enc") == 0
                     ? lx_aes_encrypt(data, dn, cbc, key, kn, iv, ivn, &out, &outn)
                     : lx_aes_decrypt(data, dn, cbc, key, kn, iv, ivn, &out, &outn);
        if (rc != 0) {
            printf("ERR\n");
        } else {
            to_hex(out, outn);
            free(out);
        }
        free(key);
        free(iv);
        free(data);
        return 0;
    }
    fprintf(stderr, "usage: crypto_tool md5 HEX | enc|dec ecb|cbc KEYHEX IVHEX HEX\n");
    return 2;
}
