// shortcut: inflate and deflate are not implemented; the lyric decoder needs inflate, so kw lyrics fail until it is.
export const constants = {};
export function inflate(data, cb) {
  cb(new Error('inflate is not implemented yet'));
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
