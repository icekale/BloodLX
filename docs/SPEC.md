# BloodLX 规格

状态：草案 v0.1（2026-12-28）

## 定位

BloodLX 是用 Blood 写的跨平台（Windows x64、macOS arm64）可扩展音乐播放器。

- **模型参考 any-listen**：本地列表、远程列表（WebDAV）、在线源全部通过“音源”接入，播放器本身不绑定任何一家音乐服务。
- **界面参考汽水音乐官方客户端和 SodaM 的 UI 规范**：层级、密度、播放栏结构、播放页比例。
- 汽水音乐等在线服务以后作为一个音源接入，不写进核心。

## 许可边界

BloodLX 采用 AGPL-3.0。

- NonsPlayer（GPL-3.0）的代码和歌词规则可以复制或移植进 BloodLX，组合作品按 AGPL-3.0 发布。复制时保留原文件的版权声明，并在 NOTICE 中写明来源。
- mygo-music（AGPL-3.0）的代码和动效可以复制进 BloodLX。复制时保留原文件的版权声明，并在 NOTICE 中写明来源。
- LX Music（Apache-2.0）的平台搜索代码保留其 Apache-2.0 许可文本，见 `licenses/Apache-2.0-LICENSE.txt`。
- any-listen（AGPL-3.0 加禁止商用条款）只能参考公开的功能、交互和尺寸，不复制、不改写它的代码、文档原文和素材。禁止商用条款与 AGPL 和 GPL-3.0 都冲突，所以这一条仍然有效。SodaM（AGPL-3.0-or-later）目前也只参考，是否允许复制尚未决定。
- 汽水音乐的 logo、图标、文案和图片都不使用。
- 如果以后要兼容 any-listen 的扩展包，扩展跑在独立进程或独立运行时里，BloodLX 只实现它的公开协议。

## 功能（按切片交付）

| 切片 | 内容 | 状态 |
| --- | --- | --- |
| 1 | 规格；曲目、列表、队列模型；本地文件夹扫描；界面骨架（侧边栏、列表、播放栏） | 基本完成：列表模型未做 |
| 2 | 音频输出：macOS 用 CoreAudio，Windows 用 WASAPI；FLAC/WAV 解码（Blood `flac` 包），MP3/AAC 走系统解码器；进度、拖动、音量 | 基本完成：解码用 miniaudio，WAV、FLAC、MP3 可播，AAC 未支持；真实声卡上的独占输出未测 |
| 3 | 列表持久化（默认、我喜欢、最近播放、自建列表）；配置文件；浅色/深色主题 | 部分完成：导入的音源已保存；列表和设置还没保存 |
| 4 | 播放页：封面取色、歌词滚动、歌词与队列视图切换 | 部分完成：播放页、封面、歌词滚动、歌词与待播放标签切换已做；封面取色未找到实现 |
| 5 | 音源系统：音源清单格式、导入向导、启用和停用、试听校验；落雪（LX）自定义源兼容（内嵌 QuickJS，见下文） | 进行中：本地导入、导入前确认、保存、启用和停用、删除、最近一次出错原因、播放已做；URL 导入、自检未做 |
| 6 | 远程列表（WebDAV）；搜索；歌单和排行榜 | 部分完成：在线搜索已做；WebDAV、歌单和排行榜未做 |
| 7 | 10 段均衡器、系统托盘、媒体键、中英文界面 | 未开始 |

## 数据模型

模型取自 any-listen 的公开类型定义，按 Blood 的写法重新设计。

- **Track**：`id`、`name`、`singer`、`album`、`interval_ms`、`source`（`local` 或音源 id）、`path`（本地文件）。在线曲目另带音源自己的字段。
- **List**：分 `default`（默认列表）、`love`（我喜欢）、`last_played`（最近播放）三个固定列表，以及用户列表。用户列表分 `general`（普通）、`local`（本地文件夹）、`remote`（WebDAV 等）、`online`（来自在线歌单）四种类型。
- **Queue**：曲目序列、当前位置和播放模式。播放模式有列表循环、单曲循环、随机三种。单曲循环只对“播完自动下一首”生效；用户主动点下一首时照常前进。

## 音源（切片 5）

导入音源这一步要清楚、可验证：

1. 只认一种清单格式，带 `id`、`name`、`version`、`author`、`homepage`、权限（`internet`、`player`、`music_list`）和能力列表（搜索、取歌曲地址、取歌词、取封面、歌单、排行榜）。
2. 导入支持本地文件和 URL 两种方式。导入前先显示来源、作者、所需权限和能力，用户确认后才安装。
3. 安装后立刻跑一次自检：搜索一首固定歌曲、取地址、试听 3 秒。哪一步失败就标出哪一步。
4. 每个音源都能单独启用、停用、删除，并显示最近一次出错的原因。

运行方式待定，切片 5 开始前再决定：一种是声明式音源（HTTP 请求加 JSON 字段映射，由 Blood 直接执行），另一种是在独立进程里跑 JS 扩展。

### 落雪（LX）自定义源兼容

目标：兼容 lx-music 自定义源脚本，例如 [lx-ms.pages.dev](https://lx-ms.pages.dev) 和 [pdone/lx-music-source](https://github.com/pdone/lx-music-source) 上的 `latest.js`。

- 源是单个 UTF-8 JS 文件（ES6+），头部注释给出 `@name`、`@description`、`@version`、`@author`、`@homepage`。
- 宿主提供 `globalThis.lx`：`version`、`env`（`desktop`）、`currentScriptInfo`、`EVENT_NAMES`（`request` / `inited` / `updateAlert`）、`on`、`send`、`request`（不受跨域限制的 HTTP），以及 `utils.buffer`、`utils.crypto`（AES、RSA、MD5、randomBytes）、`utils.zlib`（inflate / deflate）。
- 握手：脚本 `send('inited', {sources})` 声明平台（`kw`/`kg`/`tx`/`wy`/`mg`/`local`）、actions 和音质（`128k`/`320k`/`flac`/`flac24bit`）；应用通过 `on('request', handler)` 回调取 `musicUrl` / `lyric` / `pic`，回调必须返回 Promise。取链结果要求是 http(s) URL 且不超过 2048 字节。
- **兼容边界**：自定义源只提供 `musicUrl`（`local` 还提供 `lyric` / `pic`）。搜索、曲目/歌手/专辑信息和非 local 的歌词、封面来自 LX 内置平台接口，源脚本本身不提供。BloodLX 需要另做歌曲信息来源（平台接口，或导入 LX 歌单/备份数据提供 `musicInfo`），否则导入了源也没有歌可播。
- **宿主全局对象不能只有 `lx`**：实测 `allinone`、`xinghai` 用到 `setTimeout` / `clearTimeout`。宿主已提供这两个函数，定时器由事件循环触发；`URL`、`btoa`、`atob`、`Buffer` 不提供，取链时 `fish` 和 `xinghai` 用不到它们（见 `app/lxsdk/README.md`）。
- **运行方式**：内嵌 QuickJS-ng（C 库，经 Blood FFI 调用）。每个源在独立上下文或进程里运行，设置内存上限、栈上限和超时中断；`lx.request` 由宿主实现，源不能直接访问文件系统或进程。
- **许可**：源脚本是第三方作品，不打包进仓库，由用户通过 URL 或本地文件导入。

QuickJS 验证（2026-12-28，探针在 `tools/lx-probe/`；正式实现已在 `app/lxsdk/`）：

- QuickJS-ng 0.19.0 静态编进探针（`libqjs.a`，不需要运行时共享库）。宿主提供 `lx`、`setTimeout`（由循环真正触发）和 `lx.request`（经系统 curl 发真实 HTTP，返回状态码、响应头和响应体）。
- 脚本初始化成功，收到 `inited`：平台 `wy`/`tx`/`kw`/`kg`/`mg`，音质 `128k`/`320k`/`flac`（`mg` 只有 `128k`/`320k`），并注册了 request handler。
- 取链（Linux，真实网络）：`kw` 320k 经酷我手机接口得到 320 kbps mp3，脚本自己的 HEAD 校验通过，下载后由 playback 播放，超过 265 秒仍在播放。`kw` 128k 被脚本拒绝，因为酷我给的是约 5 秒的试听片段（码率远低于 128k），这是脚本的校验在正常工作。
- 歌曲必须带平台 ID（酷我的 `songmid` 或 `rid`）。脚本本身没有搜索能力，所以只靠歌名取不到链接。
- Blood 包加载只接受普通文件，不跟随符号链接。
- 当时未验证：`utils.crypto`、`flac` 取链（酷我 flac 接口返回 410 或超时）、Windows 上编译 QuickJS、其他源脚本（`fish` 686 KB）。
- 后续状态（2026-12-29，本次会话的验证，未入仓库）：`utils.crypto` 的 MD5、AES、随机数已在 `app/lxsdk` 实现，RSA 未实现，所以网易 weapi 路径不可用；`fish` 整首验证过；`xinghai` 没有卡密时只给约 15.7 秒试听，没有绕过许可闸门。
- 复现：`cd tools/lx-probe && ./build-quickjs.sh`，再按该目录 README 运行握手、取链和 `play-one.sh`；`vendor/` 和二进制不入库。

### 导入落雪收藏和配置（未排期）

目标：用户从落雪音乐导出备份后，可以把其中的收藏列表、自建歌单和设置导入 BloodLX，不用重新整理。

- 依赖切片 3（列表持久化、配置文件）；歌曲来源依赖切片 5 的音源或平台接口，只导入收藏和设置时不需要音源。
- 备份文件的结构（字段、版本差异、是否加密）还没调研，实现前先用真实导出文件确认，不凭记忆写解析器。
- 导入是一次性的，不做双向同步；导入时已有同名列表的处理方式（合并或新建）由实现时决定。
- 不导入落雪的账号、令牌和第三方平台登录信息。

## 界面

尺寸取自 SodaM 公开的 UI 规范，单位是逻辑像素。

- 启动窗口 980 × 640，最小 900 × 560
- 侧边栏宽 216，底部播放栏高 76
- 间距 4 / 8 / 12 / 16 / 24 / 32；圆角 6 / 8 / 12 / 999
- 侧边栏：品牌名，下面是“发现”“音源”“设置”三个固定入口，再下面是“我的音乐”分组（本地音乐、我喜欢、最近播放、用户列表）
- 播放栏：左侧是封面、歌名和歌手；中间是上一首、播放/暂停、下一首和进度；右侧是播放模式、音量和队列
- 播放页：封面宽 `min(40vh, 30vw)`；歌词列宽 `30vw`，限制在 300 到 500 之间；两者间距约 50
- 列表：正在播放的行高亮；长列表只渲染可见行（等 Blood `ui` 的虚拟列表可用后切换）

## 架构

按 Bloodify 的分层方式：

- `model/`：纯数据和状态机，包括曲目、列表、队列和曲库扫描。不依赖 `ui`，全部可以单测。
- `main.blood` 加 `draw`/`on`：窗口状态和消息。渲染路径上不做 IO。
- 播放器线程（切片 2）：解码、均衡器、音频输出，通过 channel 和界面线程通信。
- 音源线程（切片 5）：网络请求和音源执行。结果带请求序号，过期的结果直接丢弃。
