// inflate is the host's (lx_inflate.c). deflate is not implemented: LX uses it only to sign some Netease headers.
export const constants = {};
export function inflateSync(data) {
  return Buffer.from(__inflate(data, true));
}
export function inflate(data, cb) {
  let out;
  try {
    out = inflateSync(data);
  } catch (e) {
    return cb(e, null);
  }
  cb(null, out);
}
export function inflateRaw(data, cb) {
  let out;
  try {
    out = Buffer.from(__inflate(data, false));
  } catch (e) {
    return cb(e, null);
  }
  cb(null, out);
}
export function deflateRaw(data, cb) {
  cb(new Error('deflate is not implemented yet'));
}
export function gzip(data, cb) {
  cb(new Error('gzip is not implemented yet'));
}
export function gunzip(data, cb) {
  cb(new Error('gunzip is not implemented yet'));
}
