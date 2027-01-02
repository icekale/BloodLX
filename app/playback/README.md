# playback

BloodLX 的播放层（切片 2a）。用 [miniaudio](https://miniaud.io) 0.11.26 出声和解码，`vendor/miniaudio.h`
是上游文件，只加了一个函数（标着“BloodLX change”，独占输出先按要的格式询问设备），许可证为公有领域或 MIT-0，不需要署名。

## 结构

- `native/playback.c`：把 miniaudio 包成 `bl_pb_*` 函数，句柄是 u64，失败时返回 miniaudio 的结果码。
  每首歌有一个解码线程，把解码并重采样好的声音提前约 1 秒放进一个环形缓冲区；声卡的回调只从里面取，再做音量、淡变和均衡器，
  所以暂停、调音量和均衡器仍是立刻生效。缓冲区取到剩一半时才叫醒线程补满，暂停时线程睡着。拖动由解码线程去找新位置，这期间静音。
  一首歌放完时，如果下一首已经接在后面（`Sound.follow_with`），回调在同一块里从它的第一帧接着取，中间一帧不差；没有就静音。
  没有设备的引擎（`Engine.offline`，测试和测量用）没有这个线程，读的时候当场解码，结果每次都一样。
- `native.blood`：这些 C 函数在 Blood 里的声明（`extern service Native`）。
- `playback.blood`：Blood 的接口，`Engine`、`Sound`、`Decoder`，位置和时长都用毫秒。
  `Sound.open_growing` 播放还在下载的文件：播到文件末尾就静音等待，数据到了接着放，逐样本一致；拖到还没下载的位置也会等。
  AAC 的文件要整个读进来，不能这样播。没有 Xing 头的 MP3 边下边播时按码率估算时长。
  `Sound.follow_with(next)` 让另一首已打开的歌紧跟这一首：要在同一个引擎上，一次只能排一首，开始之前关掉它就是撤回。
  两首共用暂停的淡变，音量（`Sound.set_volume`）、位置和是否放完各算各的。
- `loudness.blood`：`gain_of(path)` 量一个文件的响度（EBU R 128），给出调到 −14 LUFS 的增益，不会让它破音。
- `bench.blood`：基准和真实输出测试，见下。
- `testdata/`：1 秒的 WAV、FLAC、MP3，供测试使用。

## 测试

    blood test app/playback

用的是真实的 miniaudio 和 `testdata/` 里的文件：播放、暂停、淡出淡入、渲染到结束、跳转、音量为零时静音、
各种格式的解码、不存在的文件返回错误；另外三个专门防止出现过的问题回归：
48 kHz 下的歌长度正确、重采样后没有断音、同采样率时逐样本等于文件。
连着放的三首歌逐样本等于各自单独放的声音首尾相接，原采样率和重采样时都是。

解码线程用 `test/ahead_check.c` 测（用法见文件开头，带 ThreadSanitizer）：一边像声卡那样取声音，一边拖动、暂停、关歌、边下边播、接下一首，
每一帧都只来一次、顺序不乱，接歌处没有静音，歌快放完时撤回或关掉也不出错。

## 基准

    blood build --release playback.main -o /tmp/bl-bench
    /tmp/bl-bench decode FILE
    /tmp/bl-bench render FILE
    /tmp/bl-bench device FILE 3

在 i5-13600KF（WSL）上测得，单线程，release 构建，3 分钟的 44.1 kHz 立体声：

| 格式 | 解码速度 | 引擎渲染速度 |
|---|---|---|
| WAV | 45000 倍实时 | - |
| FLAC | 3000 倍实时 | 2903 倍实时 |
| MP3（192 kbps） | 1956 倍实时 | 1978 倍实时 |

上表是 44.1 kHz 直通（不重采样）。48 kHz 重采样后，138 秒的 MP3 在 WSL 上渲染 0.60 秒，在 Windows 上 0.64 秒，约占一个核心的 0.5%。

声卡每次来取 10 毫秒声音时，回调要花多久（Linux，5 分钟的文件，已在系统缓存里；每 1 毫秒取一次，即 10 倍速）：

| | 以前在回调里解码 | 现在 |
|---|---|---|
| 正常播放，最长 | 0.3–1.0 ms | 0.1–0.3 ms |
| 拖动 FLAC，最长 | 0.2–1.6 ms | 0.04 ms |
| 拖动 320k MP3 到 280 秒处 | 80 ms，超过缓冲，会卡一下 | 0.01 ms；新位置约 80 ms 后出声，之前静音 |

真实输出（PulseAudio，WSLg）播放 3 秒：播放位置与墙钟同步（2990 ms），进程 CPU 约 13 ms，约 0.4% 的一个核心。

## 质量

对照物：WAV 和 FLAC 的原始样本（完全已知），以及 FFmpeg（经 PyAV 19.1）的解码结果。
测试信号是 40 Hz 到 18 kHz 的扫频加低电平白噪声，不是真实音乐。

- WAV、FLAC：与原始样本逐样本一致（bit exact），FFmpeg 也一致。
- MP3（LAME 192 kbps）：与 FFmpeg 对齐后，最大误差 4.6e-5（约 1.5 个 16 位台阶），SNR 91.8 dB，没有延迟偏移。
  不是逐位一致，两个解码器实现不同，但误差在 16 位量化噪声的量级。
- 引擎在 44.1 kHz 下渲染 WAV，与原始样本逐样本一致（最大误差 0.0）。

### 重采样

歌曲的采样率与引擎不同时（例如 44.1 kHz 的歌在 48 kHz 设备上），`bl_pb_source` 逐块重采样：48 个抽头的
Blackman 窗 sinc，256 个相位的表，相邻两个相位之间线性插值。引擎始终按设备的原生采样率运行，不做任何转换。
同采样率时直接复制，逐样本等于文件。

之前有三个错误，都已修正：

1. **“交给操作系统转换”不成立。** 在 macOS 上，CoreAudio 的采样率固定为设备当前值（48 kHz），miniaudio 的设备层
   仍然用线性插值重采样：8 kHz 处增益下降约 2 dB，并产生混叠。改设备采样率（`coreaudio.allowNominalSampleRateChange`）
   会改变整台 Mac 的输出采样率，miniaudio 文档说它有侵入性，所以没有用。
2. **流式路径加重采样会断音。** 离线渲染时，`MA_SOUND_FLAG_STREAM` 加重采样会每隔约 0.5 秒出现一段静音，总长被拉长到
   约 2 倍。原因还没有完全查清，但它依赖后台线程补数据。现在不再用这条路径。
3. **音调阶段多了一帧延迟。** 自定义数据源的声音会经过 miniaudio 的音调重采样器，即使音调是 1.0，它的线性插值也会
   延迟一帧。加上 `MA_SOUND_FLAG_NO_PITCH` 后消失。

测量（离线，与 FFmpeg 的 44.1 → 48 kHz 重采样比较，测试信号为扫频加白噪声）：

| 频段 | 信号与误差之比 |
|---|---|
| 0–16 kHz | 100 dB |
| 16–20 kHz | 75 dB |
| 20–21 kHz | 25 dB |
| 21–22 kHz | 11 dB |

20 kHz 以上，我们的过渡带比 FFmpeg 宽，所以这一段与 FFmpeg 有差异。输入在这一段只占 0.2% 的能量。
要更陡，就要增加抽头（每边 24 → 64，按抽头数估计 CPU 约增加 2.7 倍，未测）。

以上是在 Linux 上测的。macOS 上的音质和听感还需要有人听过确认。

## 淡出和淡入

`Sound.pause(ms)` 和 `Sound.play(ms)` 让歌用 `ms` 毫秒变到无声或回到原来的音量，0 是立刻。音量按半个余弦变化，和 Lilt 相同；
半路反过来时从当时的音量开始，用剩下的那部分时间。每个样本的音量在 `bl_pb_src_read`（读歌的地方）里算，不用 miniaudio
自带的直线淡变。到了无声就不再往下读，歌停在那里；全音量时样本原样通过，所以独占输出仍然逐位等于文件。

## 输出模式（独占和共享）

`Engine.open(exclusive, rate, output)` 打开声音输出。`output` 是 `outputs()` 列出的一个设备的 id，空的是系统默认设备。
选了设备时只走列出它的那个系统接口（WASAPI、CoreAudio，Linux 上是 PulseAudio），不落到别的接口；设备不在就失败，不换设备。
选中的设备被拔掉时，miniaudio 在 Windows 上 5 秒后才说停了，在 macOS 上一直不说，所以 `Engine.stopped` 也看设备多久没来要声音（0.5 秒）。

- **共享**：设备按它自己的采样率运行，歌曲重采样到设备采样率（同之前）。
- **独占（仅 Windows）**：按歌曲自己的采样率打开 WASAPI 独占设备，歌曲不经过重采样。位深依次试 32、24、16 位，用设备接受的第一个：
  位数少的歌在后面补零，值不变，音量 100%、均衡器全平时位对位输出；调了音量或均衡器时，结果不会被压回 16 位。
  `Engine.for_song(e, path)` 只在采样率不同时重开设备，这时切歌有一次设备重开的间隔，尚未测量；采样率相同的歌能无缝接上。
  只走 WASAPI，并核对设备真正在用的采样率和位深：DirectSound 的“独占”仍由 Windows 混音和转换，不算。
  miniaudio 原本只用设备当前的默认格式，`vendor/miniaudio.h` 里标了“BloodLX change”的两处改为先问要的格式；升级 miniaudio 时要带上。
  设备拒绝独占时（被占用、格式不支持）自动回退到共享，`Engine.fell_back` 为真，设置页会说明；下一首歌会再试一次。
  macOS 和 Linux 上 miniaudio 没有独占实现，请求独占也会回退（在这台 Linux 上已验证回退）。

位对位的验证范围：
- 16 位、24 位的整数到 f32 再回到整数，逐值一致（C 测试，全部 65536 个 16 位值与 2^23 步长的 24 位样本）。
- 24 位装在 32 位容器里的样本也精确；真正的 32 位整数经过 f32 中间格式会丢低位，这是 f32 路径本身的限制。
- 同采样率的歌曲逐样本等于文件（已在 Linux 验证）。
- 真实声卡的独占输出还没有测过。远程桌面的虚拟声卡不支持独占，在它上面只测过回退。
- 核对的判断用 `test/exclusive_check.c` 测（用法见文件开头）。

## 还没做的

- Windows（WASAPI）的真实出声还没有验证；CI 只证明它能编译、链接和通过测试。
- macOS 上重采样后的听感还没有确认。
- ALAC、APE、Ogg 这些格式 miniaudio 不内置解码，目前不支持。AAC-LC（M4A 或 ADTS）由 `aac` 包解成内存中的
  16 位 WAV，再交给 miniaudio 播放。`Sound.open` 只解开头约 3 秒，其余由 `Sound.decode_on` 边播边解，窗口每转一圈调一次；
  播到或拖到还没解的地方会静音等待。4 分钟的歌解成的 WAV 约 42 MB；HE-AAC 会报错。
- 只测了 1 秒和 10 秒的素材，长歌的跳转精度和首尾边界没有专门测。

## 复现质量对照

    clang -std=c17 -O2 tools/quality/dump.c -o /tmp/bl-dump -lm -lpthread -ldl
    /tmp/refvenv/bin/python tools/quality/gen.py /tmp/q 10
    /tmp/refvenv/bin/python tools/quality/compare.py /tmp/q /tmp/bl-dump

重采样的测量：

    clang -std=c17 -O2 -I app/playback/vendor tools/quality/render_playback.c -o /tmp/bl-render-pb -lm -lpthread -ldl
    /tmp/bl-render-pb /tmp/q/tone.wav /tmp/pb48.f32 48000
    /tmp/refvenv/bin/python tools/quality/resample_check.py /tmp/q/tone.wav 48000 /tmp/pb48.f32

`tools/quality/render.c` 是 miniaudio 自带的资源管理器路径（线性重采样），留作对照。
