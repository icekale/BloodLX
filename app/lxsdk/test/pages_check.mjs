// Runs the bundle's pages and words (sdk/shims/qq.js, words.js) on cut answers of the platforms, without a network: each comes in the shape
// lxsdk.blood reads, a song LX would throw for is left out, and a platform that does not answer has something standing in or fails.
// usage: node app/lxsdk/test/pages_check.mjs
import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';

const bundle = fs.readFileSync(new URL('../resources/lx-sdk.js', import.meta.url), 'utf8');

// One call of the bundle, as the host makes it. A request is answered by the first of `answers` whose key is in its address or body; any other fails.
const call = async (answers, module, method, ...args) => {
  const request = (url, options, done) => {
    const key = Object.keys(answers).find((k) => (url + options.body).includes(k));
    const raw = typeof answers[key] === 'string' ? answers[key] : JSON.stringify(answers[key]);
    setTimeout(() => (key ? done(null, { statusCode: 200, headers: {}, raw }, raw) : done(new Error('curl: (7) no answer'))), 0);
    return () => {};
  };
  const context = vm.createContext({ lx: { request, utils: {}, env: 'desktop' }, setTimeout, clearTimeout, console, __decode: () => new Uint8Array(), __encode: () => '' });
  vm.runInContext(`${bundle}\n__sdkCall(${JSON.stringify({ module, method, args })})`, context);
  while (!context.__sdkResult) await new Promise((r) => setTimeout(r, 1));
  return JSON.parse(JSON.stringify(context.__sdkResult));
};
const failed = (error) => ({ ok: false, error });
const page = (value) => ({ ok: true, value });

// The charts, and LX's own list when QQ has none or does not answer.
const chart = { topId: 62, title: '飙升榜', headPicUrl: 'http://y.gtimg.cn/a.jpg', updateTips: '每日更新', song: [{ title: '谈日夜', singerName: '张惠妹' }] };
const charts = (group) => ({ GetAll: { req: { code: 0, data: { group } } } });
assert.deepEqual(await call(charts([{ toplist: [chart, null, { topId: 1 }] }]), 'tx.pages', 'boards'), page({ list: [{ bangid: 62, name: '飙升榜', img: 'http://y.gtimg.cn/a.jpg', update: '每日更新', songs: [{ name: '谈日夜', singer: '张惠妹' }] }] }));
for (const broken of [{}, charts(null), charts([]), { GetAll: { req: { code: 2001 } } }]) {
  const { value } = await call(broken, 'tx.pages', 'boards');
  assert.equal(value.list.length, 25);
  assert.equal(value.list[0].bangid, '4');
}

// The songs of a chart. In every list of songs an entry without a file is left out, and the others stay.
const song = { mid: '001n4C3p1yv0FU', id: 97771, title: '以父之名', singer: [{ name: '周杰伦' }], album: { mid: '000MkMni19ClKG', name: '叶惠美' }, interval: 342, file: { size_128mp3: 1 } };
const odd = { mid: '1', title: '没有文件' };
const period = '<i class="play_cover__btn c_tx_link js_icon_play" data-listkey="top_62" data-listname="飙升榜" data-tid="top/62" data-date="2026-12-31" title="播放">播放</i>';
const ranked = await call({ 'top.html': period, GetDetail: { code: 0, toplist: { data: { songInfoList: [song, null, odd] } } } }, 'tx.leaderboard', 'getList', '62', 1);
assert.deepEqual(ranked.value?.list.map((s) => s.songmid), ['001n4C3p1yv0FU']);

// An album: its info from one answer and its songs from another. One that QQ refuses says so.
const detail = { req: { code: 0, data: { basicInfo: { albumName: '叶惠美', publishDate: '2003-07-31', desc: '⊙历经一年企划' }, company: { name: '杰威尔音乐有限公司' }, singer: { singerList: [{ name: '周杰伦' }] } } } };
const album = await call({ GetAlbumDetail: detail, GetAlbumSongList: { req: { code: 0, data: { totalNum: 11, songList: [{ songInfo: song }, { songInfo: odd }] } } } }, 'tx.pages', 'album', '000MkMni19ClKG');
assert.deepEqual(album.value.list.map((s) => [s.songmid, s.name, s.singer, s.albumId]), [['001n4C3p1yv0FU', '以父之名', '周杰伦', '000MkMni19ClKG']]);
assert.deepEqual(album.value.info, { mid: '000MkMni19ClKG', name: '叶惠美', img: 'https://y.gtimg.cn/music/photo_new/T002R500x500M000000MkMni19ClKG.jpg', singer: '周杰伦', date: '2003-07-31', company: '杰威尔音乐有限公司', desc: '⊙历经一年企划', song_count: 11 });
assert.deepEqual(await call({ GetAlbum: { req: { code: 2001 } } }, 'tx.pages', 'album', '1'), failed('QQ音乐没有给出结果（2001）。'));
assert.deepEqual(await call({}, 'tx.pages', 'artists', '张惠妹', 1), failed('curl: (7) no answer'));

// An album of a search has all its singers, of which its singerName is the first.
const hit = { albumMID: '000SZnEN36HVRI', albumName: '叶惠美', singerName: '夜未央', singer_list: [{ name: '夜未央' }, { name: '小可' }], publicTime: '2019-12-26', song_count: 1 };
assert.equal((await call({ client_search_cp: { code: 0, data: { album: { list: [hit] } } } }, 'tx.pages', 'albums', '叶惠美', 1)).value.list[0].singer, '夜未央、小可');

// An open playlist: the emoji in its name, and a number no character has, which must not lose the answer.
const opened = await call({ fcg_ucc_getcdinfo: { code: 0, subcode: 0, cdlist: [{ dissname: '燃脂&#128293;', desc: '&#99999999;', nickname: '气象播报', visitnum: 55928, songlist: [song, null, odd] }] } }, 'tx.pages', 'list', 9772431752);
assert.deepEqual([opened.value.info.id, opened.value.info.name, opened.value.info.desc, opened.value.info.play_count, opened.value.info.total], [9772431752, '燃脂🔥', '&#99999999;', '5.5万', 3]);
assert.equal(opened.value.list.length, 1);

// A search for playlists that found none: QQ's answer has no data then.
assert.deepEqual((await call({ client_music_search_songlist: { code: 0 } }, 'tx.songList', 'search', '没有', 1)).value.list, []);

// Kugou has an error code for the page after the last one of a search.
assert.deepEqual((await call({ song_search_v2: { error_code: 149, error_msg: 'Out Page Range', data: { total: 0, lists: [] } } }, 'kg.musicSearch', 'search', '周杰伦', 17, 30)).value.list, []);

// The hot words and suggestions of each platform. An answer of another shape has no list.
const hot = {
  kw: { tagvalue: [{ key: '白日梦醒' }] },
  tx: { hotkey: { code: 0, data: { vec_hotkey: [{ query: '白日梦醒' }] } }, code: 0 },
  kg: { data: { info: [{ keyword: '白日梦醒' }] } },
  mg: { data: { hotwords: [{ hotwordList: [{ word: '白日梦醒' }] }] } },
  wy: { data: [{ searchWord: '白日梦醒' }] },
};
const songs = { kind: 'song', name: '七里香', detail: '周杰伦' };
const singer = { kind: 'singer', name: '周杰伦', detail: '' };
const words = [{ kind: 'text', name: '周杰伦', detail: '' }];
const suggest = {
  kw: [{ WORDITEMS: [{ RELWORD: '周杰伦' }, null] }, words],
  // QQ says which kind comes first, and leaves out a kind that found nothing.
  tx: [{ data: { song: { order: 1, itemlist: [{ name: '七里香', singer: '周杰伦', mid: '004Z8Ihr0JIu5s' }] }, singer: { order: 0, itemlist: [{ name: '周杰伦', singer: '周杰伦', mid: '1' }] } } }, [{ ...singer, mid: '1' }, { ...songs, mid: '004Z8Ihr0JIu5s' }]],
  kg: [{ data: [{ RecordDatas: [{ HintInfo: '周杰伦' }] }] }, words],
  mg: [{ songSuggests: [{ name: '七里香', singerName: '周杰伦' }], singerSuggests: [{ name: '周杰伦' }] }, [songs, singer]],
  wy: [{ result: { songs: [{ name: '七里香', artists: [{ name: '周杰伦' }] }], artists: [{ name: '周杰伦' }] } }, [songs, singer]],
};
for (const platform of Object.keys(hot)) {
  assert.deepEqual((await call({ http: hot[platform] }, 'search.words', 'hot', platform)).value.list, ['白日梦醒'], platform);
  assert.deepEqual(await call({ http: suggest[platform][0] }, 'search.words', 'suggest', platform, '周杰&'), page({ list: suggest[platform][1] }), platform);
}
assert.deepEqual(await call({ http: {} }, 'search.words', 'hot', 'wy'), page({}));
assert.deepEqual(await call({ http: {} }, 'search.words', 'suggest', 'kg', '周杰'), page({}));
console.log('pages and words: ok');
