# lx-probe

落雪（LX）自定义源兼容性探针：用 QuickJS-ng 加载一个源脚本，执行 `qjs_lx.c` 里的最小 `lx` 宿主垫片，打印脚本 `send('inited', …)` 发出的平台/音质声明和 request handler 是否注册。用于切片 5 前的验证，不是播放器的一部分。

源脚本是第三方作品，不随仓库分发；自备脚本（例如 [pdone/lx-music-source](https://github.com/pdone/lx-music-source) 的 `allinone/latest.js`）传给探针即可。

```sh
export PATH="$HOME/.blood/bin:$PATH"
cd tools/lx-probe
./build-quickjs.sh                     # 拉 QuickJS-ng 0.19.0 并编到 vendor/（需要 cmake、C 编译器）
blood check
blood build lx_probe.main -o lx_probe
LD_LIBRARY_PATH=vendor/lib ./lx_probe path/to/latest.js
```

输出是 JSON：`inited` 为脚本声明，`handler` 为 `"function"` 表示 request handler 已注册。`lx.request`、`utils.crypto/zlib/buffer` 都是桩，定时器不触发；真实取链、网络和加密未验证。

`vendor/` 和编出的 `lx_probe` 已在 `.gitignore` 里，不入库。`qjs_lx.c` 只是探针垫片，正式实现仍需宿主全局对象（`setTimeout`、`URL`、`btoa`、`Buffer`）和事件循环。
