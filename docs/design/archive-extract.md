# 压缩包双击解压实现方案

状态：待审核。本文是实现依据。术语以根目录 `GLOSSARY.md` 的「压缩」一节为准。

## 1. 冻结基线

- Git：`f248c1f021dff05eff4c31099f625507a9aea7ac`，分支 `cursor/ftp-connection`。工作区已有未提交的 `GLOSSARY.md`，实现时保留。
- 版本文件：`version.txt` 当前 `1.0.61`。版本号、安装包和推送不在本方案的功能范围内，验收通过后再做。
- 宿主 API：系统 `archiveint.dll`（Windows 10 1803 起随系统提供的 libarchive）。本仓库已经按导出函数名动态加载，见 `src/app/zip_compress.cpp` 的 `WriterApi` 与 `src/preview_host/archive_listing.cpp` 的 `LibArchive`。官方稳定文档是 libarchive 的 `archive_read` / `archive_entry` 手册；Windows 不保证导出列表的独立文档。可行性前提是：只使用下面点名的、且 `GetProcAddress` 成功的导出；缺任一所需导出则该条读取路径失败，不猜测序号或调用未检查的函数。
- 预览进程：`archive_listing.cpp` 只编进 `Keel.Preview.exe` 和若干测试，不编进 `keel.exe`。主程序不能调用 `MakeArchiveListing`。

## 2. 范围

### 目标

在活动窗格列出的可写本地或 UNC 文件夹里，双击或 Enter 压缩包时，把内容解进一个新的解压落点。行为以已经约定的条目为准，本节不另改口。

### 非目标

- 不新增右键命令，不改「打开」。
- 不处理 rar、cab、iso、xz、bz2、txz、tbz2、wim、分卷。
- 不做密码框，不进撤销，不递归解压条目里的压缩包。
- 不改预览里双击条目的现有行为。
- 不在启动时扫描残留工作文件夹。
- 不设解压后字节数上限。中央目录按记录流式读取，不把整张表载入内存。

### 触发与拒绝

`OpenSelected` 增加默认参数 `extract_archives = false`。只有两处传入 `true`：`ExecuteFileClickOpen`（双击，`file_click_controller.cpp`）和 `app_input.cpp` 里列表的 `VK_RETURN`。`CmdOpen`、右键「打开」、详情打开、快速预览打开、`nav.open` 保持默认，压缩包仍 `OpenWith`。

`extract_archives` 为真时，合格压缩包入队并且不再 `OpenWith`。文件夹、设备、FTP 和非压缩文件仍走 `OpenSelected` 现有分支。已在本窗口队列中或正在解压的同一路径：不入队，也不 `OpenWith`。

同时满足才入队，否则在这两处仍按今天的方式打开：

- 扩展名是 `.zip`、`.7z`、`.tar`、`.gz`、`.tgz`，或文件名以 `.tar.gz` 结尾。比较不区分大小写。`.gzip` 不算。
- 不是快捷方式（`link_target` 非空则打开）。
- `tab->current_path` 非空、不是 `fs::IsVirtualPath`、不是 `fs::IsFtpPath`、不是 `fs::IsDevicePath`、`tab->net_readonly` 为假。
- 该文件的父目录与 `tab->current_path` 规范化后相同。

混选时普通文件仍立即走原来的打开。压缩包按选中列表的顺序入队。

## 3. 模块

| 模块 | 文件 | 职责 |
| --- | --- | --- |
| zip 目录 | 新建 `src/common/zip_catalog.h/.cpp` | 流式访问中央目录。名称解码与今天 `archive_listing.cpp` 的 `DecodeName`、Info-ZIP `0x7075`、通用位 `0x0800` 相同。 |
| 预览接缝 | 改 `src/preview_host/archive_listing.cpp` 的 `ListZip` | 改为调用 `zip_catalog`，预览自己仍在 10 万条和 64MB 处截断并标 `incomplete`。提取不使用这两个上限。 |
| 解压引擎 | 新建 `src/app/archive_extract.h/.cpp` | 无 UI。识别、工作文件夹、写出、改名、删除。可单独链接进测试。 |
| 队列与提示 | 新建 `src/app/archive_extract_ui.h/.cpp` | 每窗口一条队列、snack、取消、结束时选中。 |
| 打开入口 | `OpenSelected(..., extract_archives = false)` | 只有双击和列表 Enter 传入 true。 |
| 消息 | `src/app/app_messages.h`、`app_main.cpp` | 新消息，不复用 `WM_ZIP_*`。 |
| 状态 | `AppState` | 队列、取消旗标、工作线程。每个 HWND 一份 `AppState`（`GetAppState`）。 |
| 文案 | `tools/l10n/catalog.tsv` 后运行 `python tools/l10n/gen_strings.py` | 不手改生成文件。 |

`zip_catalog` 同时加入 `keel`、`keel_preview` 和现有编译了 `archive_listing.cpp` 的测试目标。

## 4. 不变量

1. 真相源是压缩包文件字节和双击当时的窗格路径。解压期间不重新解释后缀。
2. 最终可见结果只有成功改名后的解压落点。失败、取消、改名冲突都不留下可见半份，除非删除工作文件夹失败。
3. 工作文件夹在目标文件夹内，属性为 `FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM`。成功改名后去掉这两位，落点是普通文件夹。
4. 不创建符号链接、硬链接、设备、管道、套接字。不把绝对路径、盘符或 `..` 改写进落点。
5. 不写只读、隐藏、系统属性。有修改时间则调用 `SetFileTime` 写入。
6. 一个窗口同时只有一条解压队列，条目顺序执行。窗口之间不共享队列，也不共用取消消息。压缩的 `WM_ZIP_CANCEL` 只取消压缩。
7. 同一规范化路径已在本窗口队列中或正在解压时，双击和 Enter 不入队，也不打开。
8. 每份开始时才用当时目录决定最终名字。`(2)` 到 `(999)`。改名时名字已被占用则这份失败，不覆盖。
9. 进程被杀时可以留下工作文件夹。本次不在启动时清理。

## 5. 名字与占用

`StemOf`：

- 不区分大小写，以 `.tar.gz` 结尾：去掉这 7 个字符。`Report.TAR.GZ` 的主名是 `Report`。
- `.tgz`、`.zip`、`.7z`、`.tar`、`.gz`：去掉最后一个点及其后。规则与触发使用同一套大小写比较。
- 去掉后为空，或结果是 Windows 保留设备名（`CON`、`PRN`、`AUX`、`NUL`、`COM1`–`COM9`、`LPT1`–`LPT9`，不区分大小写，忽略尾部空格和点），这份失败。

落点目录 = 目标文件夹 + `\` + 主名。从主名，然后 `主名 (2)` … `主名 (999)`，选第一个 `GetFileAttributes` 失败的名字。全部被占用则失败。

纯 `.gz` 的内部文件名：gzip 头里的原名；没有则用主名。原名含 `\`、`/`、盘符、`..`，或 Windows 不能作为单个文件名（保留名、尾部空格或点、非法字符），整份失败。不把原名改成安全名字。

## 6. 引擎

对外只有一个阻塞函数，调用方保证不在 UI 线程：

```text
ExtractArchive(archive, dest_dir, cancel) -> ExtractResult
```

`ExtractResult`：`ok`、`cancelled`、`error`（给汇总用的短句）、`output_path`（成功时的落点）。

步骤：

1. 创建工作文件夹。名字为 `.{guid}.keel-extract`，已存在则换 guid。创建后立刻设隐藏和系统属性。
2. 按后缀选择读取器，写入工作文件夹。
3. 取消或失败：删除工作文件夹。删除失败时 `error` 带上该路径，`ok` 为假。
4. 成功：若最终名字此时已存在，删除工作文件夹并失败。否则 `MoveFileExW` 改名，再 `SetFileAttributesW` 为 `FILE_ATTRIBUTE_DIRECTORY`（清掉隐藏和系统）。改名或清属性失败则删除工作文件夹（或已改名的目录，若清属性失败则把该目录删掉，避免留下隐藏落点）并失败。

删除是工作线程上的递归删除，只删除本次创建的工作文件夹。不调用资源管理器的回收站。

### 6.1 zip

`VisitZipCatalog` 按中央目录顺序回调。沿用现有 EOCD / ZIP64 定位（`archive_listing.cpp` 的 `ListZip`）。额外记录本地头偏移：中央目录偏移 42 的 4 字节；为 `0xFFFFFFFF` 时从 extra `0x0001` 按 ZIP 规范补上出现过的 64 位字段（解压大小、压缩大小、本地头偏移，只补那些 32 位值为全 1 的字段）。多卷（磁盘号非 0）失败。

加密（通用位 0）在写出任何条目前失败，文案说明该包有密码。

写出不使用 libarchive 的路径字符串。读取字节时用 libarchive 的 `archive_read_support_format_zip` 按相同顺序取下一条，只消费数据：

- 条数必须与目录回调次数相同。
- 每条解压后的字节数必须等于目录里的 size。
- 任一不等则整份失败，不按 libarchive 的名字另找条目。

目录项只建文件夹。文件写入工作文件夹内的相对路径。方法由 libarchive 解开；libarchive 解不开则整份失败。

名称检查在创建之前。不通过则整份失败。不把归档里的原始字符串交给 `CreateFileW` 或 `CreateDirectoryW`。规则：

- 把 `/` 和 `\` 都当作分隔符再分段。拒绝空段、`.`、`..`、盘符、UNC、绝对路径、前导分隔符。
- 每一段不是保留设备名，不含 `<>:"|?*` 和控制字符，不以空格或点结尾。
- 只用通过的段用 `\` 拼到工作文件夹下。`GetFullPathNameW` 的结果必须等于工作文件夹，或以 `工作文件夹\` 为前缀（比较前都规范化、不区分大小写）。否则整份失败。
- 同一份内两条规范化后的路径相同（大小写不敏感）则失败。

### 6.2 7z、tar、tar.gz、tgz

动态加载并要求这些导出存在，否则这份失败，错误为库不可用：

已有：`archive_read_new`、`archive_read_support_filter_all`、`archive_read_support_format_all`、`archive_read_support_format_raw`、`archive_read_open_filename_w`、`archive_read_next_header`、`archive_read_data`、`archive_read_free`、`archive_format`、`archive_filter_code`、`archive_entry_pathname_w`、`archive_entry_size`、`archive_entry_size_is_set`、`archive_entry_mtime`、`archive_entry_filetype`、`archive_entry_is_encrypted`。

新增：`archive_entry_hardlink` 或 `archive_entry_hardlink_w`。两个都没有则 7z/tar/gz 路径失败。

打开方式：

- `.tar.gz`、`.tgz`：`support_format_tar` + `support_filter_gzip`。格式码不是 tar（现有代码里的 `0x30000`）则走 6.4 的二次解压。不要启用 `format_all`，避免内容被当成另一种包。
- `.tar`：只启用 tar 格式。格式不是 tar 则失败。
- `.7z`：只启用 7z 格式（`archive_read_support_format_7zip`，必须导出）。格式不是 7z 则失败。
- 加密条目：整份失败并说明有密码。

`filetype & 0170000` 只接受普通文件 `0100000` 和目录 `0040000`。符号链接 `0120000`、硬链接名非空，以及其他类型，整份失败。

路径检查与 zip 相同。名字只用 `archive_entry_pathname_w`；它为空则这份失败，不用 UTF-8 名兜底，避免两套名字。

### 6.3 纯 gz

只启用 `support_format_raw` 和 `support_filter_gzip`。不启用 tar/zip/7z。读出的唯一一条写成工作文件夹里的一个文件。字节流即使是 tar 或 zip 也不再解析。

原名取 `archive_entry_pathname_w`。为空则用主名。多条条目则失败。

### 6.4 套层的临时文件

仅 `.tar.gz` 和 `.tgz`，且 6.2 的 tar 读取没有给出 tar 条目时：

1. 用 raw + gzip 把流写到工作文件夹里的隐藏文件 `inner.tar`。
2. 若文件头不是 tar（偏移 257 处为 `ustar`，或旧 tar 的校验和字段可计算），删除并整份失败。
3. 用 6.2 的 tar 读取器解 `inner.tar`，条目直接写到工作文件夹。
4. 无论成败都删除 `inner.tar`。

不把 `.gz` 送进这一步。

### 6.5 修改时间

zip 用中央目录的 DOS 时间，经 `DosDateTimeToFileTime`。libarchive 路径用 `archive_entry_mtime` 转 UTC `FILETIME`。没有时间则不调用 `SetFileTime`。目录时间在其子项写完之后再设。

## 7. 队列与界面

`AppState` 增加本窗口的解压队列。UI 线程入队，该窗口一个背景线程按顺序取走。线程优先级 `THREAD_PRIORITY_BELOW_NORMAL`，与压缩相同。

入队记录：归档路径、目标文件夹、发起窗格在当前 split 树中的身份（供结束时查找；窗格已销毁则只跳过选中）、最终不在入队时计算。

每份队列项有自己的 id。`WM_EXTRACT_CANCEL` 只把此刻已入队或正在执行的 id 放进取消集，不把一个窗口旗标永久设为真。之后新入队的 id 不在集里，会正常执行。工作线程在每条条目之间和每次读缓冲之后看当前 id 是否在集里。在集里且尚未开始的项不创建工作文件夹。正在执行的项删除工作文件夹。

进行中的 snack 与压缩相同：从这次队列里第一份开始计时，满 400ms 仍未结束才出现，份与份之间不重置。文案为当前这份的文件名，动作为取消。队列结束后用一条结果替换 snack：

- 只有一份且成功、失败或取消：对应单份文案。
- 多份：成功数、失败数、取消数。失败按「文件名：原因」逐行列出。取消数只计用户取消时尚未开始和正在进行的份数，不含失败。
- 一份失败不停止后续。只有取消才停止后续。

结束时选中，必须同时满足：

- 发起窗格仍在这个窗口的 split 树里。
- 该窗格 `current_path` 仍是入队时的目标文件夹。
- 该窗格仍是活动窗格。

完成消息到达时不选中。只记下成功落点并 `RefreshPath` 目标文件夹。等该窗格的快照已经包含这些名字时再检查上面三个条件。三个条件仍成立才一次选中；有一个不成立，包括期间换成了别的活动窗格，就不改任何选中。不使用边到边选的 `ExpectArrival`。这次完成用一个序号，过期的刷新不能再选。

窗口关闭时取消本窗口队列并等待工作线程退出，避免销毁 `AppState` 后仍写消息。等待放在已有的关闭路径旁，与 `CancelZipJobs` 相邻，但解压要等线程结束，因为还要删工作文件夹。

## 8. 文案

在 `catalog.tsv` 新增 id，不改旧 id。至少包括：正在解压、单份成功、单份失败、单份取消、多份汇总、有密码、库不可用、路径不被接受、名字不能用、删不掉工作文件夹。英文列手写。繁体列留空，交给生成脚本。

## 9. 验收

新目标 `keel_extract_test`，只链接 `archive_extract.cpp`、`zip_catalog.cpp` 和它们的依赖。用临时目录，测完删除。

必须覆盖：

- zip 存储与 deflate，落点多一层；空 zip 得到空文件夹。
- 无 UTF-8 标志的 GBK 文件名与预览目录解析结果一致。断言直接比较 `VisitZipCatalog` 的名字。
- `../`、绝对路径、盘符、重复路径、符号链接、硬链接不产生落点。
- 加密 zip 失败且没有落点，错误属于有密码。
- `tar.gz` 得到内部文件，不留下 `.tar`。
- 内容为 tar 的 `.gz` 只产生一个文件，不展开。
- 已有同名文件时使用 `(2)`。`CON.zip` 失败。`Report.TAR.GZ` 的落点主名是 `Report`。
- 条目名 `a/../../outside.txt` 不在工作文件夹外留下文件，这份失败。
- 纯 `.gz` 的那一个文件在主名文件夹里面。
- 取消后工作文件夹不在。取消集只包含当时已入队的 id；取消之后入队的另一份仍会写出落点。
- 队列状态：失败继续、取消丢掉未开始项、同路径不入队也不打开。两套队列的取消集互不影响。这一组测抽出的纯队列，不创建窗口。解压不调用 `ops` 的撤销登记。

构建与运行：

```text
cmake --build build --target keel_extract_test
.\build\keel_extract_test.exe
cmake --build build --target keel
```

`keel` 只证明主程序仍能链上新文件。功能证据以 `keel_extract_test` 为准。不跑完整 `--selftest`。

## 10. 风险

- `archiveint.dll` 的 7z 支持随 Windows 版本变化。导出缺失或格式不符时这份失败，不回退到关联程序。验收环境若解不开准备的 `.7z`，该用例记录为环境限制，不用另一个库代替。
- GBK 用例依赖运行机器的 OEM 代码页。测试机不是中文代码页时，该用例改为构造「目录解析与提取使用同一 `DecodeZipName`」的对比，不把系统代码页写死成 936。
- 崩溃残留见不变量 9。
