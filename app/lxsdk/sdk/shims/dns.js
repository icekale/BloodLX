// The SDK's utils.js imports Node's dns for its own IP lookup. The probe does not resolve names this way: lookups fail.
const lookup = (hostname, options, callback) => {
  const cb = typeof options === 'function' ? options : callback;
  cb(new Error('dns lookup is not available in the probe'), null, 4);
};
export default { lookup };
export { lookup };
