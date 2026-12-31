// The hot words of the five platforms and their suggestions while typing, each in one shape: words, and { kind, name, detail, mid }. Only
// addresses that answer without an account, a signature or a device id. Of LX's own that is QQ's hot words: for Kuwo, Kugou and NetEase it
// signs its request or names a phone, and Migu's suggestions are gone from where it asks.
import { httpFetch } from './request.js';
import qqHotWords from 'lx-sdk/tx/hotSearch.js';

// A platform's address, how its answer reads, and the headers it wants.
const hot = {
  kw: ['https://hotword.kuwo.cn/hotword.s?corp=kuwo&newver=2&rformat=json&encoding=utf8&tabid=1', (b) => b.tagvalue.map((w) => w?.key)],
  // Kugou's real list wants a device id: this one is a handful of topics.
  kg: ['http://mobilecdn.kugou.com/api/v3/search/hot?format=json&plat=0&count=30', (b) => b.data.info.map((w) => w?.keyword)],
  mg: ['https://jadeite.migu.cn/music_search/v3/search/hotword', (b) => b.data.hotwords[0].hotwordList.map((w) => w?.word)],
  wy: ['https://music.163.com/api/hotsearchlist/get', (b) => b.data.map((w) => w?.searchWord)],
};

// A kind that found nothing is missing from some answers, so a missing list has no entries.
const entries = (kind, list, name, detail = () => '') => (list || []).filter(Boolean).map((x) => ({ kind, name: x[name], detail: detail(x), mid: x.mid }));

// The typed text goes to the end of the address.
const suggest = {
  kw: ['https://tips.kuwo.cn/t.s?corp=kuwo&newver=3&p2p=1&notrace=0&c=mbox&encoding=utf8&rformat=json&w=', (b) => entries('text', b.WORDITEMS, 'RELWORD')],
  tx: [
    'https://c.y.qq.com/splcloud/fcgi-bin/smartbox_new.fcg?is_xml=0&format=json&key=',
    ({ data }) => ['song', 'singer', 'album'].sort((a, b) => data[a]?.order - data[b]?.order)
      .flatMap((kind) => entries(kind, data[kind]?.itemlist, 'name', (x) => (kind === 'singer' ? '' : x.singer))),
    { Referer: 'https://y.qq.com/' },
  ],
  kg: ['https://searchtip.kugou.com/getSearchTip?MusicTipCount=10&keyword=', (b) => entries('text', b.data[0]?.RecordDatas, 'HintInfo'), { Referer: 'https://www.kugou.com/' }],
  mg: ['https://c.musicapp.migu.cn/MIGUM2.0/v1.0/content/search_suggest.do?text=', (b) => [
    ...entries('song', b.songSuggests, 'name', (x) => x.singerName),
    ...entries('singer', b.singerSuggests, 'name'),
    ...entries('album', b.albumSuggests, 'name', (x) => x.singerName),
  ]],
  wy: ['https://music.163.com/api/search/suggest/web?limit=8&s=', ({ result }) => [
    ...entries('song', result.songs, 'name', (x) => x.artists?.map((a) => a?.name).join('、')),
    ...entries('singer', result.artists, 'name'),
    ...entries('album', result.albums, 'name', (x) => x.artist?.name),
  ]],
};

const fetched = async ([url, read, headers], typed = '') => {
  const { body } = await httpFetch(url + encodeURIComponent(typed), { headers }).promise;
  // An answer of another shape has no list, which lxsdk.blood reports.
  try { return { list: read(body) }; } catch { return {}; }
};

export default {
  hot: (platform) => (platform === 'tx' ? qqHotWords.getList() : fetched(hot[platform])),
  suggest: (platform, typed) => fetched(suggest[platform], typed),
};
