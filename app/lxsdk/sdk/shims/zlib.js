// inflate is the host's (lx_inflate.c). deflate is not implemented: LX uses it only to sign some Netease headers.
// The flush modes LX passes as options (Node's values).
export const constants = { Z_NO_FLUSH: 0, Z_PARTIAL_FLUSH: 1, Z_SYNC_FLUSH: 2, Z_FULL_FLUSH: 3, Z_FINISH: 4 };
// Node's inflate(data, [options], callback): the options (flush modes) do not change the result here.
const callbackOf = (opts, cb) => (typeof opts === 'function' ? opts : cb);
export function inflateSync(data) {
  return Buffer.from(__inflate(data, true));
}
export function inflate(data, opts, cb) {
  const done = callbackOf(opts, cb);
  let out;
  try {
    out = inflateSync(data);
  } catch (e) {
    return done(e, null);
  }
  done(null, out);
}
export function inflateRaw(data, opts, cb) {
  const done = callbackOf(opts, cb);
  let out;
  try {
    out = Buffer.from(__inflate(data, false));
  } catch (e) {
    return done(e, null);
  }
  done(null, out);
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
