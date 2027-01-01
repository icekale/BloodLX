// Netease search through /api/cloudsearch/pc, over LX's eapi encryption (AES-ECB and MD5, from LX's wy/utils/crypto.js).
// LX's current search uses /api/search/song/list/page, which answers "search result empty" here; the cloudsearch path
// is the one LX's own source still shows, commented out.
import { eapi } from 'lx-wy-crypto';
import { httpFetch } from './shims/request.js';

const post = (url, data) =>
  httpFetch('http://interface.music.163.com/eapi/batch', {
    method: 'post',
    headers: { 'User-Agent': 'Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/60.0.3112.90 Safari/537.36', origin: 'https://music.163.com' },
    form: eapi(url, data),
  }).promise;

// privilege.maxbr is the highest bit rate of a song (999000 lossless, 320000, 128000); privilege.maxBrLevel "hires" adds
// 24-bit lossless. Sizes are in bytes: sq (flac), hr (hires), h (320k), l (128k), taken as LX does.
const mib = (bytes) => (bytes ? `${(bytes / 1048576).toFixed(2)} MB` : null);

const tiersOf = (s) => {
  const p = s.privilege || {};
  const maxbr = Number(p.maxbr ?? s.maxbr ?? 0);
  const tiers = [];
  if (maxbr >= 128000) tiers.push(['128k', mib(s.l && s.l.size)]);
  if (maxbr >= 320000) tiers.push(['320k', mib(s.h && s.h.size)]);
  if (maxbr >= 999000) tiers.push(['flac', mib(s.sq && s.sq.size)]);
  if (p.maxBrLevel === 'hires') tiers.push(['flac24bit', mib(s.hr && s.hr.size)]);
  return tiers;
};

const toSong = (s) => {
  const artists = s.ar || s.artists || [];
  const album = s.al || s.album || {};
  const ms = Number(s.dt ?? s.duration ?? 0);
  const tiers = tiersOf(s);
  const types = tiers.map(([type, size]) => ({ type, size }));
  const _types = {};
  tiers.forEach(([type, size]) => (_types[type] = { size }));
  const sec = Math.round(ms / 1000);
  return {
    name: s.name,
    singer: artists.map((a) => a.name).join('、'),
    source: 'wy',
    songmid: String(s.id),
    albumId: String(album.id ?? ''),
    albumName: album.name ?? '',
    interval: `${String(Math.floor(sec / 60)).padStart(2, '0')}:${String(sec % 60).padStart(2, '0')}`,
    img: album.picUrl || null,
    lrc: null,
    otherSource: null,
    types,
    _types,
    typeUrl: {},
  };
};

export default {
  limit: 30,
  total: 0,
  page: 0,
  allPage: 1,
  search(str, page = 1, limit = 30) {
    return post('/api/cloudsearch/pc', { s: str, type: 1, limit, total: page == 1, offset: limit * (page - 1) }).then(({ body }) => {
      if (!body || body.code !== 200 || !body.result) throw new Error((body && body.message) || 'netease search failed');
      const total = body.result.songCount ?? 0;
      this.total = total;
      this.page = page;
      this.allPage = Math.max(1, Math.ceil(total / limit));
      return { list: (body.result.songs || []).map(toSong), allPage: this.allPage, total, limit, source: 'wy' };
    });
  },
};
