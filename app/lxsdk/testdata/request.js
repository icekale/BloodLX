// Sends the request its song's name has as JSON, and answers with all that came back, for http_check.py and a test.
lx.on(lx.EVENT_NAMES.request, function (req) {
  var o = JSON.parse(req.info.musicInfo.name);
  return new Promise(function (ok) {
    lx.request(o.url, o, function (err, res) {
      ok(JSON.stringify(err ? { error: err.message } : { status: res.statusCode, headers: res.headers, bytes: res.bytes, body: res.body, raw: lx.utils.buffer.bufToString(res.raw.slice(0, 64), 'hex') }));
    });
  });
});
lx.send(lx.EVENT_NAMES.inited, { sources: { kw: { name: 'kw', type: 'music', actions: ['musicUrl'], qualitys: ['128k'] } } });
