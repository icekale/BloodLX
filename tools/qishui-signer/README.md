# 汽水签名工具

这些脚本是 BloodLX 自己的代码（AGPL-3.0），不包含、不复制、也不随仓库分发字节跳动的
官方安全组件。`security/` 下的 `bdms.js`、`sdk-glue.js`、`react*.js`、`security_host.html`
是字节的非 AGPL 资产，必须由使用者从自己合法持有的官方安装/参考环境中提供。

## 1. 本地 Chromium 跑官方 `bdms.js`

准备一个目录（**不能在 BloodLX 仓库的 `tools/qishui-signer/` 内**），放入自己提供的
官方安全组件文件：`security_host.html`、`sdk-glue.js`、`bdms.js`、`react.js`、
`react-dom.js`。然后：

```sh
QISHUI_SECURITY_DIR="$HOME/qishui-runtime" \
QISHUI_CHROMIUM_PATH="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" \
node tools/qishui-signer/signer-server.mjs
```

默认监听 `127.0.0.1:8799`，只接受本机连接，启动本地 Chromium（`--headless=new`，
`QISHUI_HEADLESS=0` 可显示窗口）。每个 `sessionKey` 使用独立 `BrowserContext`（独立
Cookie jar 和设备身份），空闲 5 分钟回收。需要 Node 22+（内置 `WebSocket`）和系统
Chromium/Chrome/Edge。`QISHUI_SECURITY_DIR` 若指向本仓库内，会被拒绝。

接口：

```text
GET  /health
POST /request  {sessionKey,method,url,headers,body,msToken,cookies}
     -> {ok,status,body,responseURL,headers,cookies:[{name,value,domain}]}
POST /close    {sessionKey}
GET  /sessions
```

页面里的官方 `__qishuiRequest` 走 XHR 并自动补 `a_bogus` 等参数；失败（含 `a_bogus`
缺失）直接报错，不返回未签名结果。

在 BloodLX 的客户端配置里设置 `browser_url = "http://127.0.0.1:8799/request"`（或环境变量
`QISHUI_BROWSER_SIGNER_URL`），扫码登录就会经由该浏览器会话发出，并把浏览器 cookie
jar 中的 HttpOnly 会话 Cookie 合并回登录态。

## 2. mssdk 原生桥（App 级 `x-helios` / `x-medusa`）

`mssdk-bridge.mjs` 读取 stdin 的 `SignRequest` JSON，在当前机器上 `require` 官方客户端
自带的 `resources/app.asar.unpacked/bdms.node`，调
`init({deviceId})` / `generateHttpSignatureHeaders(url, headerLines)`，向 stdout 输出
`{"headers":{"X-Helios":"…","X-Medusa":"…"}}`。官方二进制始终留在用户机器上。

```sh
# 直接作为 CommandSignature：command = "node"，
# command_args = "/abs/path/tools/qishui-signer/mssdk-bridge.mjs"
QISHUI_CLIENT_DIR="/Applications/Soda Music.app/Contents" \
node tools/qishui-signer/mssdk-bridge.mjs < request.json
```

或启动带 Bearer 鉴权的 HTTP 服务（外部 `HttpSignature` 用）：

```sh
QISHUI_SIGNER_TOKEN="<TOKEN>" node tools/qishui-signer/signer-service.mjs
# 默认只监听 127.0.0.1:8899，POST /sign；本机 8899 被占用时用 PORT=18999（或任意空闲端口）并同步改 signer_url
```

`sign-cli.mjs` 是给能把子进程 stdin/stdout 当 JSON 契约的宿主的薄客户端；它调用上面的
Chromium 签名服务。`mssdk-bridge.mjs` 的 stderr 只写错误文本，不打印请求里的 Cookie。

## 3. 检查官方 JS 未被带入仓库

```sh
node tools/qishui-signer/check-no-vendored-security.mjs
```

它递归检查仓库：不允许出现 `bdms.js` / `sdk-glue.js` / `react.js` / `react-dom.js` /
`security_host.html` 以及参考环境的已知 SHA-256。构建脚本打包 app 时也只复制本目录的
`.mjs` / README / 检查脚本。
