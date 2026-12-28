// Node modules that the SDK imports for code the probe never runs (file system, URL helpers). They are present so the
// bundle links; calling any of them throws, so a missing piece shows up as an error, not as a silent wrong answer.
const missing = (name) => () => {
  throw new Error(`${name} is not available in the probe`);
};
export default new Proxy({}, { get: (_, key) => missing(String(key)) });
export const pathToFileURL = missing('pathToFileURL');
export const fileURLToPath = missing('fileURLToPath');
export const gzip = missing('gzip');
export const gunzip = missing('gunzip');
export const readFileSync = missing('readFileSync');
export const writeFileSync = missing('writeFileSync');
export const existsSync = missing('existsSync');
export const mkdirSync = missing('mkdirSync');
export const join = missing('join');
export const resolve = missing('resolve');
export const networkInterfaces = missing('networkInterfaces');
