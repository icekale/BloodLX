# BloodLX

LX Music（[lx-music-desktop](https://github.com/lyswhut/lx-music-desktop)）的 Blood 重写版。

> **非官方。** 与 lyswhut 和 LX Music 项目无关，不使用其名称、图标暗示官方身份。

## 当前状态

切片 1 进行中（见 [docs/SPEC.md](docs/SPEC.md)）：曲目、队列模型，本地文件夹扫描，侧边栏、曲目列表、播放栏界面。还不能发声，音频输出在切片 2。

```sh
bloodlx ~/Music      # 列出该文件夹下的音乐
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

Apache License 2.0，见 [LICENSE](LICENSE)；第三方许可见 [licenses/](licenses/)。
