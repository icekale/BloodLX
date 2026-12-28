#ifndef LX_CRYPTO_H
#define LX_CRYPTO_H

#include <stddef.h>
#include <stdint.h>

/* MD5 (RFC 1321) of `len` bytes, as 32 lower-case hex characters and a NUL in `hex`. */
void lx_md5_hex(const uint8_t *data, size_t len, char hex[33]);

/* SHA-1 (FIPS 180-4) of `len` bytes, as 40 lower-case hex characters and a NUL in `hex`. */
void lx_sha1_hex(const uint8_t *data, size_t len, char hex[41]);

/* AES with a 16, 24 or 32 byte key (FIPS-197). `cbc` selects CBC with `iv` (16 bytes); otherwise ECB and the iv is
 * ignored. Encryption pads with PKCS#7 and decryption checks and removes the padding. The output is malloc'd.
 * Returns 0 on success, -1 on a bad key or iv length, a bad input length, bad padding, or out of memory. */
int lx_aes_encrypt(const uint8_t *in, size_t len, int cbc, const uint8_t *key, size_t keylen,
                   const uint8_t *iv, size_t ivlen, uint8_t **out, size_t *outlen);
int lx_aes_decrypt(const uint8_t *in, size_t len, int cbc, const uint8_t *key, size_t keylen,
                   const uint8_t *iv, size_t ivlen, uint8_t **out, size_t *outlen);

/* Fills buf with n random bytes from the operating system. Returns 0 on success. */
int lx_random(uint8_t *buf, size_t n);

#endif
