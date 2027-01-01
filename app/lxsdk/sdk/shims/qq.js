// What the chart, playlist, artist and album pages show, from QQ Music's public answers (no account). LX's own modules stop short of it: its
// charts have no pictures, its artist module does not answer, and it has no album module. What QQ leaves out is left out here too:
// lxsdk.blood checks every answer.
import { httpFetch } from './request.js';
import leaderboard from 'lx-sdk/tx/leaderboard.js';
import songList from 'lx-sdk/tx/songList.js';

const PAGE = 30;

const checked = (answer, status) => {
  if (answer?.code !== 0) throw new Error(`QQ音乐没有给出结果（${answer?.code ?? status}）。`);
  return answer.data || {};
};

// The client is the one LX's own requests name: others are not told which songs there are in 24 bits.
const ask = async (module, method, param, { timeout, ct = 20 } = {}) => {
  const { statusCode, body } = await httpFetch('https://u.y.qq.com/cgi-bin/musicu.fcg', {
    method: 'POST',
    timeout,
    body: { comm: { ct, cv: 1859, format: 'json', uin: 0 }, req: { module, method, param } },
  }).promise;
  return checked(body?.req, statusCode);
};

// One page of the search: type 1 is artists, 2 is albums. It answers only the client number of QQ's desktop program (ct 19), and refuses who asks often
// for about half a minute. Then the search of QQ's web page answers, which takes longer and finds no "G.E.M. 邓紫棋"; its types are 9 and 8.
const search = async (type, keyword, page) => {
  const param = { grp: 1, num_per_page: PAGE, page_num: page, query: keyword, search_type: type };
  try {
    return (await ask('music.search.SearchCgiService', 'DoSearchForQQMusicDesktop', param, { ct: 19 })).body ?? {};
  } catch {
    const url = `https://c.y.qq.com/soso/fcgi-bin/client_search_cp?t=${type === 1 ? 9 : 8}&p=${page}&n=${PAGE}&w=${encodeURIComponent(keyword)}&format=json&inCharset=utf8&outCharset=utf-8&cr=1&new_json=1`;
    const { statusCode, body } = await httpFetch(url, { headers: { Referer: 'https://y.qq.com/' } }).promise;
    return checked(body, statusCode);
  }
};

const each = (list, read) => (Array.isArray(list) ? list.filter(Boolean).map(read) : undefined);

// LX's formatSingerName, but an entry that is null does not throw.
const singers = (list) => each(list, (s) => s.name)?.join('、');

// QQ names a picture by the mid of its artist or album.
const artistPicture = (mid) => `https://y.gtimg.cn/music/photo_new/T001R500x500M000${mid}.jpg`;
const albumPicture = (mid) => `https://y.gtimg.cn/music/photo_new/T002R500x500M000${mid}.jpg`;

// QQ's songs as LX shows them.
const songs = (raw) => (Array.isArray(raw) ? songList.filterListDetail(raw) : undefined);

export default {
  // The charts with their cards. When that fails, or takes 8 s, LX's own list, which has names only: the page is never empty.
  async boards() {
    try {
      const { group } = await ask('musicToplist.ToplistInfoServer', 'GetAll', {}, { timeout: 8000 });
      const list = group.flatMap((g) => (g?.toplist ?? []).filter((t) => t?.topId && t.title).map((t) => ({
        bangid: t.topId,
        name: t.title,
        group: g.groupName,
        // The cover of its first song: the chart's own picture is its name once more.
        img: t.topAlbumURL?.replace('300x300', '500x500') || t.headPicUrl,
        update: t.updateTips,
        play_count: t.listenNum,
        desc: t.intro?.replace(/<br>/g, '\n'),
        songs: each(t.song, (s) => ({ name: s.title, singer: s.singerName })),
      })));
      if (list.length) return { list };
    } catch {}
    return leaderboard.getBoards();
  },
  // The songs of a chart as it is now. LX reads a page of QQ's with the date of every chart first, and asks for the same.
  async board(id) {
    const { songInfoList } = await ask('musicToplist.ToplistInfoServer', 'GetDetail', { topid: Number(id), num: 300 });
    return { list: songs(songInfoList) };
  },
  // The tag groups, and the hot tags of QQ's web page: none when that page does not answer.
  async tags() {
    const [groups, hot] = await Promise.all([songList.getTag(), songList.getHotTag().catch(() => [])]);
    return { groups, hot };
  },
  // A playlist's songs, and its info as a playlist card has it.
  async list(id) {
    const { list, info, total } = await songList.getListDetail(id);
    return { list, info: { ...info, id, total } };
  },
  async artists(keyword, page) {
    const { singer } = await search(1, keyword, page);
    return { list: each(singer?.list, (a) => ({ mid: a.singerMID, name: a.singerName, img: artistPicture(a.singerMID), song_count: a.songNum, album_count: a.albumNum })) };
  },
  async albums(keyword, page) {
    const { album } = await search(2, keyword, page);
    return { list: each(album?.list, (a) => ({ mid: a.albumMID, name: a.albumName, img: albumPicture(a.albumMID), singer: singers(a.singer_list), date: a.publicTime, song_count: a.song_count })) };
  },
  // An artist with one page of the songs, the hottest or the latest first.
  async artist(mid, latest, page) {
    const d = await ask('music.web_singer_info_svr', 'get_singer_detail_info', { singermid: mid, sort: latest ? 2 : 5, sin: PAGE * (page - 1), num: PAGE });
    return { list: songs(d.songlist), info: { mid, name: d.singer_info?.name, img: artistPicture(mid), desc: d.singer_brief, song_count: d.total_song, album_count: d.total_album } };
  },
  // One page of an artist's albums, the latest first. QQ does not say here how many songs they have.
  async artistAlbums(mid, page) {
    const { albumList } = await ask('music.musichallAlbum.AlbumListServer', 'GetAlbumList', { singerMid: mid, order: 0, begin: PAGE * (page - 1), num: PAGE });
    return { list: each(albumList, (a) => ({ mid: a.albumMid, name: a.albumName, img: albumPicture(a.albumMid), singer: a.singerName, date: a.publishDate })) };
  },
  // shortcut: the first 500 songs of an album, upgrade with pages when a longer one (an audio book) must be whole.
  async album(mid) {
    const [d, tracks] = await Promise.all([
      ask('music.musichallAlbum.AlbumInfoServer', 'GetAlbumDetail', { albumMid: mid }),
      ask('music.musichallAlbum.AlbumSongList', 'GetAlbumSongList', { albumMid: mid, albumID: 0, begin: 0, num: 500, order: 2 }),
    ]);
    return {
      list: songs(each(tracks.songList, (s) => s.songInfo)),
      info: {
        mid,
        name: d.basicInfo?.albumName,
        img: albumPicture(mid),
        singer: singers(d.singer?.singerList),
        date: d.basicInfo?.publishDate,
        company: d.company?.name,
        desc: d.basicInfo?.desc,
        song_count: tracks.totalNum,
      },
    };
  },
  // The radios, in their groups.
  async radios() {
    const d = await ask('pf.radiosvr', 'GetRadiolist', { ct: '24' });
    return { groups: each(d.radio_list, (g) => ({ name: g.title, list: each(g.list, (r) => ({ id: r.id, name: r.title, img: r.pic_url, play_count: r.listenNum })) })) };
  },
  // The next few songs of a radio, others at each call: five as a rule, whatever `num` says, and sometimes none. `first`: it was just turned on.
  async radio(id, first) {
    const { tracks } = await ask('mb_track_radio_svr', 'get_radio_track', { id, firstplay: first ? 1 : 0, num: 15 });
    return { list: songs(tracks) };
  },
};
