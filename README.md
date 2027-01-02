<img src="app/bloodlx/icon/logo.svg" width="112" alt="BloodLX 的图标：一滴血，也是字母 b，中间是播放键">

# BloodLX

LX Music（[lx-music-desktop](https://github.com/lyswhut/lx-music-desktop)）的 Blood 重写版。

> **非官方。** 与 lyswhut 和 LX Music 项目无关，不使用其名称、图标暗示官方身份。

## 功能

版本 0.1.14，Windows x64 和 macOS arm64。细节和已知限制见 [docs/SPEC.md](docs/SPEC.md)。

- **本地音乐**：“本地与下载”页有“导入文件”“导入文件夹”和“重新扫描”，导入的歌下次启动还在。歌名、歌手、专辑、时长、封面和歌词读自歌曲文件里的标签，没有歌名时用文件名。也可以在启动时传入文件，在 Windows 上还可以把文件或文件夹拖进窗口，或拖到 `BloodLX.exe` 上，这些会直接播放；启动时只给一个文件夹的话，它是这次的“本地音乐”，不自动播放。程序只开一个：再次启动会显示已经打开的窗口，并把文件交给它。更新后直接打开新版就行，还在运行的旧版会自动退出（Windows）。
- **格式**：WAV、FLAC、MP3，以及 AAC-LC 的 M4A 和 AAC。OGG、ALAC、HE-AAC 不支持。
- **播放**：点一行就播放；随机、列表循环、单曲循环；放不出来的歌自动跳到下一首；暂停和继续时淡出淡入；自动放下一首时无缝衔接（下一首已在本机时）；10 段均衡器（调高时自动防爆音）；响度均衡（默认开，可在设置 › 播放里关掉）让不同的歌听起来一样响：响的调低，轻的在不破音的范围内调高；播放页有滚动歌词（歌曲文件里的或旁边的 `.lrc`，都没有时找在线歌词，唱到的一行常能逐字变亮；配错了可以在歌曲菜单里“更换歌词”）、铺满整页的大字歌词、播放列表和封面墙，歌词的字体可以换成系统里装着的任一种。播放页写着正在播放的文件的真实格式和质量；右击一首歌可以检测它是不是有损文件转成的假无损，结果只是参考。
- **在线**：在八个平台搜索歌曲；QQ 音乐的歌手、专辑和歌单搜索、推荐歌单、歌单广场、排行榜和公共电台；WebDAV 网盘。歌的播放地址来自你导入的 LX 自定义音源；酷我的歌先用更快的内置取链，取不到再问音源；没有对应音源时，5sing、网易云、酷狗、QQ 音乐和汽水的免费整曲用内置取链。咪咕和 JOOX 没有内置取链，会员曲目的试听片段不取。一首歌在自己的平台取不到，或者只给试听片段、“登录已过期”之类的提示音时，自动换到别的平台上的同一首歌。歌曲边下边播，播着一首时提前准备好下一首；听过的平台歌曲留在本地，下次直接播放；占多少空间在设置 › 存储与缓存里选。放不出来时，设置 › 常规里可以打开本机的诊断日志，里面没有歌名、密码和完整地址，反馈问题时可以附上。
- **音源**：在设置 › 音源里导入：填网址，填本地文件的路径，或点“浏览”选文件（可以多选）；Windows 上也可以把 `.js` 文件拖进窗口。导入后直接安装并自检，之后可启用、停用、排序和删除。从网址导入的音源会自动更新，可设为每 6 小时、每天（默认）、每周或关闭，也可以点“检查更新”；新脚本用不了时保留旧的。本地导入的脚本仍用原文件，不要删除。
- **下载**（整合自 [go-music-dl](https://github.com/guohuiyuan/go-music-dl)）：单首下载，或多选（可以全选）后一起下载，存到下载文件夹（设置 › 存储里改，默认用户文件夹下的 `Music/BloodLX`），文件名是“歌手 - 歌名”，酷我和 QQ 音乐的歌连同歌词和封面，酷狗、咪咕和网易云的歌连同歌词。“本地与下载”页列出下好的歌，也显示下载进度，可以暂停、继续、重试和取消。
- **汽水音乐**：支持签名 PC 搜索与匿名搜索回退、会员整曲/无损音质选择与 `play_auth` + CENC 解密下载播放、`play_auth` 密钥解包；提供外部 HTTP 签名器（`HttpSignature`）、mssdk `CommandSignature`、抓包固定 `AppCredentials`、本地 Chromium 跑官方 `bdms.js`（`tools/qishui-signer`）、扫码登录（设置 › 账号内直接显示二维码，扫码后自动保存 Cookie，新设备要的短信验证和退出登录也在那里；登录后播放汽水的歌会向该账号上报播放记录，换到别的平台放的也算）/密码登录以及收藏、歌单增删改排序、最近播放与播放上报。完整说明、CLI 用法与已知边界见 [docs/SODA.md](docs/SODA.md)。官方非 AGPL 的 `bdms.js` 等字节安全组件**不随仓库或安装包分发**，仅由用户自备并在运行时加载。
- **列表**：我喜欢、最近播放和自建列表，右击自己歌单里的歌可以上移、下移；可以从落雪的备份（`.lxmc`）导入收藏和列表。“我喜欢”和自建歌单可以备份到 WebDAV 网盘，在别的电脑上恢复（设置 › 网盘）：恢复只补上缺少的，不删除已有的；电脑里的本地歌曲和设置不备份。也可以打开“自动同步”，让几台电脑上的“我喜欢”和自建歌单保持一样，删除也会同步；一次要删很多歌时先问。
- **界面**：外观照 [Lilt](https://github.com/Amamiya23/Lilt) 做，中文和英文，浅色和深色主题。Windows 上有托盘图标、媒体键和任务栏缩略图上的播放按钮，关闭窗口会收进托盘，从托盘菜单退出；设置里可以改成直接退出。Windows 上窗口照上次的大小和位置打开。
- **输出设备**：默认跟随系统，也可以在设置 › 播放里选电脑上的一个；换设备时歌从原处接着放。选中的设备不在时停下并说明，不会从别的设备出声。还没有在接着多个声音设备的电脑上测过。
- **独占输出**（仅 Windows，设置里打开，用选中的输出设备）：每首歌按自己的采样率独占输出，位深用设备接受的最高一档（32、24、16 位），所以调音量和均衡器不会把声音压回 16 位；设备不接受时用共享输出，并在设置里说明。还没有在真实声卡上测过。

设置和音源记录保存在 `Bloodlx` 文件夹里（Windows 在 `%APPDATA%`，其它系统在 `~/.config`）。文件损坏读不了时，原文件改名为 `config.json.broken-1`（或 `sources.json.broken-1`）留在原处，不会被覆盖；连改名也不行时（例如被别的程序占用），这次运行的更改不保存，原文件不动。哪一种都在播放栏里说。

安装包没有签名：Windows 可能提示“Windows 已保护你的电脑”，点“更多信息”›“仍要运行”；macOS 第一次打开会被拦下，在“系统设置 › 隐私与安全性”里点“仍要打开”。

```sh
bloodlx ~/Music      # 扫描该文件夹下的音乐并打开窗口
bloodlx song.m4a     # 打开窗口并播放这个文件，可以给多个
```

## 目录

```
workspace.blood          工作区，固定 Blood 工具链版本
app/bloodlx/             桌面应用包
  package.blood          包清单和版本号
  main.blood             入口：窗口的循环、状态和消息
  shell.blood            侧栏、播放栏和页面外的框；每个页面在自己的文件里
  model/                 曲目、队列、歌词、标签、封面的颜色、本地曲库扫描（可单测）
app/playback/            播放和独占输出（miniaudio）
app/aac/                 AAC 解码
app/lxsdk/               LX 自定义音源、平台搜索和下载（QuickJS-ng、系统 curl）
app/tray/                Windows 托盘、只开一个程序、拖放；系统字体的名字；各系统上的 GBK 文字转换
app/folderpick/          选择文件和文件夹的窗口
docs/SPEC.md             规格：定位、许可边界、切片计划、数据模型、界面尺寸
tools/lx-probe/          落雪（LX）自定义源兼容探针（独立包，见其 README）
tools/windows-start/     在真实的 Windows 程序里按步骤操作并量起播时间（见其 README）
```

## 开发

需要 Blood 0.0.30（在 `workspace.blood` 中固定）：

```sh
export PATH="$HOME/.blood/bin:$PATH"

blood check     # 类型/所有权等检查
blood test      # 测试
blood run       # 打开窗口（需要可用的显示环境）
blood build bloodlx.main -o out/bloodlx
```

Linux 上窗口依赖 Clang 16+、Vulkan 驱动和 wgpu-native v29；没有渲染环境时 `ui.run` 返回 2，check/test 仍可无头运行。详见 Blood 的 [ui README](https://github.com/anomalyco/blood/blob/dev/pkg/ui/README.md)。

## 构建

| 平台 | 产物 | 本地构建（需装有 Blood 0.0.30） |
| --- | --- | --- |
| Windows x64 | `BloodLX.exe` | `pwsh app/bloodlx/build-windows.ps1`，需要 LLVM（clang、lld-link）和带 Windows SDK 的 Visual Studio Build Tools |
| macOS arm64 | `BloodLX.app` | `app/bloodlx/build-macos.sh`，需要 Xcode Command Line Tools 16.3+ |

推送到 GitHub 后，`.github/workflows/build.yml` 会在 `windows-2025` 和 `macos-15` runner 上跑 `blood check`、`blood test`、构建并上传 zip 包（带 sha256）；推送 `v*` 标签会创建 GitHub Release。Linux 上不能交叉编译这两个平台的 `ui` 程序。

## 许可

AGPL-3.0，见 [LICENSE](LICENSE)。用到的第三方项目见 [NOTICE](NOTICE)，它们的许可文本在 [licenses/](licenses/)；两个平台的安装包里都带有这些文件。
