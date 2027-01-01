/* Inflate (RFC 1951) and the zlib wrapper (RFC 1950), for the LX host's zlib.inflate. Written from the RFC; the
 * decoder follows the usual canonical-Huffman walk, one bit at a time.
 * shortcut: decodes bit by bit and grows the output by doubling; fine for lyrics and song metadata, slow for large
 * archives, so upgrade to a table-driven decoder before anything bulk goes through it. */
#include "lx_inflate.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
    uint16_t count[16];
    uint16_t symbol[320];
} huff_t;

typedef struct {
    const uint8_t *in;
    size_t len, pos;
    uint32_t bitbuf;
    int bitcnt;
    uint8_t *out;
    size_t outlen, outcap;
} st_t;

static const uint16_t LBASE[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
static const uint8_t LEXT[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
static const uint16_t DBASE[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
static const uint8_t DEXT[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
static const uint8_t CLORDER[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

/* Reads `need` bits, least significant first. Returns -1 at the end of the input. */
static int getbits(st_t *s, int need) {
    while (s->bitcnt < need) {
        if (s->pos >= s->len) return -1;
        s->bitbuf |= (uint32_t)s->in[s->pos++] << s->bitcnt;
        s->bitcnt += 8;
    }
    int v = (int)(s->bitbuf & ((1u << need) - 1));
    s->bitbuf >>= need;
    s->bitcnt -= need;
    return v;
}

static int put(st_t *s, uint8_t c) {
    if (s->outlen == s->outcap) {
        if (s->outcap >= 64u << 20) return -1; /* a few KB can unfold to gigabytes */
        size_t nc = s->outcap * 2 + 64;
        uint8_t *p = realloc(s->out, nc);
        if (!p) return -1;
        s->out = p;
        s->outcap = nc;
    }
    s->out[s->outlen++] = c;
    return 0;
}

/* Builds a canonical Huffman table from code lengths. Returns -1 when the code is over-subscribed. */
static int build(huff_t *h, const uint8_t *length, int n) {
    memset(h->count, 0, sizeof h->count);
    for (int i = 0; i < n; i++) h->count[length[i]]++;
    int left = 1;
    for (int len = 1; len < 16; len++) {
        left <<= 1;
        left -= h->count[len];
        if (left < 0) return -1;
    }
    uint16_t offs[16];
    offs[1] = 0;
    for (int len = 1; len < 15; len++) offs[len + 1] = (uint16_t)(offs[len] + h->count[len]);
    for (int sym = 0; sym < n; sym++) {
        if (length[sym]) h->symbol[offs[length[sym]]++] = (uint16_t)sym;
    }
    return 0;
}

/* Decodes one symbol. Returns the symbol, or -1 on a bad code or the end of the input. */
static int decode(st_t *s, const huff_t *h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; len++) {
        int b = getbits(s, 1);
        if (b < 0) return -1;
        code |= b;
        int count = h->count[len];
        if (code - count < first) return h->symbol[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -1;
}

static int codes(st_t *s, const huff_t *lc, const huff_t *dc) {
    for (;;) {
        int sym = decode(s, lc);
        if (sym < 0) return -1;
        if (sym < 256) {
            if (put(s, (uint8_t)sym)) return -1;
        } else if (sym == 256) {
            return 0;
        } else {
            sym -= 257;
            if (sym >= 29) return -1;
            int e = getbits(s, LEXT[sym]);
            if (e < 0) return -1;
            size_t len = LBASE[sym] + (size_t)e;
            int ds = decode(s, dc);
            if (ds < 0 || ds >= 30) return -1;
            int de = getbits(s, DEXT[ds]);
            if (de < 0) return -1;
            size_t dist = DBASE[ds] + (size_t)de;
            if (dist > s->outlen) return -1;
            for (size_t i = 0; i < len; i++) {
                if (put(s, s->out[s->outlen - dist])) return -1;
            }
        }
    }
}

static int stored(st_t *s) {
    /* The bits left in the buffer are the rest of the current byte: drop them. */
    s->bitbuf = 0;
    s->bitcnt = 0;
    if (s->pos + 4 > s->len) return -1;
    uint16_t len = (uint16_t)(s->in[s->pos] | (s->in[s->pos + 1] << 8));
    uint16_t nlen = (uint16_t)(s->in[s->pos + 2] | (s->in[s->pos + 3] << 8));
    s->pos += 4;
    if ((uint16_t)~len != nlen) return -1;
    if (s->pos + len > s->len) return -1;
    for (size_t i = 0; i < len; i++) {
        if (put(s, s->in[s->pos + i])) return -1;
    }
    s->pos += len;
    return 0;
}

static int fixed(st_t *s) {
    static huff_t lc, dc;
    static int ready;
    if (!ready) {
        uint8_t lengths[288];
        int i = 0;
        for (; i < 144; i++) lengths[i] = 8;
        for (; i < 256; i++) lengths[i] = 9;
        for (; i < 280; i++) lengths[i] = 7;
        for (; i < 288; i++) lengths[i] = 8;
        build(&lc, lengths, 288);
        uint8_t dl[30];
        for (i = 0; i < 30; i++) dl[i] = 5;
        build(&dc, dl, 30);
        ready = 1;
    }
    return codes(s, &lc, &dc);
}

static int dynamic(st_t *s) {
    int nlen = getbits(s, 5);
    int ndist = getbits(s, 5);
    int ncode = getbits(s, 4);
    if (nlen < 0 || ndist < 0 || ncode < 0) return -1;
    nlen += 257;
    ndist += 1;
    ncode += 4;
    if (nlen > 286 || ndist > 30) return -1;

    uint8_t lengths[320];
    memset(lengths, 0, sizeof lengths);
    for (int i = 0; i < ncode; i++) {
        int v = getbits(s, 3);
        if (v < 0) return -1;
        lengths[CLORDER[i]] = (uint8_t)v;
    }
    huff_t cl;
    if (build(&cl, lengths, 19)) return -1;

    memset(lengths, 0, sizeof lengths);
    int index = 0;
    while (index < nlen + ndist) {
        int sym = decode(s, &cl);
        if (sym < 0) return -1;
        if (sym < 16) {
            lengths[index++] = (uint8_t)sym;
            continue;
        }
        uint8_t val = 0;
        int rep;
        if (sym == 16) {
            if (index == 0) return -1;
            val = lengths[index - 1];
            rep = getbits(s, 2);
            if (rep < 0) return -1;
            rep += 3;
        } else if (sym == 17) {
            rep = getbits(s, 3);
            if (rep < 0) return -1;
            rep += 3;
        } else {
            rep = getbits(s, 7);
            if (rep < 0) return -1;
            rep += 11;
        }
        if (index + rep > nlen + ndist) return -1;
        while (rep--) lengths[index++] = val;
    }
    if (lengths[256] == 0) return -1;

    huff_t lc, dc;
    if (build(&lc, lengths, nlen)) return -1;
    if (build(&dc, lengths + nlen, ndist)) return -1;
    return codes(s, &lc, &dc);
}

static uint32_t adler32(const uint8_t *p, size_t n) {
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < n; i++) {
        a = (a + p[i]) % 65521;
        b = (b + a) % 65521;
    }
    return (b << 16) | a;
}

int lx_inflate(const uint8_t *in, size_t len, int zlib, uint8_t **out, size_t *outlen) {
    st_t s;
    memset(&s, 0, sizeof s);
    s.in = in;
    s.len = len;
    s.outcap = len * 4 + 64;
    s.out = malloc(s.outcap);
    if (!s.out) return -1;
    if (zlib) {
        if (len < 2) goto fail;
        int cmf = in[0], flg = in[1];
        if ((cmf & 0x0f) != 8 || ((cmf << 8) | flg) % 31 != 0 || (flg & 0x20)) goto fail;
        s.pos = 2;
    }
    int last;
    do {
        last = getbits(&s, 1);
        int type = getbits(&s, 2);
        if (last < 0 || type < 0) goto fail;
        int rc;
        if (type == 0) rc = stored(&s);
        else if (type == 1) rc = fixed(&s);
        else if (type == 2) rc = dynamic(&s);
        else rc = -1;
        if (rc) goto fail;
    } while (!last);
    if (zlib) {
        if (s.pos + 4 > len) goto fail;
        uint32_t want = ((uint32_t)in[s.pos] << 24) | ((uint32_t)in[s.pos + 1] << 16) | ((uint32_t)in[s.pos + 2] << 8) | in[s.pos + 3];
        if (adler32(s.out, s.outlen) != want) goto fail;
    }
    *out = s.out;
    *outlen = s.outlen;
    return 0;
fail:
    free(s.out);
    return -1;
}
