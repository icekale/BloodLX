# lx-probe

> 源码已经移到 `app/lxsdk`（C 宿主、SDK 打包、测试）。这里只剩命令行检查 `lx_probe`，通过 `lxsdk` 包运行。
> `lx_probe search 平台 关键词`、`lx_probe lyric kw 歌曲ID`。下面旧的命令里的路径请按 `app/lxsdk` 理解。

落雪（LX）兼容的运行时验证，用 QuickJS-ng 执行：

- **音源脚本**（取链，`musicUrl`）：加载 pdone/lx-music-source 的脚本，宿主提供 `lx` 全局对象、定时器和 `lx.request`（经系统 curl 发真实 HTTP）。
- **平台搜索**（`sdk/`）：把 LX Music 的 `musicSdk` 搜索模块（Apache-2.0）打包成一个 JS 文件，在宿主里运行，Node 的 `crypto`、
  `zlib`、`Buffer` 和桌面请求层由 `sdk/shims/` 里的垫片提供。已移植：酷我、QQ 音乐、酷狗、咪咕的搜索。

用于切片 5 前的验证，不是播放器的一部分，未入主工作区。

源脚本是第三方作品，不随仓库分发；自备脚本（例如 [pdone/lx-music-source](https://github.com/pdone/lx-music-source) 的
`allinone/latest.js`）放在仓库外的目录里使用。

```sh
export PATH="$HOME/.blood/bin:$PATH"
cd tools/lx-probe
./build-quickjs.sh                     # 拉 QuickJS-ng 0.19.0，编成静态库到 vendor/（需要 cmake、C 编译器）
blood build lx_probe.main -o lx_probe

./lx_probe path/to/latest.js           # 握手：脚本声明的平台和音质，request handler 是否注册
./lx_probe path/to/latest.js '{"source":"kw","quality":"320k","musicInfo":{"songmid":"155838074","name":"晴天","singer":"周杰伦","interval":"04:29"}}'
LX_TRACE=1 ./lx_probe ...              # 同时打印每次 HTTP 请求、状态码、响应头和响应体长度

# 端到端：取链、下载、播放到结束（BENCH 是 `blood build --release playback.bench.main -o ...` 的产物）
./play-one.sh path/to/latest.js '{"source":"kw",...}' BENCH     # 第二个参数是 JSON，或者是保存 JSON 的文件路径
```

## 平台搜索（移植 LX Music 的 SDK）

```sh
LX_SRC=/path/to/lx-music-desktop ./sdk/build.sh        # 生成 sdk/build/lx-sdk.js（esbuild 装到 /tmp/lx-sdk-tools）
./lx_probe sdk sdk/build/lx-sdk.js '{"module":"kw.musicSearch","method":"search","args":["晴天 周杰伦",1,3]}'
```

`LX_SRC` 指向 lyswhut/lx-music-desktop 的一个检出（已在 `84b4638` 上验证）。bundle 不入库。

| 平台 | 搜索 | 说明 |
|---|---|---|
| 酷我 kw | 通过 | 结果带 `types`，flac 按搜索的 `N_MINFO` 判断 |
| QQ 音乐 tx | 通过，偶发失败 | 6 次里 1 次失败（LX 自己重试 5 次后仍失败）；原因：QQ 成团返回内层 code 2001（登录提示），LX 立刻重试。bundle 的重试改为每次多等 1 秒 |
| 酷狗 kg | 通过 | |
| 咪咕 mg | 通过 | |
| 网易云 wy | 通过（`sdk/wy-search.js`，Linux 验证；Mac 上验证过一次） | LX 当前的 `song/list/page` 接口返回“搜索结果空”（400）。改用 `/api/cloudsearch/pc`，加密沿用 LX 的 eapi（AES-ECB 加 MD5，不需要 RSA）。音质和大小按 LX 的 `handleResult` 映射。`kxzjoker/163music_search` 没有许可证，是 PHP 服务，没有采用。 |

垫片的范围（`sdk/shims/`）：`crypto`（md5、sha1、AES ECB/CBC，RSA 未实现）、`zlib`（未实现，所以酷我歌词等需要解压的路径会失败）、
`request`（LX 的 httpFetch，JSON 请求体按 JSON 发送）、`Buffer`、`DOMParser`（只做 HTML 实体解码）、`dns` 和 Electron 相关的桩（只抛错，不在搜索路径上）。

歌词：酷我歌词（`kw.lyric.getLyric`）通过，Linux 验证：逐行与逐字歌词共 69 行。解压用 `lx_inflate.c`（RFC 1951、zlib 包装，
`test/inflate_check.py` 与 Python 的 zlib 对照 233 项）。宿主补了 `RegExp.$1..$9`（歌词解析需要，QuickJS 没有）和 Buffer 的字符串 `indexOf`。

调试：`LX_TRACE=1` 打印 HTTP 请求、状态码和响应头；`LX_TRACE_BODY=文件` 把最后一次响应体存到文件。

`musicInfo` 必须带平台 ID（酷我用 `songmid` 或 `rid`）和 `interval`（歌长，格式 `mm:ss`）。没有 `interval` 时脚本跳过时长校验，会接受 5 秒的试听片段。脚本本身没有搜索能力。

## 已验证（Linux，2026-12-28）

- 握手：`inited` 声明 wy、tx、kw、kg、mg 五个平台，request handler 已注册。
- `kw` 320k：酷我手机接口给出 320 kbps mp3，脚本的 HEAD 校验通过，下载后由 playback 播放，超过 265 秒仍在播放。
- `kw` 128k 被拒绝：酷我手机接口给的是约 5 秒的试听片段，码率远低于 128k，脚本的校验正确地拒绝了它。

## 取链的结果（音源脚本，kw 晴天 228908，flac）

| 脚本 | 返回的 flac 链接 | HEAD 检查 |
|---|---|---|
| fish、helloworld、hyw、qingliang | 酷我 `car-er.kuwo.cn`，`bitrate$2000&format$flac` | 200，audio/x-flac |
| allinone、feichangdao、suyin | oiapi 中转的缓存链接，同一个地址反复返回 | 410 |
| doubao、qdy、changqing、xinglan、jiexiang | 实际是 mp3 或 JSON 跳转 | 不是 flac |
| huanyin、xinghai、yuningxi、huibq | 超时或解析失败（2026-12-31：yuningxi 在 BloodLX 里能取到酷我 320k，huibq 仍超时） | |

酷我官方接口 `br=2000kflac` 也直接返回完整 flac（audio/x-flac，约 53 MB，24 位，44.1 kHz），
播放层解码正常（约 1983 倍实时）。

LX Music 能播 flac，是因为它用的音源返回的是有效的 flac 链接。LX 应用本身不生成链接，它只检查返回的是不是 http(s) 地址、
长度是否不超过 2048 字符，不检查文件内容。取链失败时，它还会去找同一首歌在其他平台的版本（`getOtherSource`）。

## 捷径和限制

- `lx.request` 用系统 `curl`（经 `posix_spawnp`，不经过 shell），同步阻塞，没有 cookie、代理和连接复用。
- `utils.crypto` 未实现（抛错），所以 wy、tx 这类需要 AES/RSA 的平台不可用。`utils.zlib` 原样返回。
- 一次只等一个请求；单次 `lx.request` 默认 20 秒超时（脚本可设更长）。
- 歌曲 ID 是手工用酷我公开搜索接口查的，只作测试数据，应用里不做平台搜索。
- 播放前整首下载，不是流式播放。下载的文件在播放结束后删除。
- flac 没有取到（酷我 flac 接口返回 410 或超时），未验证。
- 只支持 macOS 和 Linux（`posix_spawn`、`nanosleep`）；Windows 未编译。
