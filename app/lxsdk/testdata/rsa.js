// Raw RSA (no padding) of a 14-byte message with a 1024-bit test key, through lx.utils.crypto.rsaEncrypt. Returns the hex of the 128 bytes, then "threw" if a 129-byte message is refused.
lx.on(lx.EVENT_NAMES.request, function () {
  var pem = '-----BEGIN PUBLIC KEY-----\nMIGfMA0GCSqGSIb3DQEBAQUAA4GNADCBiQKBgQDyX835Y/sCO6TkVXGdr01qFNEe\naVPAj/leG8B0snwk8c38eKZSUdwgT8f7s0rauX0JNuFex7UvCE2r92jF+SdMurJt\nWVYQXxzDIWkfmBZAW8DRLg2dI7LfiIha2mmilqAdmapUQwr56J9ZNoBry7GKErr1\nR7NOiRaCnwxBdjFlxQIDAQAB\n-----END PUBLIC KEY-----\n';
  var out = new Uint8Array(lx.utils.crypto.rsaEncrypt(lx.utils.buffer.from('hello lx weapi'), pem));
  var hex = Array.prototype.map.call(out, function (b) { return (b < 16 ? '0' : '') + b.toString(16); }).join('');
  var threw = 'no';
  try { lx.utils.crypto.rsaEncrypt(new Uint8Array(129), pem); } catch (e) { threw = 'threw'; }
  return hex + ' ' + threw;
});
