# FTP / FTPS 连接：与本地目录同体验的读写方案

日期：2026-11-18  
状态：方案，Round 2 无阻塞项  
范围：明文 FTP、显式 FTPS（AUTH TLS）、隐式 FTPS（默认端口 990）

## 1. 目标

用户在 Keel 里连接一台 FTP/FTPS 服务器后，浏览、复制、移动、删除、重命名、新建文件夹、粘贴、拖放、打开文件，交互路径与本地目录相同：同一套地址栏、面包屑、列表、选择、进度条、冲突处理和取消。

内部路径是虚拟路径，界面上显示为用户认识的 `ftp://` / `ftps://`。

## 2. 非目标

- **SFTP / SSH**：另一套协议，不进本次。`sftp://` 继续走现有 Unsupported 提示。
- **WebDAV、AFP、NFS**：不改现有行为。
- **把 FTP 挂成盘符或 UNC**：不依赖 WebClient、rclone、WinFsp。
- **全盘索引 / KeelIndex / network-agent**：FTP 不进 MFT/USN 索引，也不做局域网发现。
- **回收站**：远端没有回收站。删除是永久删除，确认文案与手机（MTP）的 RealDelete 对齐，并支持撤销时尽力还原（见第 8 节）。
- **目录变更监视**：没有 `ReadDirectoryChanges`。操作结束后刷新相关目录；停留期间不做轮询。

## 3. 现状约束

Keel 的网络文件是 **SMB → UNC → Win32**，不是可插拔协议栈。

| 能力 | 现状 | 对 FTP 的含义 |
|---|---|---|
| 地址 | `ParseServerAddress`（`src/app/server_address.*`）把 `ftp`/`ftps` 放进 `kUnsupported` | 必须新增 kind，不能导航成假 UNC |
| 登录 | `WNetAddConnection3`（`src/app/network_connect.*`），密码不进 Keel | FTP 要自建会话和凭据 |
| 枚举 | `FindFirstFile` / `NetShareEnum`（`src/fs/fs_enum.cpp`） | 不能对 `ftp://` 调 Win32 |
| 复制 | `CopyFile2`（`src/ops/transfer_engine.*`） | 两端都必须是 Win32 可打开路径 |
| 虚拟位置 | `keel:device:` + `DeviceSource`（`src/fs/device_source.h`、`device_path.h`） | 这是唯一现成的「非 Win32 路径」范式 |
| 虚拟路径门禁 | `IsVirtualPath` 认 `keel:` 前缀，索引/监视会跳过 | `keel:ftp:` 自动避开 UNC 缓存和 USN |

`places.json` 的 `networks[]` 只有 `{name, unc}`（`NetworkPlace`）。不要把 FTP 塞进 `unc` 字段。

## 4. 选定方案

新建 **FTP 会话 + `keel:ftp:` 虚拟路径 + 专用枚举/传输**，线程模型对齐设备：UI 不跑协议，worker 独占 libcurl。

协议库用 **libcurl，TLS 走 Windows Schannel**（不引入 OpenSSL）。能力以 2026-11-18 的 curl.se 文档为准：`CURLOPT_USE_SSL`、`CURLOPT_CUSTOMREQUEST`（MLSD）、`CURLOPT_QUOTE`、`CURLOPT_FTPPORT`、`CURLOPT_CERTINFO`、`CURLOPT_PINNEDPUBLICKEY`。构建时在 CMake 锁定具体 libcurl 版本，静态链进 `keel`。

一次 `curl_easy_perform` 自带一条 FTP 控制连接。另一个 easy handle 不能把数据连接挂到这条已有控制连接上。空闲复用只发生在该次传输结束之后。取消是 `curl_multi_remove_handle`。显式 FTPS 用 `ftp://` 加 `CURLUSESSL_ALL`；隐式 FTPS 用 `ftps://`（默认端口 990）。Schannel 没有 `CURLOPT_SSL_CTX_FUNCTION`。

否决的做法：

- 扩展 `WNet` / `CopyFile2`：Windows 没有可依赖的通用 FTP 重定向器。
- 只改解析、把 `ftp` 移出 Unsupported：会导航到无效 UNC。
- WinINet FTP：FTPS、取消和现代被动模式都更弱，且 API 处于维护末端。
- 引导用户先挂盘：已有云盘盘符会被当成远程盘，但不能算产品内连接。

## 5. 架构

```mermaid
flowchart TD
  ui[地址栏 / 连接对话框 / 列表命令]
  parse[ParseServerAddress]
  nav[NavigateTo keel:ftp]
  worker[FtpWorker 单线程]
  session[FtpSession libcurl]
  ops[OpsManager Ftp 通道]
  ui --> parse
  parse --> nav
  nav --> worker
  worker --> session
  ui --> ops
  ops --> worker
```

模块落点（新代码不进 `app_main.cpp`）：

| 模块 | 路径 | 职责 |
|---|---|---|
| 路径 | `src/fs/ftp_path.h/.cpp` | `keel:ftp:<id>\...` 解析与格式化 |
| 协议 | `src/net/ftp_session.h/.cpp` | 逻辑会话：每次 LIST / QUOTE / RETR / STOR 是一次完整 easy perform |
| 调度 | `src/net/ftp_worker.h/.cpp` | 单线程跑 curl multi；每主机最多 2 个进行中的 easy；排队；代际取消 |
| 账本 | `src/app/ftp_connections.h/.cpp` | 已保存连接（无密码）与 Credential Manager |
| 导航接入 | `src/app/app_navigation.cpp`、`app_network_page.cpp` | 与 `IsDevicePath` 并列的 FTP 分支 |
| 操作接入 | `src/ops/` 新 `ftp_transfer.*` | 复制/移动/删除/重命名/建夹，进度与冲突走现有任务 UI |
| 能力 | `src/app/selection_caps.h` | 新 `SelectionKind::Ftp` |

`IsVirtualPath` 已覆盖 `keel:`，FTP 路径自动不进 `fs_watch`、快照监听和本机索引。凡是现在对 `IsDevicePath` 做了「不能当普通 Win32 路径」分支的地方，FTP 要同样短路，但操作实现走 FTP 通道，不走 Shell `IFileOperation`。

## 6. 路径与显示

内部路径：

```text
keel:ftp:<id>\photos\2026\a.jpg
```

- `<id>` 是连接记录的稳定 id（12 位小写十六进制，算法对齐 `DeviceKeyFor`）。
- 段是远端路径名，拒绝空段、`.`、`..`。分隔符内部用 `\`，发给服务器时转成 `/`。
- 根目录写作 `keel:ftp:<id>`（对应远端 `/`）。

界面：

- 地址栏与复制路径显示 `ftp://user@host:port/photos/2026`（隐式 FTPS 用 `ftps://`，显式 FTPS 同样用 `ftps://`，设置里区分模式）。
- 面包屑：连接显示名 › photos › 2026。
- 用户在地址栏输入 `ftp://` / `ftps://` 时解析并打开；粘贴内部 `keel:ftp:` 也能导航。
- 历史、后退、前进、固定位置保存内部路径。重启后若该 id 已不在连接表，历史项打开时提示重新连接，不导航到空路径。

`ParseServerAddress` 增加 `ServerAddressKind::Ftp`。`ftp` / `ftps` 移出 `kUnsupported`。`sftp` 仍 Unsupported。`Ftp` 不写 `unc`。解析结果除现有 `host` / `scheme` / `user` 外，还带 `port`、`security`、远端路径。URL 里的口令只留在当次登录内存中，不进入 `ServerAddress` 的可保存字段。

从地址栏到内部路径：

1. 默认端口：明文与显式 21，隐式 990。`ftp://` 且用户未选加密时 `security=none`；对话框选了显式 TLS 时为 `explicit`。`ftps://` 默认 `implicit`，对话框可改成 `explicit`（仍显示 `ftps://`）。
2. 匹配键是 host + port + security + user（匿名用户名固定为 `anonymous`）。大小写：host 按 DNS 习惯比较，user 按服务器原样。
3. 命中已有记录则用它的 id。未命中则新建记录再导航。
4. 没有口令（URL 没有、凭据库也没有）且不是匿名：先打开连接对话框，成功后再 `NavigateTo`。已有口令则直接登录，失败再回到对话框。
5. 远端路径写成 `keel:ftp:<id>\...`。拒绝空段、`.`、`..`。

## 7. 连接、凭据、会话

### 7.1 持久化

新文件 `%LOCALAPPDATA%\Keel\ftp_connections.json`，不改 `networks[]` schema：

```json
{
  "connections": [
    {
      "id": "a1b2c3d4e5f6",
      "name": "NAS",
      "host": "192.168.1.10",
      "port": 21,
      "security": "none",
      "user": "alice",
      "passive": true,
      "encoding": "utf8",
      "start_path": "/",
      "pinned": false,
      "pin_sha256": ""
    }
  ]
}
```

`security`：`none` | `explicit` | `implicit`。  
默认端口：明文与显式 21，隐式 990。  
`passive` 默认 true。关掉则走主动模式：`CURLOPT_FTPPORT`，由本机监听、服务器反向连回数据端口。  
`pinned`：是否出现在网络页。地址栏第一次打开的连接写入本表，`pinned=false`。用户固定后改为 true。移除连接时删记录、凭据和钉扎。  
`pin_sha256`：用户确认信任的公钥 SHA-256，空表示按系统校验。加载时忽略并丢弃任何 `pass` / `password` 字段，保存时也不写。  
密码不进 JSON、不进日志、不进已保存 URL。解析 `ftp://user:pass@host` 时密码只用于这一次登录，然后丢弃。

### 7.2 凭据

Windows Credential Manager：`CredWriteW` / `CredReadW`，`CRED_TYPE_GENERIC`，目标名 `Keel:ftp:<id>`，用户名为登录名，密码为口令。勾选记住密码才写入。去掉勾选、改用户名或移除连接时 `CredDeleteW`。匿名连接不写凭据（用户名 `anonymous`，密码用 `keel@localhost`）。

登录只设 `CURLOPT_USERNAME` 和 `CURLOPT_PASSWORD`，口令不放进 `CURLOPT_URL`。

连接对话框字段：显示名、主机、端口、加密（无 / 显式 TLS / 隐式 TLS）、用户名、密码、匿名、被动模式、记住密码、起始目录。提供「测试连接」：登录并 `PWD`，失败展示服务器回复，不创建导航。

证书：Schannel 默认 `CURLOPT_SSL_VERIFYPEER`。失败时用 `CURLOPT_CERTINFO` 取出公钥 SHA-256 给对话框，用户确认后把该值写入 `pin_sha256`，之后用 `CURLOPT_PINNEDPUBLICKEY`（`sha256//...`）连接。不使用 `CURLOPT_SSL_CTX_FUNCTION`，也不提供全局关闭校验。

### 7.3 线程与连接复用

- 一个 `FtpWorker` 线程，进程内所有 FTP 操作都在其上使用 curl multi。UI 线程只投递请求和接收结果。
- 每个连接 id 是逻辑会话（主机、端口、加密、用户、编码、被动/主动、证书钉扎）。它不占一条常驻控制连接。
- 每次列目录、QUOTE（改名、删除、建目录）和每次 RETR/STOR 都是一次完整 easy perform，各自登录自己的控制连接。传输结束后，curl 连接缓存可以复用空闲 TCP。
- 同一主机同时最多 2 个进行中的 easy。列表、上传、下载都占这个名额，第三个操作排队。不同主机互不影响。
- 取消是 `curl_multi_remove_handle`。导航 generation 变化时，进行中的列表 perform 被移除，过期结果丢弃。
- 不在应用层对一条正在传输的控制连接发 NOOP。掉线后下一次 perform 重新登录。

编码：登录后 `FEAT`，支持则 `OPTS UTF8 ON`。连接记录 `encoding=utf8` 失败时，按系统 ANSI 代码页解码文件名并记住这次回退，避免中文名乱码后仍反复按 UTF-8 解析。

列目录优先 `MLSD`，服务器不支持时退回 `LIST` 并解析常见 UNIX / DOS 格式。

## 8. 与本地目录对齐的操作

| 操作 | 行为 |
|---|---|
| 进入目录、后退、前进、面包屑 | 虚拟路径导航，worker 枚举填 `DirEntry` |
| 地址栏输入 `ftp://` / `ftps://` | 按第 6 节匹配或新建连接记录；缺口令先弹对话框，成功后再导航 |
| 复制到本地、从本地粘贴、拖入拖出 | RETR / STOR，进度走现有任务条 |
| 同服务器复制 | 先 RETR 到临时文件再 STOR（FTP 无通用服务端复制） |
| 同服务器移动 / 重命名 | `RNFR` + `RNTO` |
| 跨服务器移动 | 下载到传输临时文件，再上传到目标。目标上传成功后才删源。取消或崩溃发生在删源之前：源保留，目标半成品按取消规则删除，任务为已取消。删源已开始则任务为部分成功，已删的源不再自动恢复 |
| 删除文件 / 空目录 | 可撤销时先把内容落到撤销载荷，写上 `UndoEntry`，再 `DELE` / `RMD`。非空目录按子项深度优先，每个已落盘的子项单独可撤销 |
| 新建文件夹 | `MKD` |
| 新建空文件 | `STOR` 零字节 |
| 打开 / 预览 | 下载到会话临时目录再交给现有预览或 Shell 打开。再次打开同一 size+mtime 用缓存 |
| 多选、框选、键盘 | 不改选择模型，只换 caps |
| 冲突 | 沿用 `CollisionPolicy`：替换、保留两者、跳过。替换 = 覆盖 STOR |
| 撤销 | 重命名与同服务器移动反向 RNTO；新建则删除。删除的撤销是把载荷 STOR 回去。载荷没写完、文件缺失或被清掉时，该项 `supported=false`，界面不再显示可撤销 |
| 搜索 | 仅当前列表过滤。不做服务器搜索，不进索引 |
| 属性 | 名称、大小、修改时间、远端路径、连接名。不调 Shell 属性页 |
| 标签、工作区固定文件内容 | 第一期不做（没有本地持久身份）。连接本身可固定到网络页。第二期：FTP 目录可进星标收藏夹与快速访问，其后工作区可含 FTP（见 `docs/adr/0001-ftp-locations-in-places.md`） |

`SelectionKind::Ftp`：文件与文件夹允许复制、剪切、删除、重命名（单选）。连接根允许粘贴和新建，不允许删除根、不允许把根送进回收站。

删除确认写明「FTP 上的删除无法放入回收站」。

操作结束后刷新源目录和目标目录（`refresh_directories` 语义对齐手机，但是 FTP 路径）。

## 9. 传输

不调用 `CopyFile2`，不把 FTP 路径送进 `IsShellTransferRequest`。

`OpRequest` 增加 FTP 标记（源或目标为 `IsFtpPath`）。`OpsManager` 把这类任务交给 `ftp_transfer`：

- 进度：已传字节 / 总字节（`SIZE` 拿不到则总字节未知，仍报告已传）。
- 取消：`curl_multi_remove_handle`。已写出的半成品远端文件删除；删不掉则任务结果里说明残留路径，任务状态是已取消，不是成功。
- 并发：同一主机同时最多 2 个 easy perform。不同主机互不影响。
- 传输类型固定为二进制（`TYPE I`）。不提供 ASCII 模式，避免改写换行后损坏文件。
- 传输和预览临时文件：`%LOCALAPPDATA%\Keel\ftp-cache\<id>\`，LRU 上限 512 MB。退出时删除未完成的传输半成品。预览缓存可以留在这个上限内。
- 撤销载荷：`%LOCALAPPDATA%\Keel\ftp-undo\<id>\`，不参与 LRU。对应撤销项被丢掉、被执行或被标成不可撤销之后再删文件。进程重启后若载荷还在且撤销栈有记录，该项仍可撤销；载荷不在则把该项标成不可撤销。

大目录删除/移动以子项为进度单位。子项失败则停在该项，已完成且已落盘的子项保持各自的撤销记录。

## 10. UI 接入点

- 连接服务器对话框（`src/ui/connect_server_dialog.*`）在识别到 `ftp://` / `ftps://` 时展开 FTP 字段；SMB 字段保持现状。
- 网络页（`keel:networks`）增加「FTP 连接」分组：已保存连接、状态（未连接 / 在线 / 失败）、连接、断开、编辑、移除。
- `OpenServerAddressText`（`src/app/app_network_page.cpp`）：`Ftp` 不再弹「暂不支持」。按第 6 节匹配连接；缺口令时打开对话框，成功后再 `NavigateTo`。
- 文案只改 `tools/l10n/catalog.tsv`，再跑 `python tools/l10n/gen_strings.py`。现有 `ServerAddressUnsupportedFormat` 仍给 SFTP 等使用。

## 11. 错误

| 情况 | 界面 |
|---|---|
| 登录失败（530） | 连接对话框内错误，可改密码重试 |
| 证书不受信 | 用 `CURLOPT_CERTINFO` 展示公钥 SHA-256。用户确认后写入 `pin_sha256`，用 `CURLOPT_PINNEDPUBLICKEY` 重试 |
| 超时 / 无法连接 | 列表错误页，可重试 |
| 550 权限 | 该项失败原因写入任务结果 |
| 被动模式被服务器拒绝 | 任务或列表错误说明可在该连接设置里改为主动模式 |
| 会话在浏览中掉线 | 自动重连一次；仍失败则当前页进入错误态 |
| 取消 | 已完成子项保留，当前子项中止 |

协议跟踪写入 `%LOCALAPPDATA%\Keel\keel_ftp.log`，单文件上限 1 MB，循环覆盖。日志去掉 `PASS` 行、`CURLOPT_URL` 里的 `user:pass@`，以及 username/password 选项的值。

## 12. 测试与功能验证

功能是否成立，以本节为准。自动化假服务器负责协议顺序和状态机。功能验收负责用户能看见的操作，使用本机隔离的 FTP 服务，不使用用户自己的文件，也不把公网 NAS 当门禁。第 13 节的每一步做完时，跑该步已经覆盖的自动化用例；全部步骤做完后，按第 12.4 节做完第 12.3 节，才算这次交付完成。

### 12.1 自动化

协议核心做成可注入的假服务器（本地 TCP，收发固定 FTP 对话），不依赖外网。用例放 `src/bench/`：

- 地址解析：`ftp://`、带用户、带端口、`ftps://`、密码不进入可保存字段、不生成 UNC、`sftp://` 仍 Unsupported。
- 匹配键：同主机不同用户、不同端口、不同 `security` 得到不同 id；相同键复用 id。
- 路径：往返、拒绝 `..`、根目录。
- 登录、LIST/MLSD 回退、UTF-8 与代码页回退。
- 每个 RETR/STOR/LIST 各是一次登录。同一主机第三个 perform 排队，前一个结束后才开始。
- RETR/STOR 进度，以及 `curl_multi_remove_handle` 之后任务为已取消。
- RNFR/RNTO、MKD。
- 可撤销删除的命令顺序是先 RETR 完成，再出现 `DELE`。载荷目录在 `ftp-undo`，不在会被 LRU 清掉的 `ftp-cache`。
- 代际：快速切换目录时旧列表不能覆盖新列表。
- JSON 无密码字段；读入时丢弃 `pass` / `password`。

### 12.2 模式覆盖

| 模式 | 是否交付 | 在哪里验收 |
|---|---|---|
| 明文 FTP，被动（默认） | 是 | 第 12.3 节前半，账户 `keel-a` |
| 明文 FTP，主动 | 是 | 第 12.3 节「主动模式」：列出并下载 |
| 显式 FTPS，被动 | 是 | 第 12.3 节「显式 FTPS」 |
| 隐式 FTPS，被动，端口 990 | 是 | 第 12.3 节「隐式 FTPS」 |
| 匿名登录 | 是 | 第 12.3 节「匿名」 |
| SFTP | 否 | 第 12.1 节断言 `sftp://` 仍为 Unsupported |
| ASCII（`TYPE A`） | 否 | 不出现在连接对话框里 |

主动模式不单独再跑一套上传、删除和撤销。那些操作在明文被动上做完；主动模式只证明数据连接能列出并下载。

### 12.3 验收用例

下表是验收时要看到的结果。环境、样本、顺序、记录和通过标准在第 12.4 节。某一行的预期没有出现，该行失败，整次验收不通过。

| 操作 | 怎么做 | 预期 |
|---|---|---|
| 未保存地址 | 地址栏输入 `ftp://user@127.0.0.1/测试目录`，URL 不带密码 | 先出现连接对话框；登录成功后进入该目录；地址栏显示 `ftp://`，历史里是 `keel:ftp:<id>` |
| 再次输入同一地址 | 同一 host、端口、加密、用户 | 不再新建第二条连接 |
| 同主机另一用户 | 换用户名再打开 | 另一条连接，列表是该用户看到的目录 |
| 后退 / 前进 / 历史 | 进入子目录，后退，前进，再从历史打开 | 目录正确；地址栏是 `ftp://` 或 `ftps://` |
| 重启后的历史 | 记下 id 后删掉连接记录，再点历史 | 提示重新连接，不打开空列表冒充成功 |
| 固定到网络页 | 固定、断开、再从网络页进入 | `pinned=true`，能再次进入同一路径 |
| 复制到本地 | 拖一个文件到本地目录 | 字节数与源一致，任务成功 |
| 从本地粘贴 | 复制本地文件到 FTP 目录 | 服务器上出现该文件，刷新后可见 |
| 同目录重名 | 再粘贴同名文件 | 出现现有冲突选择；替换覆盖，保留两者得到新名字 |
| 同服务器复制 | 复制到另一远端目录 | 任务标题含经本机中转；两端都有文件 |
| 重命名 / 新建文件夹 | 各做一次 | 列表刷新后名称正确 |
| 删除与撤销 | 删一个小文件，再撤销 | 确认文案写明不能进回收站；撤销后文件回来，内容一致 |
| 撤销载荷位置 | 删除小文件后、点撤销前，看 `%LOCALAPPDATA%\Keel\ftp-undo\<id>\` | 载荷文件在；`ftp-cache` 里没有这份撤销副本。缓存淘汰由第 12.1 节自动化覆盖，手工不必传满 512 MB |
| 取消上传 | 上传过程中取消 | 任务为已取消；远端没有完整新文件，或结果里写明残留路径 |
| 拖放 | 从本地拖入，从 FTP 拖到本地 | 与复制到本地、从本地粘贴的结果相同 |
| 打开文件 | 双击一个小文本文件 | 能打开；第二次打开不重复下载同一 size 与 mtime |
| 中文名 | 上传和列出中文文件名 | 名称不乱码；若服务器无 UTF-8，回退代码页后仍稳定 |
| 显式 FTPS | 连接 `keel-tls` | 先失败并展示 SHA-256；确认后连上；`security=explicit`。重启后仍用已保存的 pin，且没有全局关掉校验 |
| 隐式 FTPS | 地址栏输入 `ftps://keel-imp@127.0.0.1/` | 连到 990，`security=implicit`；证书确认后能列出 `imp-a`；与显式那条不是同一条连接。再退出打开一次，不必重新点信任 |
| 匿名 | 对话框勾选匿名，连 `anonymous` | 能列出 `anon-a`；凭据库没有这条连接的口令 |
| 主动模式 | 服务器拒绝被动后，只对 `keel-a` 关掉被动，列出并下载 `readme.txt` | 本地文件内容是 `alpha`；失败时错误指向该连接的主动模式开关 |
| 明文密码 | 看 `ftp_connections.json` 和 `keel_ftp.log` | 两处都没有口令 |

公网站点和真实 NAS 不作为门禁。

### 12.4 验收怎么做

验收人用本次构建的 `keel.exe`，对本机测试服务走完第 12.3 节。不使用用户自己的目录，不改已有的 SMB 固定项。

**准备服务（FileZilla Server 或同等程序，只监听本机）：**

1. 明文监听 `127.0.0.1:21`，被动端口用一段本机范围（例如 50000–50100）。
2. 用户 `keel-a`，根目录 `plain-a`。用户 `keel-b`，根目录 `plain-b`。匿名用户 `anonymous`，根目录 `anon-a`。三个目录互相分开，密码只发给前两个用户。
3. 显式 FTPS 用服务器自己生成的证书，仍走 21 端口，账户 `keel-tls`，根目录 `tls-a`。隐式 FTPS 另听 `127.0.0.1:990`，账户 `keel-imp`，根目录 `imp-a`，放一个 `imp.txt`。不要给 Keel 预先安装这些证书。
4. 在 `plain-a` 里放好：`readme.txt`（内容一行 `alpha`）、`子目录\note.txt`、`中文名.txt`。`anon-a` 里放 `anon.txt`。
5. 在本地另建 `D:\keel-ftp-accept\local\`，放入 `from-pc.txt`（内容一行 `beta`）。这个目录只给验收用。

**准备 Keel：**

1. 记下本次 `keel.exe` 的路径和它对应的 git 提交。
2. 打开 `%LOCALAPPDATA%\Keel\ftp_connections.json`。文件不存在就从空表开始。不要删除里面已有的连接。
3. 验收中新建的连接，结束时在网络页里移除。移除必须同时删掉对应凭据。

**执行顺序：**

1. 按第 12.3 节从上到下做。上一行会留下的文件或连接，下一行可以接着用。`keel-b` 只用于「同主机另一用户」。`keel-tls` 只用于「显式 FTPS」。`keel-imp` 只用于「隐式 FTPS」。`anonymous` 只用于「匿名」。
2. 「主动模式」单独做：在服务器上暂时拒绝被动数据连接，只对 `keel-a` 这条 Keel 连接关掉被动模式，列出并下载 `readme.txt` 后把服务器改回被动。
3. 需要重启的有三行：「重启后的历史」先正常退出 Keel 再打开；「显式 FTPS」和「隐式 FTPS」各自在确认 pin 之后再退出一次，确认不用重新点信任。
4. 每行做完立刻记结果，不要等全部做完再回忆。

**每行记录这些：**

- 通过或失败。
- 地址栏上实际看到的字符串。
- 任务条上的最终状态（成功、已取消、部分成功）和失败时的原文。
- 服务器目录里多出来或少掉的文件名。
- 看口令的那一行：写明 JSON 和 `keel_ftp.log` 里没有 `keel-a`、`keel-b`、`keel-tls`、`keel-imp` 的密码，匿名连接也没有凭据条目。

记录放在当次验收说明里，至少包含日期、`keel.exe` 路径、git 提交、服务程序名称。不要求提交进仓库。

**通过：** 第 12.1 节自动化用例通过，并且第 12.3 节每一行都有记录且为通过。缺一行、或预期没有出现，就是不通过。

**做完后：** 在网络页移除本次新建的全部连接，确认 JSON 里没有它们的 id，确认 `ftp-undo` 和 `ftp-cache` 下对应目录已可以删掉。测试服务可以停掉。已有的其他 Keel 连接保持不动。

## 13. 实施顺序

目标体验一次设计完，按下面顺序落地，每步可独立验证：

1. **路径 + 解析 + 假会话枚举**：`ftp://` 能进列表，数据来自假服务器。
2. **真实 libcurl 登录与列目录**，连接对话框和网络页分组。
3. **下载、上传、打开预览**。
4. **删除、重命名、新建、同服务器移动、冲突与撤销**。
5. **拖放、多选任务、断线重连、证书钉住、主动模式开关**。

第 1 步之前不改 UI 文案以外的 SMB 行为。`network_connect_parse_test` 里「ftp 为 Unsupported」的断言要改成 `Ftp`，并补一条 `sftp` 仍 Unsupported。用户可见的完成标准是按第 12.4 节做完，第 12.3 节每一行都通过。第 12.2 节里标成「否」的模式不在这次验收里。

## 14. 风险

- **LIST 格式碎片化**：只承诺 MLSD 与常见 UNIX/DOS LIST。怪异服务器显示未知项为文件，并在日志留原始行。
- **同服务器复制成本**：必须经本地临时文件，大文件复制会占双倍磁盘与带宽。任务标题写明「经本机中转」。
- **体验不可能与 NTFS 完全相同**：无回收站、无即时监视、延迟高于本地。交互控件相同，语义差异只出现在确认文案和失败原因里。
- **打包体积**：静态 libcurl + Schannel 会增大 `keel.exe`。实施时记录增量，不为此改运行时分发方式。
