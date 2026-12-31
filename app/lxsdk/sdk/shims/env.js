// What the SDK reads from the browser and from the desktop process at load time, for the QuickJS probe.
// The SDK uses DOMParser only to turn HTML text into plain text (decodeName), so the probe does that with entity
// decoding; it does not build a DOM.
(function () {
  const NAMED = { amp: '&', lt: '<', gt: '>', quot: '"', apos: "'", nbsp: '\u00a0' };
  function decode(text) {
    return text.replace(/&(#x[0-9a-fA-F]+|#\d+|[a-zA-Z]+);/g, (whole, name) => {
      if (name[0] === '#') {
        const code = name[1] === 'x' || name[1] === 'X' ? parseInt(name.slice(2), 16) : parseInt(name.slice(1), 10);
        // One name with a number past the last character must not lose the whole answer.
        return code <= 0x10ffff ? String.fromCodePoint(code) : whole;
      }
      return Object.prototype.hasOwnProperty.call(NAMED, name) ? NAMED[name] : whole;
    });
  }
  // As in a browser, a tag has a letter, a slash or a mark after its <: the <300,-300> before a word of Kuwo's lyric is text.
  function textOf(html) {
    return decode(String(html).replace(/<[a-z/!?][^>]*>/gi, ''));
  }
  // Legacy RegExp.$1..$9 and RegExp.lastMatch, which the SDK's lyric parser reads after exec/test. QuickJS has none.
  // shortcut: set on each exec, so it follows the last match made through exec (test and match go through it too).
  const nativeExec = RegExp.prototype.exec;
  RegExp.prototype.exec = function (str) {
    const r = nativeExec.call(this, str);
    if (r) {
      for (let i = 1; i <= 9; i++) RegExp['$' + i] = r[i] === undefined ? '' : r[i];
      RegExp.lastMatch = r[0];
    }
    return r;
  };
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
