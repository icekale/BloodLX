// Bundles the LX Music platform SDK for the QuickJS probe: one IIFE file that starts with the Buffer shim and defines
// `globalThis.__sdkCall(request)`. Usage: build.sh (which sets LX_SRC to a checkout of lx-music-desktop).
import fs from 'node:fs';
import { createRequire } from 'node:module';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

// esbuild lives outside the package (build.sh installs it), so the Blood package loader sees only its own files.
const esbuild = createRequire(path.join(process.env.LX_SDK_TOOLS || '/tmp/lx-sdk-tools', 'package.json'))('esbuild');

const here = path.dirname(fileURLToPath(import.meta.url));
const lx = path.resolve(process.env.LX_SRC || '/tmp/lx-music');
const sdkRoot = path.join(lx, 'src/renderer/utils/musicSdk');
const shim = (name) => path.join(here, 'shims', name);
const out = path.join(here, 'build');
const resources = path.join(here, '..', 'resources');
fs.mkdirSync(resources, { recursive: true });
fs.mkdirSync(out, { recursive: true });

// Modules the SDK takes from the desktop app or from Node, replaced by the shims in shims/.
const replaced = {
  crypto: shim('crypto.js'),
  'node:crypto': shim('crypto.js'),
  zlib: shim('zlib.js'),
  'node:zlib': shim('zlib.js'),
  '@renderer/store': shim('store.js'),
  dns: shim('dns.js'),
};

// The SDK modules that the probe runs, by name. Each one is reached as lxSdk.<platform>.<module>. `pic` is the platform's
// getPic: tx's is in its index.js, where LX defines it. `image.fetch` is ours (shims/image.js): the bytes of a picture, and `webdav.folder` (shims/webdav.js) lists a WebDAV folder by PROPFIND.
// `tx.pages` (shims/qq.js) is what QQ's charts, playlists, artists and albums show; `search.words` (shims/words.js) is the hot words and
// suggestions of every platform.
const modules = {
  kw: { musicSearch: path.join(sdkRoot, 'kw/musicSearch.js'), lyric: path.join(sdkRoot, 'kw/lyric.js'), pic: path.join(sdkRoot, 'kw/pic.js') },
  tx: { musicSearch: path.join(sdkRoot, 'tx/musicSearch.js'), lyric: path.join(sdkRoot, 'tx/lyric.js'), pic: path.join(sdkRoot, 'tx/index.js'), leaderboard: path.join(sdkRoot, 'tx/leaderboard.js'), songList: path.join(sdkRoot, 'tx/songList.js'), pages: shim('qq.js') },
  kg: { musicSearch: path.join(sdkRoot, 'kg/musicSearch.js'), lyric: path.join(sdkRoot, 'kg/lyric.js'), pic: path.join(sdkRoot, 'kg/pic.js') },
  mg: { musicSearch: path.join(sdkRoot, 'mg/musicSearch.js'), lyric: path.join(sdkRoot, 'mg/lyric.js'), pic: path.join(sdkRoot, 'mg/pic.js') },
  wy: { musicSearch: path.join(here, 'wy-search.js') },
  image: { fetch: path.join(here, 'shims', 'image.js') },
  webdav: { folder: path.join(here, 'shims', 'webdav.js') },
  search: { words: shim('words.js') },
};

const entryLines = [];
const names = [];
for (const [platform, mods] of Object.entries(modules)) {
  for (const [mod, file] of Object.entries(mods)) {
    const id = `${platform}_${mod}`;
    names.push(id);
    entryLines.push(`import ${id} from ${JSON.stringify(file)};`);
  }
}
const tree = {};
for (const [platform, mods] of Object.entries(modules)) {
  tree[platform] = Object.keys(mods).map((m) => `${m}: ${platform}_${m}`).join(', ');
}
entryLines.push('globalThis.lxSdk = {');
for (const [platform, body] of Object.entries(tree)) entryLines.push(`  ${platform}: { ${body} },`);
entryLines.push('};');
entryLines.push(`
globalThis.__sdkResult = null;
globalThis.__sdkCall = function (req) {
  globalThis.__sdkResult = null;
  const target = req.module.split('.').reduce(function (o, k) { return o[k]; }, globalThis.lxSdk);
  let p;
  try {
    // LX's methods return a request object ({ promise, cancelHttp }) or a promise; the caller wants the promise.
    let r = target[req.method].apply(target, req.args || []);
    if (r && typeof r.then !== 'function' && r.promise) r = r.promise;
    p = Promise.resolve(r);
  } catch (e) {
    p = Promise.reject(e);
  }
  p.then(
    function (v) { globalThis.__sdkResult = { ok: true, value: v }; },
    function (e) { globalThis.__sdkResult = { ok: false, error: String((e && e.message) || e) }; }
  );
};
`);
const entry = path.join(out, 'entry.js');
fs.writeFileSync(entry, entryLines.join('\n') + '\n');

const plugin = {
  name: 'lx-sdk',
  setup(build) {
    build.onResolve({ filter: /^(crypto|zlib|node:crypto|node:zlib|dns|@renderer\/store)$/ }, (args) => ({ path: replaced[args.path] }));
    build.onResolve({ filter: /^(node:.*|url|fs|path|os|stream|http|https|tunnel|needle|electron|electron-log(\/.*)?)$/ }, () => ({ path: shim('node-stub.js') }));
    build.onResolve({ filter: /^@renderer\/utils$/ }, (args) =>
      build.resolve(path.join(lx, 'src/renderer/utils'), { kind: args.kind, resolveDir: args.resolveDir })
    );
    // The SDK imports the desktop's request layer, which needs Electron and Node's HTTP stack. Only the SDK path is replaced.
    build.onResolve({ filter: /^(\.\.\/)+request$/ }, (args) => {
      if (!args.importer.startsWith(sdkRoot)) return undefined;
      return { path: shim('request.js') };
    });
    // LX's modules, as our shims import them.
    build.onResolve({ filter: /^lx-sdk\// }, (args) => ({ path: path.join(sdkRoot, args.path.slice('lx-sdk/'.length)) }));
    build.onResolve({ filter: /^lx-wy-crypto$/ }, () => ({ path: path.join(sdkRoot, 'wy/utils/crypto.js') }));
    // Comments are not in BloodLX. The platform index still imports its comment module, so resolve it to nothing.
    build.onResolve({ filter: /^\.\/comment(\.js)?$/ }, () => ({ path: shim('empty.js') }));
    build.onResolve({ filter: /^@common\/(.*)$/ }, (args) =>
      build.resolve(path.join(lx, 'src/common', args.path.slice('@common/'.length)), { kind: args.kind, resolveDir: args.resolveDir })
    );
  },
};

const buffer = fs.readFileSync(shim('env.js'), 'utf8') + '\n' + fs.readFileSync(shim('buffer.js'), 'utf8');
await esbuild.build({
  entryPoints: [entry],
  bundle: true,
  format: 'iife',
  platform: 'neutral',
  target: 'es2020',
  outfile: path.join(resources, 'lx-sdk.js'),
  banner: { js: buffer },
  plugins: [plugin],
  tsconfigRaw: {},
  logLevel: 'warning',
});
// Hand fixes to LX's code, each line matched once (the build fails if one is not there). QQ's song lists (commit 3ba492f): a list with
// no creator or cover must not throw, which LX's source does not check, nor a search that found none, whose answer has no data; an id or a
// play count that is missing is empty, where LX writes undefined; a category's lists keep their number of songs, which LX drops; and an
// emoji in the name of an open list comes as &#128293;, which LX leaves so. QQ's songs in a list or a chart: one without a file or an album
// is left out, where LX throws for all of them. Kugou's search: its code 149 is a page past the 480 songs it gives of a search, which has no
// songs, where LX tries again and then fails. Kuwo's and Kugou's searches: the address of a song's cover stands in the answer (Kuwo: the
// singer's picture for a song without an album), where LX leaves it out and asks for it song by song. Migu's cover and words of a song by its
// id: LX hands Promise.all a promise for a list, which always fails. QQ's search: its code 2001 comes in bursts, so a try that fails waits
// one second more than the last before the next, where LX tries at once.
// shortcut: five retries span about 15 s, upgrade when a burst is measured to outlast them.
const lxFixes = [
  ['await Promise.all(createGetMusicInfosTask(copyrightIds)).then(', 'await createGetMusicInfosTask(copyrightIds).then('],
  ['return this.musicSearch(str, page, limit, ++retryNum);', 'return new Promise((r) => setTimeout(r, 1000 * ++retryNum)).then(() => this.musicSearch(str, page, limit, retryNum));'],
  ['id: String(Playlist.basic.tid),', 'id: String(Playlist.basic.tid || ""),'],
  ['author: decodeName(Playlist.basic.creator.nick),', 'author: decodeName(Playlist.basic.creator?.nick),'],
  ['img: Playlist.basic.cover.medium_url || Playlist.basic.cover.default_url,', 'img: Playlist.basic.cover?.medium_url || Playlist.basic.cover?.default_url,'],
  ['id: String(basic.tid),', 'id: String(basic.tid || ""),'],
  ['author: basic.creator.nick,', 'author: basic.creator?.nick,'],
  ['img: basic.cover.medium_url || basic.cover.default_url,', 'img: basic.cover?.medium_url || basic.cover?.default_url, total: basic.song_cnt,'],
  ['author: decodeName(item.creator.name),', 'author: decodeName(item.creator?.name),'],
  ['name: cdlist.dissname,', 'name: decodeName(cdlist.dissname),'],
  ['return String(num);', 'return String(num ?? "");'],
  ['id: String(item.dissid),', 'id: String(item.dissid || ""),'],
  ['list: body.data.list.map((item) => {', 'list: (body.data?.list || []).map((item) => {'],
  ['total: body.data.sum,', 'total: body.data?.sum,'],
  ['filterListDetail(rawList) {\n      return rawList.map(', 'filterListDetail(rawList) {\n      return rawList.filter((s) => s?.file && s.album).map('],
  ['filterData(rawList) {\n      return rawList.map(', 'filterData(rawList) {\n      return rawList.filter((s) => s?.file && s.album).map('],
  ['if (!result || result.error_code !== 0) return', 'if (!result || result.error_code !== 0 && result.error_code !== 149) return'],
  ['lrc: null,\n          img: null,', 'lrc: null,\n          img: info.web_albumpic_short ? `https://img4.kuwo.cn/star/albumcover/${info.web_albumpic_short}` : info.web_artistpic_short ? `https://img4.kuwo.cn/star/starheads/${info.web_artistpic_short}` : null,'],
  ['img: null,\n        lrc: null,', 'img: rawData.Image?.replace("{size}", "480") ?? null,\n        lrc: null,'],
];
// esbuild names each LX file in a comment by its path from this folder, which differs from checkout to checkout.
let bundle = fs.readFileSync(path.join(resources, 'lx-sdk.js'), 'utf8').replaceAll(`// ${path.relative(here, lx)}/`, '// lx-music/');
for (const [from, to] of lxFixes) {
  if (bundle.split(from).length !== 2) throw new Error(`fix to LX's code: expected one match for ${from}`);
  bundle = bundle.replace(from, to);
}
fs.writeFileSync(path.join(resources, 'lx-sdk.js'), bundle);
// The same bundle as a C array, compiled into the host, so the app does not depend on the working directory.
const bundleBytes = fs.readFileSync(path.join(resources, 'lx-sdk.js'));
const hex = [...bundleBytes].map((b, i) => (i % 16 === 0 ? '\n    ' : '') + '0x' + b.toString(16).padStart(2, '0') + ',').join('');
fs.writeFileSync(
  path.join(here, '..', 'native', 'lx_sdk_bundle.c'),
  `/* Generated by sdk/build.mjs from resources/lx-sdk.js. Do not edit. */\n#include <stddef.h>\n\n` +
    `const unsigned char lx_sdk_bundle[] = {${hex}\n    0x00\n};\nconst size_t lx_sdk_bundle_len = ${bundleBytes.length};\n`
);
console.log(`built ${path.join(resources, 'lx-sdk.js')} and native/lx_sdk_bundle.c (${names.join(', ')})`);
