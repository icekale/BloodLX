#ifndef LX_INFLATE_H
#define LX_INFLATE_H

#include <stddef.h>
#include <stdint.h>

/* Inflates a raw DEFLATE stream (RFC 1951), or a zlib stream (RFC 1950, with its header and Adler-32) when zlib is
 * nonzero. The output is malloc'd. Returns 0 on success, -1 on corrupt input, a bad checksum, or out of memory. */
int lx_inflate(const uint8_t *in, size_t len, int zlib, uint8_t **out, size_t *outlen);

#endif
