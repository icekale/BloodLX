// Migu's picture for LX's pic method. LX's own goes through getMusicInfos, whose Promise.all gets a promise and fails, so
// Migu songs had no picture. This makes the same resourceinfo request for one song and takes its album image, as LX's filter does.
// shortcut: one try for one song, with no retry on Migu's error code as LX's batch fetch does, upgrade if covers often come back empty.
import { httpFetch } from './request.js';

export default {
  async getPic(songInfo) {
    const resp = await httpFetch('https://c.musicapp.migu.cn/MIGUM2.0/v1.0/content/resourceinfo.do?resourceType=2', { method: 'POST', form: { resourceId: songInfo.songmid } }).promise;
    return resp.body?.resource?.[0]?.albumImgs?.[0]?.img || null;
  },
};
