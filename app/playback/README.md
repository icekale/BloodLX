# playback

BloodLX 的播放层（切片 2a）。用 [miniaudio](https://miniaud.io) 0.11.26 出声和解码，`vendor/miniaudio.h`
是原样保留的上游文件，许可证为公有领域或 MIT-0，不需要署名。

## 结构

- `native/playback.c`：把 miniaudio 包成 `bl_pb_*` 函数，句柄是 u64，失败时返回 miniaudio 的结果码。
- `native.blood`：这些 C 函数在 Blood 里的声明（`extern service Native`）。
- `playback.blood`：Blood 的接口，`Engine`、`Sound`、`Decoder`，位置和时长都用毫秒。
- `bench.blood`：基准和真实输出测试，见下。
- `testdata/`：1 秒的 WAV、FLAC、MP3，供测试使用。

## 测试

    blood test app/playback

7 个测试，用的是真实的 miniaudio 和 `testdata/` 里的文件，覆盖播放、暂停、渲染到结束、跳转、音量为零时静音、
FLAC 和 MP3 的解码，以及不存在的文件返回错误。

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

真实输出（PulseAudio，WSLg）播放 3 秒：播放位置与墙钟同步（2990 ms），进程 CPU 约 13 ms，约 0.4% 的一个核心。

## 质量

对照物：WAV 和 FLAC 的原始样本（完全已知），以及 FFmpeg（经 PyAV 19.1）的解码结果。
测试信号是 40 Hz 到 18 kHz 的扫频加低电平白噪声，不是真实音乐。

- WAV、FLAC：与原始样本逐样本一致（bit exact），FFmpeg 也一致。
- MP3（LAME 192 kbps）：与 FFmpeg 对齐后，最大误差 4.6e-5（约 1.5 个 16 位台阶），SNR 91.8 dB，没有延迟偏移。
  不是逐位一致，两个解码器实现不同，但误差在 16 位量化噪声的量级。
- 引擎在 44.1 kHz 下渲染 WAV，与原始样本的 SNR 为 350 dB（作为测量方法的对照）。

### 已知问题：重采样

文件采样率与输出不一致时（例如 44.1 kHz 的歌在 48 kHz 设备上播放，这在 Mac 和 Windows 上很常见），
miniaudio 默认用线性插值重采样（`ma_resample_algorithm_linear`）。与 FFmpeg 的重采样结果比较，
低于 8 kHz 的 SNR 只有 17 dB，12 kHz 以下 13.8 dB，线性插值会让 8 kHz 附近的增益下降约 2 dB。
打开 `lpfOrder` 的最大值没有改善。

这是默认的 `playback` 路径，必须修。候选办法：

1. 引擎按歌曲的采样率打开（换采样率时重开引擎），让 miniaudio 不做重采样，由操作系统做设备层的转换。
   要在 Mac 和 Windows 上验证操作系统的转换质量。
2. 在 C 里写一个加窗 sinc 重采样器，接到 miniaudio 的自定义重采样后端。能在这台机器上对照 FFmpeg 验证。

## 还没做的

- macOS（CoreAudio）和 Windows（WASAPI）的真实出声，只在 Linux 上验证过。
- AAC、ALAC、APE、Ogg 这些格式 miniaudio 不内置解码，目前不支持。
- 标签、封面、音量以外的 EQ 节点还没有接到 Blood 里。
- `pause`、`seek_ms`、`set_volume` 还没有被界面调用，lint 会提示 `unwired_export`，接入界面后消失。

## 复现质量对照

    clang -std=c17 -O2 tools/quality/dump.c -o /tmp/bl-dump -lm -lpthread -ldl
    /tmp/refvenv/bin/python tools/quality/gen.py /tmp/q 10
    /tmp/refvenv/bin/python tools/quality/compare.py /tmp/q /tmp/bl-dump

`/tmp/refvenv` 是装了 `av` 和 `numpy` 的虚拟环境。`tools/quality/render.c` 用来测引擎的重采样。
