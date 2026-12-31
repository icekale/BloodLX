# BloodLX

LX Music（[lx-music-desktop](https://github.com/lyswhut/lx-music-desktop)）的 Blood 重写版。

> **非官方。** 与 lyswhut 和 LX Music 项目无关，不使用其名称、图标暗示官方身份。

## 当前状态

切片 1 和 2 基本完成，切片 5（音源）进行中（见 [docs/SPEC.md](docs/SPEC.md) 的切片表）。

- 已接上播放层（`app/playback`）：播放、暂停、上一首、下一首、点选、播放全部、随机、播完自动下一首，时间和进度条随播放更新。
- 打开音乐：本地页有“打开文件…”和“选择文件夹…”（Windows 和 macOS）；也可以在启动时传入文件，在 Windows 上还可以把文件或文件夹拖进窗口，或拖到 `BloodLX.exe` 上。打开后直接播放。程序只开一个：再次启动会显示已经打开的窗口，并把文件交给它。
- 设置页有“独占输出”开关（仅 Windows）。开启后每首歌按自己的采样率和位深独占输出；被占用或不支持时回退到共享模式。
- 音源页能导入 LX 自定义音源（本地 `latest.js` 文件路径）：导入前先显示名称、作者、版本、主页和平台，点“安装”才加入，之后可启用或停用；搜索结果的“播放”取该音源的播放地址，下载整首后播放。导入的音源保存在 `Bloodlx/sources.json`（Windows 在 `%APPDATA%`，其它系统在 `~/.config`；启动时自动创建 `Bloodlx` 文件夹，设置、音源记录和从网址下载的脚本放在里面；本地导入的脚本仍用原文件，不要删除。旧版的 `bloodlx` 文件夹在 Linux 上不会自动沿用，需要手动改名），下次启动不用重新导入；文件损坏读不了时，原文件改名为 `config.json.broken-1`（或 `sources.json.broken-1`）留在原处，不会被覆盖；导入后脚本保持加载，播放时直接取链接（同一时间只保留一个脚本，换另一个音源播放时会重新加载）。
- 下载（整合自 [go-music-dl](https://github.com/guohuiyuan/go-music-dl)，见 [docs/SPEC.md](docs/SPEC.md) 切片 8）：在线歌曲的 ⋯ 菜单和榜单、列表里有“下载”，榜单、推荐歌单和各列表页顶部有“全部下载”（一个队列，一首一首取）；存到下载文件夹（设置 › 通用里改，默认用户文件夹下的 `Music/BloodLX`），文件名是“歌手 - 歌名”，同名的歌词（.lrc）和封面一起存。没有导入对应音源时，酷我、5sing、网易云、酷狗和 QQ 音乐的歌用内置取链播放和下载（咪咕暂不支持）；JOOX 可以搜索，播放需要它的账号登录，暂不支持；汽水音乐可按歌名搜索（每次只返回几首到十几首，含只能试听的会员曲），也可粘贴歌曲 ID 或 /track/ 链接；免费整曲可播放和下载，会员曲目只有试听，不取。
- 还没有做：在线曲库（歌单、排行榜）、远程列表（WebDAV）、均衡器、托盘和媒体键、多语言。
- Windows 独占模式还没有在真实声卡上测过（远程桌面的虚拟声卡不支持独占，会回退到共享）。

```sh
bloodlx ~/Music      # 扫描该文件夹下的音乐并打开窗口
bloodlx song.m4a     # 打开窗口并播放这个文件，可以给多个
```

## 目录

```
workspace.blood          工作区，固定 Blood 工具链版本
app/bloodlx/             桌面应用包
  package.blood          包清单（依赖 Blood 自带的 ui）
  main.blood             入口：窗口、状态、消息和界面
  model/                 曲目、队列、本地曲库扫描（不依赖 ui，可单测）
docs/SPEC.md             规格：定位、许可边界、切片计划、数据模型、界面尺寸
tools/lx-probe/          落雪（LX）自定义源兼容探针（独立包，见其 README）
```

## 开发

需要 Blood 0.0.25（在 `workspace.blood` 中固定）：

```sh
export PATH="$HOME/.blood/bin:$PATH"

blood check     # 类型/所有权等检查
blood test      # 测试
blood run       # 打开窗口（需要可用的显示环境）
blood build bloodlx.main -o out/bloodlx
```

Linux 上窗口依赖 Clang 16+、Vulkan 驱动和 wgpu-native v29；没有渲染环境时 `ui.run` 返回 2，check/test 仍可无头运行。详见 Blood 的 [ui README](https://github.com/anomalyco/blood/blob/dev/pkg/ui/README.md)。

## 构建

| 平台 | 产物 | 本地构建（需装有 Blood 0.0.25） |
| --- | --- | --- |
| Windows x64 | `BloodLX.exe` | `pwsh app/bloodlx/build-windows.ps1`，需要 LLVM（clang、lld-link）和带 Windows SDK 的 Visual Studio Build Tools |
| macOS arm64 | `BloodLX.app` | `app/bloodlx/build-macos.sh`，需要 Xcode Command Line Tools 16.3+ |

推送到 GitHub 后，`.github/workflows/build.yml` 会在 `windows-2025` 和 `macos-15` runner 上跑 `blood check`、`blood test`、构建并上传 zip 包（带 sha256）；推送 `v*` 标签会创建 GitHub Release。Linux 上不能交叉编译这两个平台的 `ui` 程序。

## 许可

AGPL-3.0，见 [LICENSE](LICENSE)；第三方许可见 [licenses/](licenses/)，其中 LX Music 的 Apache-2.0 文本在 [licenses/Apache-2.0-LICENSE.txt](licenses/Apache-2.0-LICENSE.txt)，NonsPlayer 的 GPL-3.0 文本在 [licenses/GPL-3.0-LICENSE.txt](licenses/GPL-3.0-LICENSE.txt)。
