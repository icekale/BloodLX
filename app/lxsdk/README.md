# lxsdk

LX Music's platform search and lyrics, for BloodLX. Two parts:

- `native/`: a C host (QuickJS-ng 0.19.0) that runs the SDK bundle. It provides the `lx` global object, timers, HTTP
  (`lx.request`) over connections that stay open for the next request (`lx_http.c`: the system's libcurl, or WinHTTP on Windows) and through the
  system curl for what they leave to it, crypto (MD5, SHA-1, AES ECB and CBC, random bytes), inflate, and background requests
  on three lines, one at a time on each (`lx_sdk_start`, `lx_sdk_poll`, `lx_sdk_take`; `lx_fetched` says how far a download on the first line is). Beside them, one
  curl can download a batch of pictures into a folder (`lx_pics_start`, `lx_pics_poll`, `lx_pics_stop`), and one each the song that plays
  and the one that is saved (`lx_song_start`, `lx_song_poll`, `lx_song_whole`, `lx_song_end`; `lx_songs_on` says how many still run).
- `sdk/`: the build of the SDK bundle from LX Music's `musicSdk` modules (Apache-2.0), with shims for the Node and desktop
  modules they import. It also has modules of ours: `image.fetch` (`sdk/shims/image.js`), which returns a picture's bytes as hex text,
  `tx.pages` (`sdk/shims/qq.js`), what QQ Music's charts, playlists, artists and albums show, and `search.words` (`sdk/shims/words.js`),
  the hot words and suggestions of all five platforms. Output: `resources/lx-sdk.js` and `native/lx_sdk_bundle.c` (the same bundle as a
  C array, compiled into the host, so nothing is read from disk at run time).

`lxsdk.blood` is the Blood API: `search`, `lyric` (blocking), and `begin_search`, `begin_lyric`, `poll` (background).
A lyric has its text, its translation and, from Kuwo, QQ Music and Kugou and for some songs from Migu, the text once more with the time of each word.
A picture takes two requests: `begin_picture` gives the platform's address for the song (its `pic` method), and `begin_image`
gives the bytes at that address as hex, which `hex_bytes` reads back; both are read with `poll_text`.
The covers of a whole list come faster with `begin_pictures` (`pictures.blood`): up to 32 addresses at once, each into a file.
The song that plays, and one that is saved, come with `begin_song` (`songfile.blood`) beside every other request, so a song can be read while it comes.
A line that breaks is taken up again up to three times.

The pages of a player have background requests of their own, each with its `poll_...`, and an `..._of` that reads the text of an answer:

| Shows | Requests |
|---|---|
| more of a search | `begin_search_page` |
| QQ Music's charts | `begin_boards`, `begin_board` |
| QQ Music's public radios | `begin_radios`, `begin_radio` |
| QQ Music's playlists | `begin_lists` (recommended, or by tag), `begin_list_tags`, `begin_list_search`, `begin_list_songs` |
| QQ Music's artists and albums | `begin_artists`, `begin_artist`, `begin_artist_albums`, `begin_albums`, `begin_album` |
| hot words and suggestions, all five platforms | `begin_hot_words`, `begin_suggestions` |

The first page is 1, and a page past the last one is an empty list.

## Build

```sh
app/lxsdk/build-quickjs.sh                          # QuickJS into vendor/ (cmake and a C compiler)
LX_SRC=/path/to/lx-music-desktop app/lxsdk/sdk/build.sh   # regenerates resources/ and native/lx_sdk_bundle.c
blood test app/lxsdk
(cd app/lxsdk && python3 -I test/http_check.py /tmp/http_tool)   # requests beside those of curl; the first lines of the file say how to build the tool
node app/lxsdk/test/pages_check.mjs                 # our QQ pages, hot words, suggestions and Kuwo's lyric on cut answers, without a network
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
| 网易云 wy | yes (cloudsearch over eapi) | not here: no lyric module. BloodLX reads NetEase's public lyric address itself (`netease_lyric_of` in `app/bloodlx/musicdl.blood`) | Linux; Mac once |

The test song is 晴天 周杰伦.

## Known limits

- Search and lyric endpoints are unofficial, and can change at any time. Lyric and search may need the user's network.
- When QQ Music's charts do not answer within 8 s, LX's own list stands in: 25 names, no pictures or songs. QQ takes 1 to 4 s to search for artists or albums, and an album gives its first 500 songs.
- LX's playlist sorts 最热 and 最新 are none: it asks QQ for the tags 3 and 2, English and Cantonese songs. Only 推荐 is what it says.
- Kugou's hot words are a handful of topics, asked over http: its real list wants a device id.
- Playing a search result needs an imported source script: its link is downloaded whole to a temporary file that is not removed when the app exits. The script stays loaded between requests (one at a time: playing a source after another one loads it again). Scripts that call `btoa`, `atob`, `Buffer` or `URL` fail with a ReferenceError; the fish and xinghai sources do not need them.
- `lx.utils.zlib.inflate` reads zlib-wrapped streams. `deflate` writes stored blocks (valid zlib, no compression), so its bytes differ from zlib's. LX uses deflate only for some Netease request headers.
- RSA is no-padding only (`publicEncrypt` with `RSA_NO_PADDING`, and `utils.crypto.rsaEncrypt`); PKCS1 throws. The Netease weapi path is not checked against the live service.
- Only one background request runs at a time: a second one is refused while the first runs, and once the first finishes, a new request replaces its answer if that answer was not taken yet.
