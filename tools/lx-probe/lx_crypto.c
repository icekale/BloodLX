/* Crypto for the LX host: MD5, AES (ECB and CBC) and random bytes. Written from RFC 1321 and FIPS-197; no third-party
 * code. Checked against the standard test vectors and against openssl in test/crypto_test.c.
 * shortcut: AES runs one byte at a time (gmul tables are computed, not cached), which is fine for signing a few hundred
 * bytes per request; upgrade to table-driven code before bulk data goes through it. */

#define _CRT_RAND_S
#include "lx_crypto.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- MD5 ------------------------------------------------------------------ */

static uint32_t rotl32(uint32_t x, int c) { return (x << c) | (x >> (32 - c)); }

static void md5_block(uint32_t h[4], const uint8_t *p) {
    static const uint8_t S[64] = {
        7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
        5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20,
        4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
        6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21};
    static uint32_t K[64];
    static int ready;
    if (!ready) {
        /* RFC 1321: K[i] = floor(2^32 * |sin(i + 1)|). */
        for (int i = 0; i < 64; i++) K[i] = (uint32_t)floor(fabs(sin((double)(i + 1))) * 4294967296.0);
        ready = 1;
    }
    uint32_t M[16];
    for (int i = 0; i < 16; i++) {
        M[i] = (uint32_t)p[4 * i] | ((uint32_t)p[4 * i + 1] << 8) | ((uint32_t)p[4 * i + 2] << 16) |
               ((uint32_t)p[4 * i + 3] << 24);
    }
    uint32_t A = h[0], B = h[1], C = h[2], D = h[3];
    for (int i = 0; i < 64; i++) {
        uint32_t F;
        int g;
        if (i < 16) {
            F = (B & C) | (~B & D);
            g = i;
        } else if (i < 32) {
            F = (D & B) | (~D & C);
            g = (5 * i + 1) % 16;
        } else if (i < 48) {
            F = B ^ C ^ D;
            g = (3 * i + 5) % 16;
        } else {
            F = C ^ (B | ~D);
            g = (7 * i) % 16;
        }
        F = F + A + K[i] + M[g];
        A = D;
        D = C;
        C = B;
        B = B + rotl32(F, S[i]);
    }
    h[0] += A;
    h[1] += B;
    h[2] += C;
    h[3] += D;
}

void lx_md5_hex(const uint8_t *data, size_t len, char hex[33]) {
    uint32_t h[4] = {0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u};
    size_t full = len / 64;
    for (size_t i = 0; i < full; i++) md5_block(h, data + 64 * i);

    /* The last block, with the 0x80 marker and the length in bits (little-endian), in one or two blocks. */
    uint8_t tail[128];
    memset(tail, 0, sizeof tail);
    size_t rest = len - 64 * full;
    memcpy(tail, data + 64 * full, rest);
    tail[rest] = 0x80;
    size_t tlen = (rest + 1 + 8 <= 64) ? 64 : 128;
    uint64_t bits = (uint64_t)len * 8;
    for (int i = 0; i < 8; i++) tail[tlen - 8 + i] = (uint8_t)(bits >> (8 * i));
    for (size_t off = 0; off < tlen; off += 64) md5_block(h, tail + off);

    static const char digits[] = "0123456789abcdef";
    for (int i = 0; i < 16; i++) {
        uint8_t b = (uint8_t)(h[i / 4] >> (8 * (i % 4)));
        hex[2 * i] = digits[b >> 4];
        hex[2 * i + 1] = digits[b & 15];
    }
    hex[32] = 0;
}

/* ---- SHA-1 ----------------------------------------------------------------- */

static uint32_t be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static void sha1_block(uint32_t h[5], const uint8_t *p) {
    uint32_t w[80];
    for (int i = 0; i < 16; i++) w[i] = be32(p + 4 * i);
    for (int i = 16; i < 80; i++) w[i] = rotl32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 80; i++) {
        uint32_t f, k;
        if (i < 20) {
            f = (b & c) | (~b & d);
            k = 0x5A827999u;
        } else if (i < 40) {
            f = b ^ c ^ d;
            k = 0x6ED9EBA1u;
        } else if (i < 60) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8F1BBCDCu;
        } else {
            f = b ^ c ^ d;
            k = 0xCA62C1D6u;
        }
        uint32_t t = rotl32(a, 5) + f + e + k + w[i];
        e = d;
        d = c;
        c = rotl32(b, 30);
        b = a;
        a = t;
    }
    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
    h[4] += e;
}

void lx_sha1_hex(const uint8_t *data, size_t len, char hex[41]) {
    uint32_t h[5] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u};
    size_t full = len / 64;
    for (size_t i = 0; i < full; i++) sha1_block(h, data + 64 * i);
    uint8_t tail[128];
    memset(tail, 0, sizeof tail);
    size_t rest = len - 64 * full;
    memcpy(tail, data + 64 * full, rest);
    tail[rest] = 0x80;
    size_t tlen = (rest + 1 + 8 <= 64) ? 64 : 128;
    uint64_t bits = (uint64_t)len * 8;
    for (int i = 0; i < 8; i++) tail[tlen - 1 - i] = (uint8_t)(bits >> (8 * i));
    for (size_t off = 0; off < tlen; off += 64) sha1_block(h, tail + off);
    static const char digits[] = "0123456789abcdef";
    for (int i = 0; i < 20; i++) {
        uint8_t b = (uint8_t)(h[i / 4] >> (24 - 8 * (i % 4)));
        hex[2 * i] = digits[b >> 4];
        hex[2 * i + 1] = digits[b & 15];
    }
    hex[40] = 0;
}

/* ---- AES ------------------------------------------------------------------ */

static uint8_t SBOX[256], INVSBOX[256];
static int aes_ready;

static uint8_t xtime(uint8_t x) { return (uint8_t)((x << 1) ^ ((x & 0x80) ? 0x1b : 0)); }

static uint8_t gmul(uint8_t a, uint8_t b) {
    uint8_t p = 0;
    for (; b; b >>= 1) {
        if (b & 1) p ^= a;
        a = xtime(a);
    }
    return p;
}

/* The S-box is the inverse in GF(2^8) followed by the affine map of FIPS-197 section 5.1.1. */
static void aes_init(void) {
    if (aes_ready) return;
    for (int i = 0; i < 256; i++) {
        uint8_t inv = 0;
        for (int j = 1; i && j < 256; j++) {
            if (gmul((uint8_t)i, (uint8_t)j) == 1) {
                inv = (uint8_t)j;
                break;
            }
        }
        uint8_t s = inv ^ 0x63, x = inv;
        for (int k = 0; k < 4; k++) {
            x = (uint8_t)((x << 1) | (x >> 7));
            s ^= x;
        }
        SBOX[i] = s;
        INVSBOX[s] = (uint8_t)i;
    }
    aes_ready = 1;
}

typedef struct {
    uint8_t rk[240];
    int rounds;
} aes_key;

static int aes_expand(aes_key *k, const uint8_t *key, size_t keylen) {
    if (keylen != 16 && keylen != 24 && keylen != 32) return -1;
    aes_init();
    int nk = (int)(keylen / 4);
    k->rounds = nk + 6;
    int words = 4 * (k->rounds + 1);
    memcpy(k->rk, key, keylen);
    uint8_t rcon = 1;
    for (int i = nk; i < words; i++) {
        uint8_t t[4];
        memcpy(t, k->rk + 4 * (i - 1), 4);
        if (i % nk == 0) {
            uint8_t first = t[0];
            t[0] = (uint8_t)(SBOX[t[1]] ^ rcon);
            t[1] = SBOX[t[2]];
            t[2] = SBOX[t[3]];
            t[3] = SBOX[first];
            rcon = xtime(rcon);
        } else if (nk > 6 && i % nk == 4) {
            for (int j = 0; j < 4; j++) t[j] = SBOX[t[j]];
        }
        for (int j = 0; j < 4; j++) k->rk[4 * i + j] = k->rk[4 * (i - nk) + j] ^ t[j];
    }
    return 0;
}

/* The state is 16 bytes in column order: byte row + 4 * column. */
static void mix_columns(uint8_t *s, int inverse) {
    for (int c = 0; c < 4; c++) {
        uint8_t *a = s + 4 * c;
        uint8_t a0 = a[0], a1 = a[1], a2 = a[2], a3 = a[3];
        if (!inverse) {
            a[0] = gmul(a0, 2) ^ gmul(a1, 3) ^ a2 ^ a3;
            a[1] = a0 ^ gmul(a1, 2) ^ gmul(a2, 3) ^ a3;
            a[2] = a0 ^ a1 ^ gmul(a2, 2) ^ gmul(a3, 3);
            a[3] = gmul(a0, 3) ^ a1 ^ a2 ^ gmul(a3, 2);
        } else {
            a[0] = gmul(a0, 14) ^ gmul(a1, 11) ^ gmul(a2, 13) ^ gmul(a3, 9);
            a[1] = gmul(a0, 9) ^ gmul(a1, 14) ^ gmul(a2, 11) ^ gmul(a3, 13);
            a[2] = gmul(a0, 13) ^ gmul(a1, 9) ^ gmul(a2, 14) ^ gmul(a3, 11);
            a[3] = gmul(a0, 11) ^ gmul(a1, 13) ^ gmul(a2, 9) ^ gmul(a3, 14);
        }
    }
}

static void add_key(uint8_t *s, const uint8_t *k) {
    for (int i = 0; i < 16; i++) s[i] ^= k[i];
}

static void aes_enc_block(const aes_key *k, uint8_t *s) {
    uint8_t t[16];
    add_key(s, k->rk);
    for (int r = 1; r <= k->rounds; r++) {
        for (int i = 0; i < 16; i++) s[i] = SBOX[s[i]];
        for (int c = 0; c < 4; c++) {
            for (int row = 0; row < 4; row++) t[row + 4 * c] = s[row + 4 * ((c + row) % 4)];
        }
        memcpy(s, t, 16);
        if (r < k->rounds) mix_columns(s, 0);
        add_key(s, k->rk + 16 * r);
    }
}

static void aes_dec_block(const aes_key *k, uint8_t *s) {
    uint8_t t[16];
    add_key(s, k->rk + 16 * k->rounds);
    for (int r = k->rounds - 1; r >= 0; r--) {
        for (int c = 0; c < 4; c++) {
            for (int row = 0; row < 4; row++) t[row + 4 * ((c + row) % 4)] = s[row + 4 * c];
        }
        memcpy(s, t, 16);
        for (int i = 0; i < 16; i++) s[i] = INVSBOX[s[i]];
        add_key(s, k->rk + 16 * r);
        if (r > 0) mix_columns(s, 1);
    }
}

static int aes_encrypt_run(const uint8_t *in, size_t len, int cbc, const uint8_t *key, size_t keylen,
                           const uint8_t *iv, size_t ivlen, uint8_t **out, size_t *outlen) {
    aes_key k;
    if (aes_expand(&k, key, keylen) != 0) return -1;
    if (cbc && ivlen != 16) return -1;
    uint8_t prev[16];
    if (cbc) memcpy(prev, iv, 16);
    size_t padded = (len / 16 + 1) * 16; /* PKCS#7: always 1 to 16 pad bytes */
    uint8_t *buf = malloc(padded);
    if (!buf) return -1;
    memcpy(buf, in, len);
    memset(buf + len, (int)(padded - len), padded - len);
    for (size_t off = 0; off < padded; off += 16) {
        uint8_t *b = buf + off;
        if (cbc) {
            for (int i = 0; i < 16; i++) b[i] ^= prev[i];
        }
        aes_enc_block(&k, b);
        if (cbc) memcpy(prev, b, 16);
    }
    *out = buf;
    *outlen = padded;
    return 0;
}

static int aes_decrypt_run(const uint8_t *in, size_t len, int cbc, const uint8_t *key, size_t keylen,
                           const uint8_t *iv, size_t ivlen, uint8_t **out, size_t *outlen) {
    aes_key k;
    if (aes_expand(&k, key, keylen) != 0) return -1;
    if (cbc && ivlen != 16) return -1;
    if (len == 0 || len % 16 != 0) return -1;
    uint8_t *buf = malloc(len);
    if (!buf) return -1;
    memcpy(buf, in, len);
    uint8_t prev[16];
    if (cbc) memcpy(prev, iv, 16);
    for (size_t off = 0; off < len; off += 16) {
        uint8_t cipher[16];
        memcpy(cipher, buf + off, 16);
        aes_dec_block(&k, buf + off);
        if (cbc) {
            for (int i = 0; i < 16; i++) buf[off + i] ^= prev[i];
            memcpy(prev, cipher, 16);
        }
    }
    uint8_t pad = buf[len - 1];
    int ok = pad >= 1 && pad <= 16;
    for (size_t i = len - (ok ? pad : 0); ok && i < len; i++) ok = buf[i] == pad;
    if (!ok) {
        free(buf);
        return -1;
    }
    *out = buf;
    *outlen = len - pad;
    return 0;
}

int lx_aes_encrypt(const uint8_t *in, size_t len, int cbc, const uint8_t *key, size_t keylen,
                   const uint8_t *iv, size_t ivlen, uint8_t **out, size_t *outlen) {
    return aes_encrypt_run(in, len, cbc, key, keylen, iv, ivlen, out, outlen);
}

int lx_aes_decrypt(const uint8_t *in, size_t len, int cbc, const uint8_t *key, size_t keylen,
                   const uint8_t *iv, size_t ivlen, uint8_t **out, size_t *outlen) {
    return aes_decrypt_run(in, len, cbc, key, keylen, iv, ivlen, out, outlen);
}

/* ---- random ----------------------------------------------------------------- */

int lx_random(uint8_t *buf, size_t n) {
#if defined(_WIN32)
    for (size_t i = 0; i < n; i++) {
        unsigned int v;
        if (rand_s(&v) != 0) return -1;
        buf[i] = (uint8_t)v;
    }
    return 0;
#else
    FILE *f = fopen("/dev/urandom", "rb");
    if (!f) return -1;
    size_t got = fread(buf, 1, n, f);
    fclose(f);
    return got == n ? 0 : -1;
#endif
}
