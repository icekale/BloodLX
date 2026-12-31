# bloodlx-shot

离线把 BloodLX 的页面画成 PNG，用来逐页看界面。不是播放器的一部分。

## 运行

```sh
tools/bloodlx-shot/shot.sh                 # 输出到 /tmp/bloodlx-shots/shot/
tools/bloodlx-shot/shot.sh 某个目录         # 输出到指定目录
```

脚本先在仓库根目录运行 `blood run bloodlx_shot.main`，把每个状态画成原始 BGRA 帧，再用 `png.py`（只用标准库）转成 PNG。
没有设置 `BLOOD_CC` 而 `/usr/bin/clang-19` 存在时，脚本使用它。
每次运行都会先删掉旧的图，失败时不会留下旧图。

## 四张图，外加舞台的两种风格、歌词滑动的三张、在线歌词的两张、有封面的一张，以及封面飞行和对照的六张

| 输出文件 | 状态 |
|---|---|
| `/tmp/bloodlx-shots/shot/library.png` | 本地与下载页，播放页关闭，正在播放第 2 首 |
| `/tmp/bloodlx-shots/shot/love.png` | 我喜欢页：页头的封面是一颗心，下面是五首歌（固定数据） |
| `/tmp/bloodlx-shots/shot/search.png` | 搜索页的「综合」：和搜索词同名的歌手、五首示例单曲（标题旁是八个平台，选中酷我）和两张专辑（固定数据，不联网，没有图片） |
| `/tmp/bloodlx-shots/shot/search-loading.png` | 搜索页的「单曲」，搜索进行中：灰色的占位行，没有结果（固定数据） |
| `/tmp/bloodlx-shots/shot/search-start.png` | 搜索页，搜索之前：左边是最近搜索，右边是热门搜索（固定数据） |
| `/tmp/bloodlx-shots/shot/square.png` | 歌单广场：「推荐」和六个分类，下面是和首页相同的五张歌单（固定数据，不联网） |
| `/tmp/bloodlx-shots/shot/song-menu.png` | 搜索页的「单曲」，第 2 首的右键菜单，用按键走到「添加到歌单」并打开它的子菜单（`OVER_SHOTS`，由应用自己的消息打开） |
| `/tmp/bloodlx-shots/shot/new-playlist.png` | 搜索页上的「新建歌单」对话框：名称为空，「创建」不可用 |
| `/tmp/bloodlx-shots/shot/batch.png` | 搜索页的「单曲」，多选中：选了第 1、3、4 首，页面上方是「已选 3 首」，下方是操作条 |
| `/tmp/bloodlx-shots/shot/toasts.png` | 搜索页，两条短消息叠在播放条上方 |
| `/tmp/bloodlx-shots/shot/play-lyric.png` | 播放页，歌词标签（`now_open`，`now_tab` 0），播放位置 23.275 秒，正唱的 Gulls 一行停在窗格高度的 30% 处 |
| `/tmp/bloodlx-shots/shot/play-lyric-large.png` | 同 `play-lyric.png`，歌词字号 38 点（`lyric_size`），译文关闭（`show_translation` false），标签右侧的字号滑块在对应位置 |
| `/tmp/bloodlx-shots/shot/play-stage.png` | 播放页，舞台标签（`now_tab` 1），流光风格（`stage_style` 0，默认），播放位置 23.275 秒，停在 counting 一词中间 |
| `/tmp/bloodlx-shots/shot/play-stage-steps.png` | 同上，云阶风格（`stage_style` 1，mygo 的 partita），同一位置 |
| `/tmp/bloodlx-shots/shot/play-stage-tilt.png` | 同上，倾诉风格（`stage_style` 2，mygo 的 tilt，带火花），播放位置 22.700 秒，counting 的第一个字刚唱过 0.18 秒，火花还在飞；见 `SHOT_SPARK_POS_MS` |
| `/tmp/bloodlx-shots/shot/play-up-next.png` | 播放页，待播放标签（`now_tab` 2） |
| `/tmp/bloodlx-shots/shot/play-cover.png` | 播放页，待播放标签（`now_tab` 2），第 4 首 Paper Kites（`fixtures/kites/cover.jpg`，有封面）；播放页的封面和播放条的封面都是这张图 |
| `/tmp/bloodlx-shots/shot/play-lyric-online.png` | 歌词标签，第 3 首（没有 .lrc，歌词来自在线，见 `fixtures/online/`，带译文），播放位置 12.6 秒，正唱的 The last ferry 一行紧接在第一行下面，不在 30% 处：`lyric_rest_tops` 把正唱的行放在窗格高度的 30% 与它上面各行高度中较小的一个，这里它上面只有一行 |
| `/tmp/bloodlx-shots/shot/play-lyric-no-match.png` | 歌词标签，第 5 首（没有 .lrc，在线没有匹配），“这首歌暂时没有歌词。”下面是原因 |
| `/tmp/bloodlx-shots/shot/play-cover-online.png` | 播放页，待播放标签（`now_tab` 2），第 3 首 Night Ferry 没有封面，在线搜索取到的封面是 `fixtures/online/cover.jpg`（`kites/cover.jpg` 的副本，代替在线返回的图片）；播放页的封面和播放条的封面都是这张图 |
| `/tmp/bloodlx-shots/shot/play-cover-stale.png` | 同上，正在播放第 5 首 Low Tide（没有封面），而那张在线封面是为第 3 首取到的：第 5 首显示占位图，不显示第 3 首的封面 |
| `/tmp/bloodlx-shots/shot/play-lyric-glide-0.png` | 歌词标签，正唱的行从 Gulls 换到 Every（26.8 秒起）的那一刻，窗口还在原处 |
| `/tmp/bloodlx-shots/shot/play-lyric-glide-100.png` | 同上，换行后 100 ms，窗口在两个位置之间 |
| `/tmp/bloodlx-shots/shot/play-lyric-glide-250.png` | 同上，换行后 250 ms，Every 已落在 30% 处 |
| `/tmp/bloodlx-shots/shot/play-lyric-fly-0.png` | 歌词标签，播放页刚打开（动画时刻 1.000 s）：封面在底栏封面的位置，底栏的封面隐去 |
| `/tmp/bloodlx-shots/shot/play-lyric-fly-mid.png` | 同上，打开后 91 ms，弹簧走到一半（`FLY_MID_NS`，t ≈ 0.50）：封面在底栏与页面的位置之间，左上角约 165, 424，174 点见方（`morph_rect`） |
| `/tmp/bloodlx-shots/shot/play-lyric-fly-rest.png` | 同上，打开后 3 s，页面静止；与 `play-lyric.png` 逐字节相同 |
| `/tmp/bloodlx-shots/shot/play-cover-lyric.png` | 歌词标签，第 4 首 Paper Kites（有封面），静止，作为下一张的对照 |
| `/tmp/bloodlx-shots/shot/play-cover-fly-mid.png` | 同上，封面（图片）飞行到一半（91 ms）：从底栏飞到页面，左上角约 165, 424，174 点见方，圆角 9 pt（`morph_radius`），图片随矩形放大，不是裁切 |
| `/tmp/bloodlx-shots/shot/play-cover-fly-rest.png` | 同上，打开后 3 s，页面静止；与 `play-cover-lyric.png` 逐字节相同 |
| `/tmp/bloodlx-shots/shot/play-wall.png` | 壁纸标签（`now_tab` 3，`WALL_TAB`），五首的队列：正在播放的第 2 首 Small Boats 带白圈、放大并有阴影；第 4 首 Paper Kites 有封面（`fixtures/kites/cover.jpg`），其余四首是占位图，第 5 首在第二行第一列 |
| `/tmp/bloodlx-shots/shot/play-wall-online.png` | 同上，第 3 首 Night Ferry 没有封面，在线封面是 `fixtures/online/cover.jpg`（`SHOT_ONLINE_AT`），它显示在该格上 |
| `/tmp/bloodlx-shots/shot/charts.png` | 排行榜页：前四个榜单的卡片，流行指数榜有前三首歌；下面是「全部榜单」的五个榜单。固定数据，不联网，没有图片，所以封面是写着榜名的色块 |
| `/tmp/bloodlx-shots/shot/lists.png` | 首页，只有歌单（固定数据，不联网）。这份数据没有可用音源，所以问候下面有「还没有可用的音源」的提示和「去设置音源」链接 |
| `/tmp/bloodlx-shots/shot/lists-open.png` | 打开的一张歌单：页头有播放、随机播放、批量和收藏的心形，下面是三首歌（固定数据，不联网） |
| `/tmp/bloodlx-shots/shot/settings.png` | 设置页的开头：外观组，和播放与音质组的前几行 |
| `/tmp/bloodlx-shots/shot/settings-eq.png` | 设置页滚到「均衡器」：十段滑块和「全部归零」；下面是歌词组和音源组的开头 |
| `/tmp/bloodlx-shots/shot/settings-remote.png` | 设置页滚到「网盘」：地址、账号和密码三个输入框，密码只显示为圆点（示例地址和假账号，不是真实的）；下面是应用与更新组 |
| `/tmp/bloodlx-shots/shot/settings-keys.png` | 设置页滚到「快捷键」：每行是说明和按键，十五行中看得到前十一行 |
| `/tmp/bloodlx-shots/shot/sources.png` | 设置页滚到「音源」：三个示例音源（示例名字），每行有版本、平台、文件、上次失败的原因、上移下移、删除和开关；下面是默认搜索平台 |
| `/tmp/bloodlx-shots/shot/sources-import.png` | 同上，导入中：六步停在第 3 步「确认」，示例音源 D 等待安装 |
| `/tmp/bloodlx-shots/shot/sources-result.png` | 同上，导入结束：六步停在第 6 步「结果」 |
| `/tmp/bloodlx-shots/shot/library-en.png` | 同 `library.png`，界面语言为 English（`lang` En） |
| `/tmp/bloodlx-shots/shot/play-lyric-en.png` | 同 `play-lyric.png`，界面语言为 English |
| `/tmp/bloodlx-shots/shot/charts-en.png` | 同 `charts.png`，界面语言为 English |
| `/tmp/bloodlx-shots/shot/lists-en.png` | 同 `lists.png`，界面语言为 English |
| `/tmp/bloodlx-shots/shot/settings-en.png` | 同 `settings.png`，界面语言为 English |
| `/tmp/bloodlx-shots/shot/sources-import-en.png` | 同 `sources-import.png`，界面语言为 English |

## 880 × 580：窄窗口（最小可用尺寸）

| 输出文件 | 状态 |
|---|---|
| `/tmp/bloodlx-shots/shot/narrow-library.png` | 本地与下载页 |
| `/tmp/bloodlx-shots/shot/narrow-love.png` | 我喜欢页 |
| `/tmp/bloodlx-shots/shot/narrow-song-menu.png` | 歌曲菜单：右边放不下子菜单时，子菜单开在左边 |
| `/tmp/bloodlx-shots/shot/narrow-new-playlist.png` | 「新建歌单」对话框 |
| `/tmp/bloodlx-shots/shot/narrow-batch.png` | 多选的两条操作条 |
| `/tmp/bloodlx-shots/shot/narrow-toasts.png` | 两条短消息 |
| `/tmp/bloodlx-shots/shot/narrow-lists.png` | 首页，问候下面有「还没有可用的音源」的提示 |
| `/tmp/bloodlx-shots/shot/narrow-charts.png` | 排行榜页 |
| `/tmp/bloodlx-shots/shot/narrow-settings.png` | 设置页的开头：外观组 |
| `/tmp/bloodlx-shots/shot/narrow-settings-en.png` | 同上，English |
| `/tmp/bloodlx-shots/shot/narrow-settings-keys.png` | 设置页滚到「快捷键」，看得到前七行 |
| `/tmp/bloodlx-shots/shot/narrow-play-lyric.png` | 全屏播放页，歌词：封面缩到 137 点，歌词窗格 380 点 |
| `/tmp/bloodlx-shots/shot/narrow-play-stage.png` | 全屏播放页，舞台：放不下封面，舞台 520 点 |
| `/tmp/bloodlx-shots/shot/narrow-play-up-next.png` | 全屏播放页，待播放 |
| `/tmp/bloodlx-shots/shot/narrow-play-wall.png` | 全屏播放页，壁纸：放不下封面 |

上面第一张表的图是 1180 × 780（`WINDOW_W`、`WINDOW_H`，起始窗口）；`narrow-*` 是 880 × 580（`WIN_MIN_W`、`WIN_MIN_H`）。`shot.sh` 按文件名前缀 `narrow-` 选尺寸，两组尺寸都写死在脚本里，必须与 `app/bloodlx/theme.blood` 一致。`blood test` 里的 `shot.sh's 1180 x 780 …` 与 `shot.sh's 880 x 580 …` 两个测试只检查应用里的常量，脚本里写死的尺寸没有测试覆盖，改动时要一起看。

## 状态从哪里来

- `app/bloodlx/shot/main.blood` 的 `shot_state` 设置 `now_open`、`now_tab`、`position_ms`（`SHOT_POS_MS`）和播放中的曲目（`SHOT_AT`）。歌词用应用自己的 `refresh_lyric` 读取。
- 画面是应用自己的 `bloodlx.draw`：`ui.Window.open` 离屏打开 Headless 表面，`Scene.step_host_with` 排版和绘制，`present_offscreen` 提交，`read_pixels` 读回 BGRA。
- `fixtures/queue.tsv`：五首虚构曲目（id、名称、歌手、专辑、长度毫秒、文件名，制表符分隔）。第 4 首的文件在 `fixtures/kites/` 里，那里的 `cover.jpg` 是它的封面（虚构的风筝画，只有它有封面）；其余曲目的文件夹里没有封面。`fixtures/song.lrc`：虚构歌词，带译文，33.5 秒处有一个空行（间奏）。两者都不是真实歌曲。
- `fixtures/online/cover.jpg`：在线封面的替身，见上表的 `play-cover-online.png`。
- 窄窗截图用 `render_at` 以 `WIN_MIN_W`、`WIN_MIN_H` 打开。`narrow-play-*` 是全屏页。固定数据与 1180 的截图相同。

## 中文字体

应用的文字只用内置字槽 0–15，这些字槽由 fontconfig 的 `sans-serif` 决定；后备字体固定为 DejaVu Sans，没有中文字形。
`ui.Window.font` 只能注册 `ui.FACE_USER`（16）及以上的字槽，应用从不使用它们，所以在窗口上注册中文字体不会改变画面。

因此 `shot.sh` 只为自己的 `blood run` 进程设置 `FONTCONFIG_FILE=tools/bloodlx-shot/fonts.conf`，让 `sans-serif` 优先 Noto Sans CJK SC（`fonts-noto-cjk`）。应用代码不做任何改动。
`fc-match :lang=zh` 报的是 DejaVu Sans，它并不含中文，所以字体按字形覆盖面选定，而不是按这个命令的结果。

代价：截图里的西文也用 Noto Sans CJK 画，字形与 DejaVu 不同。
真实的 Linux 应用没有这份配置，中文仍会画成方框，那是 `pkg/ui` 的 Linux 文字后备问题，不在本工具范围内。

## 运行条件和现状

Linux 版 `ui` 宿主需要下面三组，缺一样都画不出正确的页面。这台 WSL 上三组都已安装，四张图都能画出，中文显示为文字：

- 窗口协议头文件：`wayland-client.h`、`xcb/xcb.h`、`xkbcommon/xkbcommon.h`、`xkbcommon/xkbcommon-keysyms.h`（Debian 包 `libwayland-dev libxkbcommon-dev libxcb1-dev`，可选 `libxcb-randr0-dev`）。缺它们时宿主是桩，打印 `native window host unavailable`。
- 渲染器：wgpu-native v29 的 `webgpu/webgpu.h`、`webgpu/wgpu.h` 和 `libwgpu_native.so`，放在 `/usr/local/include` 与 `/usr/local/lib`。缺它时打印 `built without the wgpu-native v29 renderer`。
- 文字头文件：`ft2build.h`、`hb.h`、`hb-ft.h`、`fontconfig/fontconfig.h`（包 `libfreetype-dev libharfbuzz-dev libfontconfig-dev`）。缺它们时 `ui_text_create` 返回空，文字不会画出来。
- 中文字体：`fonts-noto-cjk`，提供 `NotoSansCJK-Regular.ttc`，给 `fonts.conf` 使用。

离屏表面不开窗口，只需要渲染器和一个 Vulkan 驱动；这台机器已经有 lavapipe（`/usr/share/vulkan/icd.d/lvp_icd.json`）。
macOS 和 Windows 的宿主按各自平台提供离屏绘制。

播放页的歌词窗格用 `clip_children` 裁掉超出窗格上下边的行，不再压到底部播放条上。正唱的行以 `LYRIC_SUNG_AT`（30%）定位，换行时每行用 `motion.SETTLE` 弹簧从原处滑到新位置（`lyric_pane`）；见它的 shortcut 注释。

## 滚动基准（1 万首，需要窗口）

`app/bloodlx/shot/bench.blood` 在离屏窗口里滚动音乐库的列表，逐帧计时：先画一帧，再热身 5 格滚轮，然后计时 60 格。输出首帧、中位数、95 分位和最慢一帧。列表没有动时（滚轮没有生效）直接失败，不输出数字。

```sh
FONTCONFIG_FILE=tools/bloodlx-shot/fonts.conf blood run --release bloodlx_shot.bench.main        # 1 万首
FONTCONFIG_FILE=tools/bloodlx-shot/fonts.conf blood run --release bloodlx_shot.bench.main -- 5000 # 其他数量
```

要顺序运行，不要同时跑两个或同时跑测试和截图，否则时间不准。数字只代表这台机器上的软件渲染器，不含窗口的呈现。

## 检查（不需要窗口）

```sh
blood test app/bloodlx -k "each shot draws"    # 四个状态经应用的 draw 排版，检查各自显示的文字；需要从仓库根目录运行，原生引擎（--engine vm 会拒绝）
blood test app/bloodlx -k "lies over the page is on its shots"    # 菜单、对话框、多选操作条和短消息各自显示的文字；原生引擎
blood test app/bloodlx -k "mid-word"            # 播放位置确实落在 counting 一词中间
blood test app/bloodlx -k "1180"                # 应用的 WINDOW_W、WINDOW_H 是 1180 × 780（不检查 shot.sh 里写死的尺寸）
blood test app/bloodlx -k "880"                # 最小窗口的常量 WIN_MIN_W、WIN_MIN_H
blood test app/bloodlx -k "glides"              # 换行后歌词窗口在 0 ms 不动、中途在两点之间、250 ms 内落在 30% 处；原生引擎
blood test app/bloodlx -k "stage styles"        # 舞台的风格选择与云阶、倾诉两页的文字；原生引擎
blood test app/bloodlx -k "wall"                # 壁纸的排列、标签、点击播放、封面和逐张取图；大部分可在 --engine vm 运行，取图和点击需原生引擎
python3 -I tools/bloodlx-shot/png.py --self-test
```

## 为什么代码在 app/bloodlx 里

`.Path` 依赖必须指向同一工作区的成员，而这个仓库只有根目录一个工作区，`tools/bloodlx-shot` 不是成员。
所以入口放在 `app/bloodlx/shot/`，命名空间 `bloodlx_shot`，和应用同属 `bloodlx` 包；`bloodlx.main` 不变。
为此，`app/bloodlx/main.blood` 里的 `draw` 改为 `pub`。
