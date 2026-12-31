// Asks for the file its song's name says, by address and then as a header list, and answers with what each request gave.
lx.on(lx.EVENT_NAMES.request, function (req) {
  var path = req.info.musicInfo.name;
  var ask = function (url, headers) {
    return new Promise(function (ok) {
      lx.request(url, { headers: headers }, function (err, res) { ok(err ? err.message : res.body); });
    });
  };
  return ask('file://' + path, {}).then(function (a) {
    return ask('http://127.0.0.1:9/', { A: 'b\n@' + path + '.missing' }).then(function (b) { return a + ', ' + b; });
  });
});
lx.send(lx.EVENT_NAMES.inited, { sources: { kw: { name: 'kw', type: 'music', actions: ['musicUrl'], qualitys: ['128k'] } } });
