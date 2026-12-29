// A test script of this project, not a source: each request answers with how many requests this script has handled.
var n = 0;
lx.on(lx.EVENT_NAMES.request, function () {
    n += 1;
    return 'http://127.0.0.1/' + n;
});
lx.send(lx.EVENT_NAMES.inited, { sources: { kw: { name: 'kw', type: 'music', actions: ['musicUrl'], qualitys: ['128k'] } } });
