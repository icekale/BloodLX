# BloodLX

LX Music（[lx-music-desktop](https://github.com/lyswhut/lx-music-desktop)）的 Blood 重写版。

> **非官方。** 与 lyswhut 和 LX Music 项目无关，不使用其名称、图标暗示官方身份。

## 当前状态

只有骨架：一个能打开的窗口和一条测试。核心功能尚未开始。

## 目录

```
workspace.blood          工作区，固定 Blood 工具链版本
app/bloodlx/             桌面应用包
  package.blood          包清单（依赖 Blood 自带的 ui）
  main.blood             入口：窗口、状态与消息（目前是占位）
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

## 许可

Apache License 2.0，见 [LICENSE](LICENSE)；第三方许可见 [licenses/](licenses/)。
