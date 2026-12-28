// Node's Buffer for the QuickJS host, on top of the host's UTF-8 / hex / base64 functions. Runs before the SDK.
(function () {
  function fromBytes(u8) {
    const b = new Buffer(u8.length);
    b.set(u8);
    return b;
  }
  class Buffer extends Uint8Array {
    static from(x, enc) {
      if (typeof x === 'string') return fromBytes(__decode(x, enc || 'utf8'));
      if (x instanceof ArrayBuffer) return new Buffer(x);
      if (ArrayBuffer.isView(x)) return fromBytes(new Uint8Array(x.buffer, x.byteOffset, x.byteLength));
      return fromBytes(Uint8Array.from(x));
    }
    static alloc(n) {
      return new Buffer(n);
    }
    static concat(list) {
      const parts = list.map((b) => new Uint8Array(b.buffer, b.byteOffset, b.byteLength));
      const total = parts.reduce((n, p) => n + p.length, 0);
      const out = new Buffer(total);
      let at = 0;
      for (const p of parts) {
        out.set(p, at);
        at += p.length;
      }
      return out;
    }
    static isBuffer(b) {
      return b instanceof Buffer;
    }
    static byteLength(s, enc) {
      return typeof s === 'string' ? __decode(s, enc || 'utf8').length : s.byteLength;
    }
    toString(enc, start, end) {
      const from = start || 0;
      const to = end === undefined ? this.length : end;
      return __encode(new Uint8Array(this.buffer, this.byteOffset + from, to - from), enc || 'utf8');
    }
  }
  globalThis.Buffer = Buffer;
})();
