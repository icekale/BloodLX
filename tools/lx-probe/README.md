# lx-probe

落雪（LX）自定义源兼容的运行时验证：用 QuickJS-ng 加载一个源脚本，执行 `qjs_lx.c` 里的宿主（`lx` 全局对象、定时器、
`lx.request` 经系统 curl 发真实 HTTP），调用脚本的 `musicUrl` 取一首歌的链接，再用 `play-one.sh` 把链接下载并在默认输出上播放。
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

`musicInfo` 必须带平台 ID（酷我用 `songmid` 或 `rid`）和 `interval`（歌长，格式 `mm:ss`）。没有 `interval` 时脚本跳过时长校验，会接受 5 秒的试听片段。脚本本身没有搜索能力。

## 已验证（Linux，2026-12-28）

- 握手：`inited` 声明 wy、tx、kw、kg、mg 五个平台，request handler 已注册。
- `kw` 320k：酷我手机接口给出 320 kbps mp3，脚本的 HEAD 校验通过，下载后由 playback 播放，超过 265 秒仍在播放。
- `kw` 128k 被拒绝：酷我手机接口给的是约 5 秒的试听片段，码率远低于 128k，脚本的校验正确地拒绝了它。

## 捷径和限制

- `lx.request` 用系统 `curl`（经 `posix_spawnp`，不经过 shell），同步阻塞，没有 cookie、代理和连接复用。
- `utils.crypto` 未实现（抛错），所以 wy、tx 这类需要 AES/RSA 的平台不可用。`utils.zlib` 原样返回。
- 一次只等一个请求，超过 30 秒放弃。
- 歌曲 ID 是手工用酷我公开搜索接口查的，只作测试数据，应用里不做平台搜索。
- 播放前整首下载，不是流式播放。下载的文件在播放结束后删除。
- flac 没有取到（酷我 flac 接口返回 410 或超时），未验证。
- 只支持 macOS 和 Linux（`posix_spawn`、`nanosleep`）；Windows 未编译。
