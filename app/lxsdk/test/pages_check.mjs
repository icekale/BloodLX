// Runs the bundle's pages and words (sdk/shims/qq.js, words.js) on cut answers of the platforms, without a network: each comes in the shape
// lxsdk.blood reads, a song LX would throw for is left out, and a platform that does not answer has something standing in or fails. Kuwo's lyric
// goes through the same shims.
// usage: node app/lxsdk/test/pages_check.mjs
import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';
import zlib from 'node:zlib';

const bundle = fs.readFileSync(new URL('../resources/lx-sdk.js', import.meta.url), 'utf8');

// One call of the bundle, as the host makes it. A request is answered by the first of `answers` whose key is in its address or body, as text, as bytes
// or as JSON; any other fails. The hashes and the encryption of a request are empty, since no server reads them here.
const call = async (answers, module, method, ...args) => {
  const request = (url, options, done) => {
    const key = Object.keys(answers).find((k) => (url + options.body).includes(k));
    const raw = typeof answers[key] === 'string' || answers[key] instanceof Uint8Array ? answers[key] : JSON.stringify(answers[key]);
    setTimeout(() => (key ? done(null, { statusCode: 200, headers: {}, raw }, raw) : done(new Error('curl: (7) no answer'))), 0);
    return () => {};
  };
  const host = { __decode: (text, enc) => new Uint8Array(Buffer.from(text, enc)), __encode: (bytes, enc) => Buffer.from(bytes).toString(enc), __inflate: (b) => zlib.inflateSync(b), __md5: () => '', __sha1: () => '', __aes: () => new Uint8Array() };
  const context = vm.createContext({ lx: { request, utils: {}, env: 'desktop' }, setTimeout, clearTimeout, console, ...host });
  vm.runInContext(`${bundle}\n__sdkCall(${JSON.stringify({ module, method, args })})`, context);
  while (!context.__sdkResult) await new Promise((r) => setTimeout(r, 1));
  return JSON.parse(JSON.stringify(context.__sdkResult));
};
const failed = (error) => ({ ok: false, error });
const page = (value) => ({ ok: true, value });

// The charts, and LX's own list when QQ has none or does not answer.
const chart = { topId: 62, title: '飙升榜', headPicUrl: 'http://y.gtimg.cn/a.jpg', topAlbumURL: 'https://y.gtimg.cn/music/photo_new/T002R300x300M000a_1.jpg', updateTips: '每日更新', listenNum: 18633712, intro: '更新频率：<br>每日更新', song: [{ title: '谈日夜', singerName: '张惠妹' }] };
const charts = (group) => ({ GetAll: { req: { code: 0, data: { group } } } });
assert.deepEqual(await call(charts([{ groupName: '巅峰榜', toplist: [chart, null, { topId: 1 }] }, null]), 'tx.pages', 'boards'), page({ list: [{ bangid: 62, name: '飙升榜', group: '巅峰榜', img: 'https://y.gtimg.cn/music/photo_new/T002R500x500M000a_1.jpg', update: '每日更新', play_count: 18633712, desc: '更新频率：\n每日更新', songs: [{ name: '谈日夜', singer: '张惠妹' }] }] }));
for (const broken of [{}, charts(null), charts([]), { GetAll: { req: { code: 2001 } } }]) {
  const { value } = await call(broken, 'tx.pages', 'boards');
  assert.equal(value.list.length, 25);
  assert.equal(value.list[0].bangid, '4');
}

// The songs of a chart. In every list of songs an entry without a file is left out, and the others stay.
const song = { mid: '001n4C3p1yv0FU', id: 97771, title: '以父之名', singer: [{ name: '周杰伦' }], album: { mid: '000MkMni19ClKG', name: '叶惠美' }, interval: 342, file: { size_128mp3: 1 } };
const odd = { mid: '1', title: '没有文件' };
const ranked = await call({ '"topid":62,"num":300': { req: { code: 0, data: { data: { title: '飙升榜' }, songInfoList: [song, null, odd] } } } }, 'tx.pages', 'board', '62');
assert.deepEqual(ranked.value?.list.map((s) => s.songmid), ['001n4C3p1yv0FU']);

// An album: its info from one answer and its songs from another. One that QQ refuses says so.
const detail = { req: { code: 0, data: { basicInfo: { albumName: '叶惠美', publishDate: '2003-07-31', desc: '⊙历经一年企划' }, company: { name: '杰威尔音乐有限公司' }, singer: { singerList: [{ name: '周杰伦' }] } } } };
const album = await call({ GetAlbumDetail: detail, GetAlbumSongList: { req: { code: 0, data: { totalNum: 11, songList: [{ songInfo: song }, { songInfo: odd }] } } } }, 'tx.pages', 'album', '000MkMni19ClKG');
assert.deepEqual(album.value.list.map((s) => [s.songmid, s.name, s.singer, s.albumId]), [['001n4C3p1yv0FU', '以父之名', '周杰伦', '000MkMni19ClKG']]);
assert.deepEqual(album.value.info, { mid: '000MkMni19ClKG', name: '叶惠美', img: 'https://y.gtimg.cn/music/photo_new/T002R500x500M000000MkMni19ClKG.jpg', singer: '周杰伦', date: '2003-07-31', company: '杰威尔音乐有限公司', desc: '⊙历经一年企划', song_count: 11 });
assert.deepEqual(await call({ GetAlbum: { req: { code: 2001 } } }, 'tx.pages', 'album', '1'), failed('QQ音乐没有给出结果（2001）。'));
assert.deepEqual(await call({}, 'tx.pages', 'artists', '张惠妹', 1), failed('curl: (7) no answer'));

// The radios in their groups, and the songs of one: its first ones and those that follow are asked for differently.
const radio = { id: 199, title: '热歌', listenNum: 34272, pic_url: 'https://y.gtimg.cn/r.jpg' };
assert.deepEqual(await call({ GetRadiolist: { req: { code: 0, data: { radio_list: [{ title: '热门', list: [radio, null] }, { title: '最近', list: [] }] } } } }, 'tx.pages', 'radios'), page({ groups: [{ name: '热门', list: [{ id: 199, name: '热歌', img: 'https://y.gtimg.cn/r.jpg', play_count: 34272 }] }, { name: '最近', list: [] }] }));
for (const [first, asked] of [[true, 1], [false, 0]]) {
  const { value } = await call({ [`"id":199,"firstplay":${asked},`]: { req: { code: 0, data: { tracks: [song, null, odd] } } } }, 'tx.pages', 'radio', 199, first);
  assert.deepEqual(value.list.map((s) => s.songmid), ['001n4C3p1yv0FU']);
}
assert.deepEqual(await call({ get_radio_track: { req: { code: 1000, data: { tracks: [] } } } }, 'tx.pages', 'radio', 99, true), failed('QQ音乐没有给出结果（1000）。'));

// The second page of a search and of an artist: the numbers that ask for it are the key of the answer.
const second = (type) => `"ct":19,"cv":0,"format":"json","uin":0},"req":{"module":"music.search.SearchCgiService","method":"DoSearchForQQMusicDesktop","param":{"grp":1,"num_per_page":30,"page_num":2,"query":"张惠妹","search_type":${type}}`;
const hits = (body) => ({ req: { code: 0, data: { body } } });
const amei = { mid: '003JGrNQ3RjelA', name: '张惠妹', img: 'https://y.gtimg.cn/music/photo_new/T001R500x500M000003JGrNQ3RjelA.jpg', song_count: 686, album_count: 59 };
const hit = { singerMID: '003JGrNQ3RjelA', singerName: '张惠妹', songNum: 686, albumNum: 59 };
assert.deepEqual(await call({ [second(1)]: hits({ singer: { list: [hit, null] } }) }, 'tx.pages', 'artists', '张惠妹', 2), page({ list: [amei] }));
// The quick search refuses who asks often: the one of QQ's web page answers then, with the same list.
for (const [method, type, list] of [['artists', 9, { singer: { list: [hit] } }], ['albums', 8, { album: { list: [{ albumMID: '1', albumName: '叶惠美' }] } }]]) {
  const answers = { DoSearchForQQMusicDesktop: { req: { code: 2001 } }, [`t=${type}&p=2&n=30&w=${encodeURIComponent('张惠妹')}&`]: { code: 0, data: list } };
  assert.equal((await call(answers, 'tx.pages', method, '张惠妹', 2)).value?.list.length, 1);
}
const about = { singer_info: { name: '张惠妹' }, singer_brief: '张惠妹（A Mei）', total_song: 686, total_album: 59, songlist: [song, odd] };
const artist = await call({ '"sort":2,"sin":30,"num":30': { req: { code: 0, data: about } } }, 'tx.pages', 'artist', '003JGrNQ3RjelA', true, 2);
assert.deepEqual([artist.value.info, artist.value.list.length], [{ ...amei, desc: '张惠妹（A Mei）' }, 1]);
const single = { albumMid: '000XSuY003v3hH', albumName: '双影', singerName: '张惠妹/林忆莲', publishDate: '2018-08-20', totalNum: 0 };
const shown = { mid: '000XSuY003v3hH', name: '双影', img: 'https://y.gtimg.cn/music/photo_new/T002R500x500M000000XSuY003v3hH.jpg', singer: '张惠妹/林忆莲', date: '2018-08-20' };
assert.deepEqual(await call({ '"begin":30,"num":30': { req: { code: 0, data: { albumList: [single] } } } }, 'tx.pages', 'artistAlbums', '003JGrNQ3RjelA', 2), page({ list: [shown] }));
// An album of a search has all its singers, of which its singerName is the first.
const duet = { albumMID: '000SZnEN36HVRI', albumName: '叶惠美', singerName: '夜未央', singer_list: [{ name: '夜未央' }, { name: '小可' }], publicTime: '2019-12-26', song_count: 10 };
const cover = 'https://y.gtimg.cn/music/photo_new/T002R500x500M000000SZnEN36HVRI.jpg';
assert.deepEqual(await call({ [second(2)]: hits({ album: { list: [duet] } }) }, 'tx.pages', 'albums', '张惠妹', 2), page({ list: [{ mid: '000SZnEN36HVRI', name: '叶惠美', img: cover, singer: '夜未央、小可', date: '2019-12-26', song_count: 10 }] }));

// The second page of a tag's playlists, of the recommended ones and of a search: a card has its number of songs, and none needs an author or a
// picture. What QQ leaves out is empty, not the word undefined.
const basic = { tid: 9014142068, title: '动感节奏', play_cnt: 5557707, song_cnt: 325, desc: '去健身吧' };
const bare = { title: '只有名字' };
const cards = [
  [{ [encodeURIComponent('"category_id":132,"size":36,"page":1')]: { code: 0, playlist: { data: { content: { v_item: [{ basic }, { basic: bare }] } } } } }, 'getList', -1, 132, 2],
  [{ [encodeURIComponent('"From":36,"Size":36')]: { code: 0, playlist: { data: { FeedRsp: { List: [{ Playlist: { basic } }, { Playlist: { basic: bare } }] } } } } }, 'getList', -1, null, 2],
  [{ 'page_no=1&num_per_page=20': { code: 0, data: { list: [{ dissid: '9014142068', dissname: '动感节奏', listennum: 5557707, song_count: 325, introduction: '去健身吧' }, { dissname: '只有名字' }] } } }, 'search', '动感', 2],
];
for (const [answers, method, ...args] of cards) {
  const [card, named] = (await call(answers, 'tx.songList', method, ...args)).value.list;
  assert.deepEqual([card.id, card.name, card.play_count, card.total, card.desc], ['9014142068', '动感节奏', '555.7万', 325, '去健身吧'], method);
  assert.deepEqual([named.id, named.name, named.play_count], ['', '只有名字', ''], method);
}

// The tags of the playlists. The hot ones are on a web page: when it does not answer there are none, and the groups stay.
const groups = { get_all_categories: { code: 0, tags: { data: { v_group: [{ group_name: '语种', v_item: [{ id: 3, name: '英语' }] }] } } } };
for (const [answers, hot] of [[{ ...groups, 'category_playlist.html': '<a class="c_bg_link js_tag_item" data-id="3270">门店音乐</a>' }, ['门店音乐']], [groups, []]]) {
  const { value } = await call(answers, 'tx.pages', 'tags');
  assert.deepEqual([value.groups[0].name, value.groups[0].list[0].name, value.hot.map((t) => t.name)], ['语种', '英语', hot]);
}

// An open playlist: the emoji in its name, and a number no character has, which must not lose the answer.
const opened = await call({ fcg_ucc_getcdinfo: { code: 0, subcode: 0, cdlist: [{ dissname: '燃脂&#128293;', desc: '&#99999999;', nickname: '气象播报', visitnum: 55928, songlist: [song, null, odd] }] } }, 'tx.pages', 'list', 9772431752);
assert.deepEqual([opened.value.info.id, opened.value.info.name, opened.value.info.desc, opened.value.info.play_count, opened.value.info.total], [9772431752, '燃脂🔥', '&#99999999;', '5.5万', 3]);
assert.equal(opened.value.list.length, 1);

// A search for playlists that found none: QQ's answer has no data then.
assert.deepEqual((await call({ client_music_search_songlist: { code: 0 } }, 'tx.songList', 'search', '没有', 1)).value.list, []);

// Kugou gives 480 songs of a search, and an error code for the pages after them.
assert.deepEqual((await call({ song_search_v2: { error_code: 149, error_msg: 'Out Page Range', data: { total: 0, lists: [] } } }, 'kg.musicSearch', 'search', '周杰伦', 17, 30)).value.list, []);

// The songs of a search come with their covers. One of Kuwo's without an album has its singer's picture, and one without either has none.
const pictures = async (platform, answer) => (await call({ http: answer }, `${platform}.musicSearch`, 'search', '晴天', 1, 30)).value.list.map((s) => s.img);
const found = (id, pics) => ({ MUSICRID: `MUSIC_${id}`, N_MINFO: 'level:h,bitrate:128,format:mp3,size:3.2Mb', SONGNAME: '晴天', ARTIST: '周杰伦', DURATION: '269', ...pics });
const ofKuwo = [found(1, { web_albumpic_short: '120/s3s94/93/2.jpg', web_artistpic_short: '120/s4/3.jpg' }), found(2, { web_albumpic_short: '', web_artistpic_short: '120/s4/3.jpg' }), found(3, {})];
assert.deepEqual(await pictures('kw', { TOTAL: '3', SHOW: '1', abslist: ofKuwo }), ['https://img4.kuwo.cn/star/albumcover/120/s3s94/93/2.jpg', 'https://img4.kuwo.cn/star/starheads/120/s4/3.jpg', null]);
const ofKugou = (id, pic) => ({ Audioid: id, FileHash: 'A', Singers: [{ name: '周杰伦' }], OriSongName: '晴天', Duration: 269, FileSize: 1, HQFileSize: 0, SQFileSize: 0, ResFileSize: 0, Grp: [], ...pic });
const kugou = { error_code: 0, data: { total: 2, lists: [ofKugou(1, { Image: 'http://imge.kugou.com/stdmusic/{size}/20230920/2.jpg' }), ofKugou(2, {})] } };
assert.deepEqual(await pictures('kg', kugou), ['http://imge.kugou.com/stdmusic/480/20230920/2.jpg', null]);
const netease = { code: 200, result: { songCount: 2, songs: [{ id: 1, name: '晴天', ar: [{ name: '周杰伦' }], al: { id: 2, name: '叶惠美', picUrl: 'http://p1.music.126.net/a==/1.jpg' }, dt: 269000 }, { id: 3, name: '晴天' }] } };
assert.deepEqual(await pictures('wy', netease), ['http://p1.music.126.net/a==/1.jpg', null]);

// Kuwo's lyric: the time before each word, which looks like a tag of a web page but is none, comes beside the plain text, and what is one goes.
const veil = (text) => zlib.deflateSync(Buffer.from(text).map((b, i) => b ^ 'yeelion'.charCodeAt(i % 7)).toString('base64'));
const kuwo = Buffer.concat([Buffer.from('TP=content\r\n\r\n'), veil('[kuwo:125]\n[00:01.000]<1500,-1500><b>Hold</b> <6300,3300>on\n[00:03.000]<2000,-2000>R&amp;B\n')]);
const sung = (await call({ 'mlyric.kuwo.cn': kuwo }, 'kw.lyric', 'getLyric', { songmid: '94237' }, true)).value;
assert.deepEqual([sung.lyric, sung.lxlyric], ['[kuwo:125]\n[00:01.000]Hold on\n[00:03.000]R&B\n', '[00:01.000]<0,300>Hold <600,300>on\n[00:03.000]<0,400>R&B']);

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
  // QQ says which kind comes first. A kind that is missing has no entries.
  tx: [{ data: { song: { order: 1, itemlist: [{ name: '七里香', singer: '周杰伦', mid: '004Z8Ihr0JIu5s' }] }, singer: { order: 0, itemlist: [{ name: '周杰伦', singer: '周杰伦', mid: '1' }] } } }, [{ ...singer, mid: '1' }, { ...songs, mid: '004Z8Ihr0JIu5s' }]],
  kg: [{ data: [{ RecordDatas: [{ HintInfo: '周杰伦' }] }] }, words],
  mg: [{ songSuggests: [{ name: '七里香', singerName: '周杰伦' }], singerSuggests: [{ name: '周杰伦' }] }, [songs, singer]],
  wy: [{ result: { songs: [{ name: '七里香', artists: [{ name: '周杰伦' }] }], artists: [{ name: '周杰伦' }] } }, [songs, singer]],
};
for (const platform of Object.keys(hot)) {
  assert.deepEqual((await call({ http: hot[platform] }, 'search.words', 'hot', platform)).value.list, ['白日梦醒'], platform);
  assert.deepEqual(await call({ [encodeURIComponent('周杰&')]: suggest[platform][0] }, 'search.words', 'suggest', platform, '周杰&'), page({ list: suggest[platform][1] }), platform);
}
assert.deepEqual(await call({ http: {} }, 'search.words', 'hot', 'wy'), page({}));
assert.deepEqual(await call({ http: {} }, 'search.words', 'suggest', 'kg', '周杰'), page({}));
console.log('pages and words: ok');
