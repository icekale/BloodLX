// What the SDK reads from the browser and from the desktop process at load time, for the QuickJS probe.
// The SDK uses DOMParser only to turn HTML text into plain text (decodeName), so the probe does that with entity
// decoding; it does not build a DOM.
(function () {
  const NAMED = { amp: '&', lt: '<', gt: '>', quot: '"', apos: "'", nbsp: '\u00a0' };
  function decode(text) {
    return text.replace(/&(#x[0-9a-fA-F]+|#\d+|[a-zA-Z]+);/g, (whole, name) => {
      if (name[0] === '#') {
        const code = name[1] === 'x' || name[1] === 'X' ? parseInt(name.slice(2), 16) : parseInt(name.slice(1), 10);
        return Number.isFinite(code) ? String.fromCodePoint(code) : whole;
      }
      return Object.prototype.hasOwnProperty.call(NAMED, name) ? NAMED[name] : whole;
    });
  }
  function textOf(html) {
    return decode(String(html).replace(/<[^>]*>/g, ''));
  }
  globalThis.window = globalThis;
  globalThis.DOMParser = class DOMParser {
    parseFromString(html) {
      return { body: { textContent: textOf(html) } };
    }
  };
  globalThis.document = {
    getElementsByTagName: () => [],
    querySelector: () => null,
  };
  globalThis.process = { platform: 'linux', env: {}, versions: {}, arch: 'x64' };
})();
