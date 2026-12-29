// Inflates a compressed "hello", deflates "hi" (a string), 70000 bytes (two stored blocks) and nothing (an empty stream), and inflates each back.
lx.on(lx.EVENT_NAMES.request, function () {
  var z = lx.utils.zlib;
  var packed = new Uint8Array([120, 156, 203, 72, 205, 201, 201, 7, 0, 6, 44, 2, 21]);
  var big = new Uint8Array(70000);
  for (var i = 0; i < big.length; i++) big[i] = i % 251;
  return z.inflate(packed).then(function (hello) {
    return z.deflate('hi').then(z.inflate).then(function (hi) {
      return z.deflate(big).then(z.inflate).then(function (back) {
        return z.deflate(new Uint8Array(0)).then(function (empty) {
          return String.fromCharCode.apply(null, hello) + ' ' + String.fromCharCode.apply(null, hi) + ' ' + back.length + ' ' + back[69999] + ' ' + Array.prototype.join.call(empty, ',');
        });
      });
    });
  });
});
