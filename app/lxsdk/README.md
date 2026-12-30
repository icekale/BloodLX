# lxsdk

LX Music's platform search and lyrics, for BloodLX. Two parts:

- `native/`: a C host (QuickJS-ng 0.19.0) that runs the SDK bundle. It provides the `lx` global object, timers, HTTP through
  the system curl (`lx.request`), crypto (MD5, SHA-1, AES ECB and CBC, random bytes), inflate, and one background request
  at a time (`lx_sdk_start`, `lx_sdk_poll`, `lx_sdk_take`).
- `sdk/`: the build of the SDK bundle from LX Music's `musicSdk` modules (Apache-2.0), with shims for the Node and desktop
  modules they import. It also has `image.fetch` (`sdk/shims/image.js`), which returns a picture's bytes as hex text. Output: `resources/lx-sdk.js` and `native/lx_sdk_bundle.c` (the same bundle as a C array, compiled
  into the host, so nothing is read from disk at run time).

`lxsdk.blood` is the Blood API: `search`, `lyric` (blocking), and `begin_search`, `begin_lyric`, `poll` (background).
A picture takes two requests: `begin_picture` gives the platform's address for the song (its `pic` method), and `begin_image`
gives the bytes at that address as hex, which `hex_bytes` reads back; both are read with `poll_text`.

## Build

```sh
app/lxsdk/build-quickjs.sh                          # QuickJS into vendor/ (cmake and a C compiler)
LX_SRC=/path/to/lx-music-desktop app/lxsdk/sdk/build.sh   # regenerates resources/ and native/lx_sdk_bundle.c
blood test app/lxsdk
```

Windows: `app\lxsdk\build-quickjs.cmd` does the same with Visual Studio 2022 Build Tools and git. Set `QJS_SRC` to reuse a QuickJS checkout.

`LX_SRC` is a checkout of https://github.com/lyswhut/lx-music-desktop at commit 84b4638 (the one this bundle is built from).
esbuild is installed into `LX_SDK_TOOLS` (default `/tmp/lx-sdk-tools`).

## What works

| Platform | Search | Lyric | Checked |
|---|---|---|---|
| 酷我 kw | yes | yes | Linux, probe; app on Mac |
| QQ音乐 tx | yes (intermittent failure before the retry wait: about 1 in 6 runs, QQ code 2001; the bundle now waits 1 s more per retry) | yes | Linux, probe |
| 酷狗 kg | yes | yes | Linux, probe |
| 咪咕 mg | yes | yes | Linux, probe |
| 网易云 wy | yes (cloudsearch over eapi) | no lyric module | Linux; Mac once |

The test song is 晴天 周杰伦.

## Known limits

- Search and lyric endpoints are unofficial, and can change at any time. Lyric and search may need the user's network.
- Playing a search result needs an imported source script: its link is downloaded whole to a temporary file that is not removed when the app exits. The script stays loaded between requests (one at a time: playing a source after another one loads it again). Scripts that call `btoa`, `atob`, `Buffer` or `URL` fail with a ReferenceError; the fish and xinghai sources do not need them.
- `lx.utils.zlib.inflate` reads zlib-wrapped streams. `deflate` writes stored blocks (valid zlib, no compression), so its bytes differ from zlib's. LX uses deflate only for some Netease request headers.
- RSA is no-padding only (`publicEncrypt` with `RSA_NO_PADDING`, and `utils.crypto.rsaEncrypt`); PKCS1 throws. The Netease weapi path is not checked against the live service.
- Only one background request runs at a time: a second one is refused while the first runs, and once the first finishes, a new request replaces its answer if that answer was not taken yet.
