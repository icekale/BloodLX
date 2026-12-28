// LX's httpFetch on top of the host's lx.request. The promise resolves with {statusCode, headers, body}, where body is
// parsed when it is JSON and kept as text otherwise, as the SDK expects.
export const httpFetch = (url, options = { method: 'get' }) => {
  const o = options || {};
  // An object body is sent as JSON, with its content type, as the desktop's request layer does.
  const headers = { ...(o.headers || {}) };
  let body = o.body;
  if (body && typeof body === 'object' && !ArrayBuffer.isView(body) && !(body instanceof ArrayBuffer)) {
    body = JSON.stringify(body);
    if (!Object.keys(headers).some((k) => k.toLowerCase() === 'content-type')) headers['Content-Type'] = 'application/json';
  }
  // A form object is sent url-encoded, as the desktop's request layer does (the host itself only knows string bodies).
  if (o.form && typeof o.form === 'object' && body === undefined) {
    body = Object.keys(o.form).map((k) => `${encodeURIComponent(k)}=${encodeURIComponent(o.form[k])}`).join('&');
    if (!Object.keys(headers).some((k) => k.toLowerCase() === 'content-type')) headers['Content-Type'] = 'application/x-www-form-urlencoded';
  }
  let cancel = () => {};
  const promise = new Promise((resolve, reject) => {
    const stop = lx.request(
      url,
      { method: String(o.method || 'GET').toUpperCase(), headers, body, timeout: o.timeout || 15000 },
      (err, resp, body) => {
        if (err) return reject(err);
        let parsed = body;
        if (typeof body === 'string' && /^\s*[[{]/.test(body)) {
          try {
            parsed = JSON.parse(body);
          } catch (e) {
            parsed = body;
          }
        }
        // raw is the bytes when the host has them (binary responses such as lyrics), else the text.
        resolve({ statusCode: resp ? resp.statusCode : 0, headers: resp ? resp.headers : {}, body: parsed, raw: resp && resp.raw ? resp.raw : body });
      }
    );
    if (typeof stop === 'function') cancel = stop;
  });
  return { promise, cancelHttp: () => cancel() };
};

export const cancelHttp = (req) => {
  if (req && typeof req.cancelHttp === 'function') req.cancelHttp();
};
