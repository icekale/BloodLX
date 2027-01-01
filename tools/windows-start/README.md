# windows-start

在 Windows 上启动真正的 BloodLX，量一首歌从点播放到出声要多久。从 WSL 里运行，不是播放器的一部分。

```sh
T=/mnt/c/Users/你的用户名/AppData/Local/Temp/bloodlx-start          # 任意一个 Windows 磁盘上的空文件夹
tools/windows-start/build.sh $T /mnt/c/.../blood /mnt/c/.../quickjs   # 可选：构建这份代码，得到 $T/src/out/BloodLX.exe
tools/windows-start/start.sh $T/src/out/BloodLX.exe $T/settings       # 放队列里的当前一首，8 秒后放下一首
```

- `$T/settings` 是启动时用的设置，代替 `%APPDATA%`：里面是 `Bloodlx/config.json`（队列至少两首在线歌曲）、`Bloodlx/sources.json` 和 `Bloodlx/sources/`。
  用一份复制的设置，不要指向正在用的那份，里面有音源和网盘密码，用完删掉。
- 时间读自 BloodLX 自己的诊断日志（`app/bloodlx/log.blood`），所以 0.1.7 以后发布的 `BloodLX.exe` 都能量。每行前面的 `+数字` 是和上一行隔了多少毫秒。
- 听过的歌会缓存，第二次会快很多；要重新量，先删掉 `$T/settings/Bloodlx/songs`。起播时间以 FLAC 为准，连续量太多次，酷狗会暂时拒绝。
- 已经有 BloodLX 在运行时不会启动：新的一份会让它退出。
- 一分钟内有人用过电脑时不启动操作（`IDLE=0` 取消这个等待），每首等多久用 `WAIT=秒数` 改。
- `drive.sh` 是它用的驱动，也能单独用来截图和按界面上的按钮，步骤写在 `drive.ps1` 开头。它只给窗口发消息，不动鼠标和键盘。
