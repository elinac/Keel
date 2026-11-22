# 产品更名为 Keel

Pulse 同时是界面文案、安装文件名、本机目录和服务名，以及代码里的命名空间。这四层都改成 Keel：界面文字，对外文件（`keel.exe`、`Keel.Index.exe`、`Keel.Content.exe`、`Keel.AI.exe`、`Keel.Preview.exe`、`Keel.Document.exe`、`keel_shell.exe`、`keel_elevated.exe`、`keel_hotkey_broker.exe`、`KeelSetup`），本机身份（`%LOCALAPPDATA%\Keel`、`C:\ProgramData\Keel`、注册表 Run 值 `Keel`、服务 `KeelIndex`），以及命名空间 `keel`、宏 `KEEL_*`、内部路径 `keel:ftp:`。

不迁移已经写在 Pulse 名下的配置、索引和服务。安装 Keel 不卸载已有的 Pulse，两套可以同时在。产品页面和更新检查使用 `github.com/elinac/Keel`。已发布扩展包后缀仍是 `.pulse-ext`；目录签名域仍是 `Pulse.Extension.Catalog.Signature`，版本字段同时接受已发布的 `minPulse` 和新的 `minKeel`。图标图形不改。

**Considered options:** 只改界面；改文件名但保留数据目录和代码标识；把旧配置迁到 Keel。选择四层全改且不迁移，是因为产品名、安装结果和代码标识要一致，同时不接管用户已经放在 Pulse 下面的数据。

**Consequences:** ADR 0001 里的方案字符串 `pulse:ftp:` 现在是 `keel:ftp:`，允许放进收藏和任务的决定不变。已安装的 Pulse 不会被这次安装清掉，也不会被读出来。
