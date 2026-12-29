// A WebDAV folder listed by PROPFIND at Depth 1: the host's answer is the server's XML, which BloodLX reads (remote.blood).
// A status other than 2xx is an error, so the app shows the failure instead of an empty folder.
import { httpFetch } from './request.js';

export default {
  propfind(url) {
    return httpFetch(url, { method: 'PROPFIND', headers: { Depth: '1' } }).promise.then(({ statusCode, body }) => {
      if (statusCode < 200 || statusCode >= 300) throw new Error(`WebDAV HTTP ${statusCode}`);
      return body;
    });
  },
};
