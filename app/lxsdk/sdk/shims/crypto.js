// The part of Node's `crypto` that the LX SDK uses, on top of the host's MD5, AES and random functions.
// shortcut: only md5 and sha1 hashes, AES (ECB and CBC), and RSA with no padding; PKCS1 padding throws, upgrade when a source needs it.
const joinBytes = (list) => Buffer.concat(list.map((x) => Buffer.from(x)));

export function createHash(alg) {
  const hashHex = { md5: __md5, sha1: __sha1 }[String(alg).toLowerCase()];
  if (!hashHex) throw new Error(`hash ${alg} is not implemented`);
  const parts = [];
  return {
    update(data) {
      parts.push(Buffer.from(data));
      return this;
    },
    digest(enc) {
      const hex = hashHex(joinBytes(parts));
      return enc === 'hex' ? hex : Buffer.from(hex, 'hex');
    },
  };
}

// Node collects output in update() and returns it in final(); the SDK only concatenates the two, so buffering is enough.
export function createCipheriv(mode, key, iv) {
  const parts = [];
  return {
    update(data) {
      parts.push(Buffer.from(data));
      return Buffer.alloc(0);
    },
    final() {
      return Buffer.from(__aes(true, joinBytes(parts), mode, key, iv === undefined ? '' : iv));
    },
  };
}

export function createDecipheriv(mode, key, iv) {
  const parts = [];
  return {
    update(data) {
      parts.push(Buffer.from(data));
      return Buffer.alloc(0);
    },
    final() {
      return Buffer.from(__aes(false, joinBytes(parts), mode, key, iv === undefined ? '' : iv));
    },
  };
}

export function randomBytes(n) {
  return Buffer.from(__random(n));
}

export function publicEncrypt(opts, data) {
  if (!opts || opts.padding !== constants.RSA_NO_PADDING) throw new Error('RSA: only RSA_NO_PADDING is implemented');
  return Buffer.from(__rsaNoPad(data, opts.key));
}

export const constants = { RSA_PKCS1_PADDING: 1, RSA_NO_PADDING: 3 };

// The SDK's utils.js imports Node's crypto as a default export.
export default { createHash, createCipheriv, createDecipheriv, randomBytes, publicEncrypt, constants };
