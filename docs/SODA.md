# 汽水音乐（Soda Music）

BloodLX 的汽水支持分三层：

1. **`app/soda`**（Blood 包）：完整协议库。
   - `signature.blood`：`HttpSignature`（外部签名服务，Bearer Token，本机回环 HTTP 或 HTTPS，校验最终 headers/body）、
     `CommandSignature`（stdin JSON → stdout JSON，超时杀进程组、非 0 退出、未读完 stdin 均报错）、
     抓包固定 `AppCredentials`（`device_id`/`iid`/`fp`/`x-helios`/`x-medusa`/UA，兼容 snake_case/camelCase/HTTP 头别名）。
   - `track.blood` / `search.blood` / `download.blood`：`video_model`（最多三层 JSON 字符串、继承 `encrypt_info.spade_a`）、
     `url_player_info` PlayInfoList、`quality.blood` 音质档位/偏好与试听判定；有实时签名器走签名 PC
     `/luna/pc/search/all` 与 `/luna/pc/track_v2`，匿名搜索保留现有 web 搜索并带安卓回退；会员/无损整曲优先 PC，
     试听片段绝不写入播放缓存。
   - `crypto.blood`（纯 Blood，无 C/FFI）：`play_auth`（spade）→ AES-128 密钥，纯 Blood AES-128 表、CTR 与 ISO BMFF `moov/trak/stbl`
     (`stsz`/`stsc`/`stco`/`co64`/`senc`/`tenc`/`stsd`) 样本解密（AES-128-CTR，支持 substSample clear/encrypted 与 8/16 字节 IV），
     还原 `enca`→`frma` 原格式；文件大小、表项、样本偏移均做边界检查，失败不留半个输出。
   - `qr_login.blood` / `qr_verify.blood` / `http_login.blood` / `browser.blood`：持久 QR 设备 ID（19 位数字）、独立会话、3 分钟有效期、
     2.5s 最小轮询、`error_code=7` 5 秒冷却、`scanned`/`confirmed`/过期状态、重定向收割 HttpOnly 会话 Cookie、
     `2046` 二次验证（新设备的短信验证：`/passport/web/send_code/` 发码、`/passport/web/validate_code/` 验码，不发码时改为用户自己发短信、
     `/passport/upsms/verify/` 确认，通过后带 `biz_params` 和 `isResend=true` 再问一次同一个二维码）；密码登录走 Web Passport `/passport/web/user/login/`（`mix_mode=1`：UTF-8 字节 XOR `0x05`
     后小写 hex）。本地 Chromium 签名器通过 `browser_url` 驱动扫码/密码请求，并把隔离 BrowserContext 的完整 cookie jar 合并回来。
   - `collection.blood` / `playlist_edit.blood` / `playback.blood` / `report.blood`：收藏（歌曲/歌单/专辑/艺人/精选混合）、
     歌单创建（≤30 Unicode 字符）/改名/描述/隐私/封面/删除、增删/排序媒体与旧 track_ids 接口、敏感词检查、导入任务；最近播放、
     播放计数 `/luna/pc/action`、`mcheck`、MCS/Slardar 播放/进度/时长事件。
2. **`tools/soda-cli`**：可选的纯 Blood 命令行工具（也支持读 stdin JSON 的 `ipc` 批处理模式），读取 `<配置目录>/soda.json`（环境变量覆盖），BloodLX 自身运行不依赖它。
   - **非会员取整曲增强**：`can_try_pc_track` 在存在 Cookie **或** 实时签名器（`signer_url` / `command`）时即尝试 PC App `POST /luna/pc/track_v2`（签名按请求算、不绑定特定 Cookie）；网页/SEO 请求失败但可试 PC 时不再提前中断；`pick_stream` / `best_from_video_model_for` 在偏好上限内的候选全是试听片段时，会跨全部候选挑非试听整曲（含可解密的 `play_auth` 流）。若服务端对该非会员明确只下发试听片段，仍如实标记试听并回退换源，不把片段当整曲入库。
3. **BloodLX 集成**：`app/bloodlx/soda_bridge.blood` 在 `main` 的 `provide { std.tasks.PoolTasks }` / `scope` 内启动纯 Blood worker 线程（搜索、取流下载解密、播放上报/收藏），通过 `std.sync.Channel` 收发请求、取消、进度与结果；UI 线程只做非阻塞 `try_send`/`try_recv`，不占 QuickJS 主 job、不卡界面。
   - 汽水搜索（`qs`）：界面运行时 `s.soda_live` 为真，`begin_songs` 投递 `SodaSearchReq` 到搜索 worker（HTTP 经 `IoChild` 的 `wait_within` 20ms 轮询并检查取消通道）；无 worker 的纯逻辑测试 State 保留旧 lxsdk 网页搜索路径。
   - 汽水播放/下载（`begin_soda`）：投递 `SodaPlayReq`，播放 worker 取整曲/无损流。没有 `play_auth` 的地址交给 `fetch_link`，和其他平台一样边下边播；有 `play_auth` 的先整首下完再播：`download_stream_watch` 下载（curl `-o`，`IoChild.wait_within` 检查取消并周期性回传已下字节），`play_auth` 流再由纯 Blood CENC 解密（每 64 个样本回传进度/检查取消），完成后交 `add_and_play`；失败照原逻辑切换下一个音源（含 `find_copy`）。
   - 汽水的歌真正开始播放时（提前取好的下一首也一样），`now_plays` 把 track id 放入 `soda_reports`，主循环投递给杂项 worker（没有登录 Cookie 时不上报）：都记进最近播放；只有放的是汽水刚给的文件（`soda_gave`）才再报一次播放计数，换到别的平台、重播本地缓存的只记最近播放；结果写进日志：「已记到汽水账号的最近播放」或「没能记到汽水账号：原因」。杂项 worker 也支持 collect/uncollect 请求。
   - UI 取消/切歌：`play_runs` 把 job 31 视为播放任务，`leave_play` 清空 `play_hit` 后主循环立即发取消消息、清掉 job 并回收；worker 在 curl/解密轮询中 20–50ms 内 aborted 进程组/停止解密并清理 `.part`/临时文件。
   - **设置 › 账号（汽水音乐）**：设置页「账号」标签内可直接扫码登录（纯 Blood Passport `get_qrcode`/`check_qrconnect` worker 轮询、二维码显示、取消/重扫/过期提示），确认后自动把 Cookie 保存到 `<配置目录>/soda.json`（0600）；Cookie 不进 UI State，后台任务每次重读该文件立即生效。打开该页时用 `GET /luna/pc/me` 问一次汽水保存的登录是谁的，显示「已登录：昵称」；汽水回 `1000016` 就显示「汽水不认保存的登录了，请重新扫码」。「退出登录」只清掉该文件里的 Cookie（签名器等设置保留），不通知汽水的服务器；页面上写明登录后会上报播放。密码登录与歌单双向管理面板尚未接 UI。
   - 纯 Blood CLI `tools/soda-cli` 是独立的可选命令行工具（`blood build soda_cli.main -o out/soda-cli`），BloodLX 运行不再需要它。

## 配置

配置目录：macOS/Linux `~/.config/Bloodlx/soda.json`，Windows `%APPDATA%\Bloodlx\soda.json`
（可用 `BLOODLX_SODA_CONFIG_DIR` 覆盖）。CLI 写入：

```sh
# tools/soda-cli 访问 soda.json（BloodLX 同样读它）
./out/soda-cli config
./out/soda-cli config set quality lossless            # best|hires|lossless|dolby|highest|medium|low
./out/soda-cli config set signer_url https://…/sign   # HttpSignature（HTTPS；仅回环允许 http://）
./out/soda-cli config set signer_token TOKEN
./out/soda-cli import-signer                          # 自动探测官方客户端 bdms.node/DeviceV1/版本并写入对齐的 command+profile
./out/soda-cli config set command node
./out/soda-cli config set command_args /abs/path/tools/qishui-signer/mssdk-bridge.mjs
./out/soda-cli config set browser_url http://127.0.0.1:8799/request
./out/soda-cli import-credentials app-credentials.json # 抓包 AppCredentials
./out/soda-cli password-login ACCOUNT < password.txt  # 密码只经 stdin；Success 自动保存 Cookie
./out/soda-cli qr-login                               # 打印扫码 URL + 保存二维码 PNG；成功后自动保存 Cookie
./out/soda-cli search "晴天" 1
./out/soda-cli resolve TRACK_ID | ./out/soda-cli download TRACK_ID out.m4a
./out/soda-cli download-url "整曲URL" out.m4a [PLAY_AUTH]   # 直接下已知整曲直链；给 PLAY_AUTH 自动解 CENC
./out/soda-cli collect TRACK_ID | ./out/soda-cli uncollect TRACK_ID
./out/soda-cli recent 20; ./out/soda-cli report-play TRACK_ID
./out/soda-cli playlist-create NAME private; ./out/soda-cli playlist-add PLAYLIST_ID TRACK_ID
```

等价的 `exec` 环境变量覆盖：`SODA_COOKIE`、`SODA_QUALITY`、`QISHUI_SIGNER_URL`、`QISHUI_SIGNER_TOKEN`、
`QISHUI_SIGNER_COMMAND`、`QISHUI_SIGNER_ARGS`、`QISHUI_BROWSER_SIGNER_URL`、`SODA_DEVICE_ID`、`SODA_IID`、`SODA_FP`、
`SODA_X_HELIOS`、`SODA_X_MEDUSA`、`SODA_USER_AGENT`。

## 签名器（tools/qishui-signer）

详见 `tools/qishui-signer/README.md`。要点：

- **官方安全 JS 不随仓库分发**。Chromium 模式要求 `QISHUI_SECURITY_DIR` 指向用户自备的外部目录
  （含 `security_host.html`、`sdk-glue.js`、`bdms.js`、`react.js`、`react-dom.js`），并拒绝指向仓库内路径；
  构建脚本只打包 BloodLX 自己的 `.mjs` 与 README，并校验不存在 `security/`。
- 每个 `sessionKey` 一个隔离 `BrowserContext`；页面里的官方 `__qishuiRequest` 为 `/passport` 自动补 `a_bogus`，
  缺失/长度不为 44 直接 502，不返回未签名假成功；仅允许 HTTPS 的 `api.qishui.com`、`bff-pc.qishui.com`、`auth.zijieapi.com`。
- `mssdk-bridge.mjs` 从用户本机汽水客户端安装加载官方 `bdms.node`，实现 CommandSignature；`signer-service.mjs`
  提供带 Bearer 鉴权的 HTTP `/sign`（默认只监听 `127.0.0.1:8899`；本机端口冲突时用 `PORT=18999` 改端口）。
- 有登录 Cookie **或**实时签名器（mssdk/HttpSignature）即可尝试 App 级 PC `track_v2`；服务端对非会员曲目若只下发试听片段则仍拿不到整曲，服务端另有权益要求时以 Cookie 账号权益为准。过期凭证/试听片段会被标记为试听并拒绝整曲缓存。实测（2027-01-02，伪造 Cookie、无签名）：`track_v2` 回 200 空包体，而 `/luna/pc/me`、最近播放、收藏不需要签名、会直接判断登录是否有效。所以只扫码登录、不配签名器，多半仍拿不到会员整曲。
  自动探测兼容 Windows `resources/...` 与 macOS `.app/Contents/Resources/...` 布局，并支持 `--profile` 导出本机客户端平台/版本/`DeviceV1` 里的 `did`/`iid`。
- **内置纯 Blood 本地签名（默认自动接入，零外部依赖）**：BloodLX 主线程在首次 `soda_live_tick` 会自动探测本机安装的官方汽水客户端（macOS 的 `.app`、Windows 的 `%LOCALAPPDATA%\\Programs\\Soda Music` 及其版本子目录），读取其版本号并在 `soda.json` 写入指向官方客户端 Electron 二进制的 `command` 与内嵌 `-e` 胶水脚本（字符串常量内嵌在 `app/soda/local_signer.blood` 源码里）。调用时用纯 Blood 子进程接口传 `ELECTRON_RUN_AS_NODE=1` 启动官方客户端自带的 Node 模式加载 `bdms.node`，**不需要用户安装 Node.js、不需要外置 `.mjs` 或 `.ps1` 脚本**。worker 线程只读配置文件不碰环境变量。若 `soda.json` 已显式配置了 `command` / `command_args` / `signer_url` 或抓包签名凭证，则尊重用户配置不覆盖。
- **签名运行环境与请求参数必须对齐**：`bdms.node` 是 macOS 原生库时，`pc_app_params` / `pc_search_url` 必须声明 `device_platform=mac`（`device_type=MacOS`）；若写死 `windows`，服务端会返回 `HTTP 200 + 0 字节` 空 body（与 `device_id` 是否预先注册无关，实测矩阵验证）。默认跟随本机 OS，`config set device_platform windows` 可显式指定远端 Windows 签名器平台；`import-signer` 会把 node 绝对路径（Finder 启动 app 时 PATH 不含 Homebrew）和匹配 profile 写进 `soda.json`（不改动已保存的 Cookie）。
- **无损流容器**：汽水无损档是 MP4 封装的 FLAC（`fLaC`/`dfLa`），而 BloodLX 对 `ftyp` MP4 头走自研 AAC 解码路径；`download_stream_watch` 在 CENC 解密后用纯 Blood 把原始 FLAC 元数据和帧原样拆封装为 `.flac`（不重编码），供 BloodLX 原生 FLAC 解码器直接播放。未登录只拿到试听片段时，报错会明确提示「汽水未登录」并指向 设置 › 账号 扫码登录，而不是笼统要求配置签名器。
- 有登录 Cookie **或**实时签名器（mssdk/HttpSignature）即可尝试 App 级 PC `track_v2`；服务端对非会员曲目若只下发试听片段则仍拿不到整曲，服务端另有权益要求时以 Cookie 账号权益为准。过期凭证/试听片段会被标记为试听并拒绝整曲缓存。

## 构建

```sh
export PATH="$HOME/.blood/bin:$PATH"
./app/bloodlx/build-macos.sh     # 生成 out/BloodLX.app，含 Resources/qishui-signer/*.mjs
# Windows: app\bloodlx\build-windows.ps1 将脚本放在 out\qishui-signer\
# 可选纯 Blood CLI：
blood build soda_cli.main -o out/soda-cli
blood test app/soda/soda_tests.blood app/bloodlx/soda_bridge_tests.blood
node --test tools/qishui-signer/tests/signer.test.mjs
node tools/qishui-signer/check-no-vendored-security.mjs
```

## 已验证与边界

- 已离线测试：NIST SP 800-38A AES-128-CTR 两段向量、spade 密钥向量、CENC 子样本（clear 不推进 CTR 流）、
  CommandSignature 真子进程（正常/不读 stdin/非 0 退出/超时杀进程）、HttpSignature 本地服务器（500 重试一次 + Bearer，
  401 不重试）、请求体/搜索去重/音质/歌单/收藏/登录状态机/JS 工具鉴权与路径策略。
- 纯 Blood 版本已实测：soda 包与 BloodLX worker 桥测试全部通过（NIST AES-128-CTR、spade 向量、CENC subsample、CommandSignature 真管道/超时/BrokenPipe、HttpSignature 本机重试/401、编解码/登录状态/歌单等）；`soda-cli` 纯 Blood 构建并跑通匿名搜索/免费整曲下载。
- 实测（匿名）：修正 Passport JS-SDK 公共参数（`version_code=3.5.2`、`device_platform=PC` 等）与 `data.error_code` 解析后，纯 Blood 直连 `get_qrcode` 出真实二维码 PNG 并可 `check_qrconnect` 轮询。
- 实测（真实账号，2027-01-02）：扫码走到 `2046` 后发短信、填验证码、登录成功并保存 Cookie；账号页用 `/luna/pc/me` 显示出昵称；播放上报被接受，手机汽水的最近播放里能看到这首歌。
- 未实测（需用户账号/凭据）：会员无损整曲（真实 `play_auth` 流解密后播放/下载）、密码登录二次验证、
  收藏/歌单写操作真实账号回包。密码登录仅适用于 Web Passport；汽水 Android/PC App aid=8478 密码登录被官方拒绝（`error_code=16`）。
- 2027-01-01 起的扫码 URL 有版本差异：优先使用 `get_qrcode` 返回的 `qrcode_index_url` 与 `qrcode` PNG，
  同时给出 `fallback_scan_url`（`bff-pc.qishui.com/light/invoke/scan_login?token=…`）。浏览器模式需本机 Chrome/Chromium + Node 22+。
- 纯 Blood 实现依赖系统 `curl`（macOS/Linux 自带，Windows 使用 `C:\Windows\System32\curl.exe`/PATH）；HTTP 子进程、AES-CTR 与 CENC 解析全部在 Blood 中完成，无自定义 C/FFI。下载统一先写 ASCII 临时文件（0600 配置/headers/body 同理），完成后用 `std.sys.Fs` rename/copy 发布到目标，并在失败后最多重试 2 次（应对 CDN 偶发 curl 18 断流），不会把半截 `.part` 留在目标目录。纯 Blood AES 在 native dev 测试构建实测约 4.4 MiB/s（80MB 约 18s，后台线程持续回报进度、UI 不卡；release 更快），真实会员流尚未在真实账号上压测。
