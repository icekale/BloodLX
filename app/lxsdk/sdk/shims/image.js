// The bytes of a picture at a URL, as hex text: the host's answer to the app is text, so the bytes cross as hex and lxsdk's
// hex_bytes reads them back. httpFetch keeps the bytes as `raw`, where a text body would have lost them.
import { httpFetch } from './request.js';

export default {
  bytes(url) {
    return httpFetch(url).promise.then(({ raw }) => Buffer.from(raw).toString('hex'));
  },
};
