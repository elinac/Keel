# nsh 能否重写 Keel：可行性评估

日期：2026-11-27。只读调查，未改产品代码。

## 结论

**不建议用 nsh 重写 Keel 全部功能。**

nsh（Native Shell）是 Longbridge 的跨平台 UI 框架：应用用 TSX 和/或 Rust 编写，引擎是 Rust，Windows 上画在 Win32 + Direct2D 窗口里。它不是文件管理器，也没有 Keel 所依赖的 Shell 命名空间、MFT/USN 索引服务、预览隔离进程、FTP 位置、云盘占位状态，或需要管理员权限的安装与 Windows 服务。

更窄的范围也站不住「把 Keel 迁过去」：nsh 的列表、分栏、多窗口和受限的 `fs/promises`（或应用自己的 Rust `std::fs`）只能重新做一个更小的目录界面。现有 Windows 产品特性要丢掉，等于另写一个程序，而不是在 nsh 上重放 Keel。

## 调查范围

nsh 的事实只来自本次实际打开的官网、官方文档和官方仓库 README。未把博客或二手综述当依据。未克隆仓库，也没有逐个 crate 审计源码。

Keel 的能力来自本仓库：`README.md`、`AGENTS.md`、`CMakeLists.txt`、`docs/releases/1.0.63.md`，以及 `src/app`、`src/ui`、`src/fs`、`src/ops`、`src/index`、`src/preview_host`、`src/shell_host`、`src/ipc`（经 CMake 目标引用）、`src/ai_host`、`src/setup` 中抽读的实现。`docs/releases/1.0.63.md` 只记录解压进度文案，不扩展能力面。

## nsh 是什么

### 语言

引擎、布局、渲染和平台层是 Rust。应用可以是 TSX（QuickJS 字节码；网页目标用浏览器的 JavaScript）、纯 Rust（任何平台都不带 QuickJS），或 TSX 再通过 nshm 调用 Rust。工具链是单个 `nsh` 可执行文件。

依据：<https://nsh.dev/docs>、<https://nsh.dev/docs/architecture.md>、<https://raw.githubusercontent.com/longbridge/nsh/main/README.md>

### 平台

同一应用模型覆盖 iOS、Android、macOS、Linux、Web、终端（TUI）和 GPUI 嵌入，以及 Windows。Windows 要求 Windows 10 1809 或 Windows 11；绘制是 Win32 + Direct2D，文字是 DirectWrite，文本输入是 NSH 自己的编辑器加 IMM32。WebView 需要 WebView2，否则显示占位。视频走 Windows 自带媒体栈，格式取决于本机编解码器。

依据：<https://nsh.dev/>、<https://nsh.dev/docs/windows.md>、<https://nsh.dev/docs/installation.md>、<https://raw.githubusercontent.com/longbridge/nsh/main/README.md>

本次打开的 Windows 文档、首页平台表和仓库 README 的绘制表写的是 Win32、Direct2D、DirectWrite。这些页面没有出现 DirectComposition。

### 进程模型

一个正在运行的应用是一个引擎：引擎线程跑应用逻辑（TSX 在 QuickJS，Rust 组件是原生代码），平台 UI 线程应用一批挂载操作。主线程不等待 JS。一个应用的多个顶层窗口共用这一个引擎和这一份 JS 运行时，信号和模块直接共享，窗口之间没有消息传递。

动态下发的 TSX 模块是另一层：宿主放入 `AppView` / `NshAppView` 后，每个模块在自己的 QuickJS VM 里跑，带内存、调用时间和节点上限。嵌入时每个 `AppView` 各自独立，一个宿主进程里可以同时有多个。

Rust 应用的运行器没有 JavaScript 引擎。TSX 的标准模块在 VM 里跑，能力在 Rust 侧检查；应用自己的 Rust 代码以进程权限运行。`blocking` / `background` 把阻塞或异步工作放到运行时线程，结果回到组件。

依据：<https://nsh.dev/docs/architecture.md>、<https://nsh.dev/docs/windows.md>、<https://nsh.dev/docs>、<https://nsh.dev/modules/standard-modules.md>、<https://nsh.dev/docs/sandbox-and-capabilities.md>

这是单进程、双线程（再加动态模块的额外 VM），不是 Keel 这种多可执行文件隔离。

### UI 模型

主路径是各平台自己的原生界面，不是终端应用，也不是整窗 WebView。Windows 默认后端是 Win32 窗口。终端后端用 ratatui 画在字符网格上（`nsh run --target tui`）。Web 后端输出 HTML/CSS，不是把桌面 UI 放进 WebView。`WebView` 和 `Video` 是树里的一个原生子视图。另有 GPUI 后端，供嵌进 GPUI / GPUI Kit。

桌面交互有多窗口、应用菜单、右键菜单、托盘和全局快捷键。窗口种类包括普通窗口、对话框、面板、弹出层和穿透点击的 overlay。右键菜单在桌面上是弹出层，在手机上是底部 sheet；Windows 上这些菜单是 Win32 菜单，条目由应用提供。

依据：<https://nsh.dev/docs>、<https://nsh.dev/docs/windows.md>、<https://nsh.dev/modules/nsh-desktop.md>、<https://nsh.dev/llms.txt>、<https://nsh.dev/docs/comparison.md>

### 扩展 / 插件

两条线：

- **nshm**：用 `nsh add` 安装的组件、模块和类。Rust nshm 是 crates.io 或 Git 上的 crate；TSX nshm 打进应用包。应用自己的 Rust 放在 `ext/`。
- **运行时签名包**：`.nshpkg`，Ed25519 签名。宿主校验后在沙箱 VM 里跑，只能使用宿主授予的网络、文件根、窗口种类等能力。宿主还可以注册自己的原生视图，供模块当子视图使用。

未声明 `capabilities` 的独立应用默认不做这套限制。一旦声明，未列出的能力拒绝。

依据：<https://nsh.dev/docs/nshm.md>、<https://nsh.dev/docs/sandbox-and-capabilities.md>、<https://nsh.dev/docs>、<https://nsh.dev/>

### 文件系统 API

TSX 的 `fs/promises` 导出的是：`readFile`、`writeFile`、`readdir`、`exists`、`mkdir`、`rename`、`unlink`、`rmdir`、`stat`、`lstat`、`readlink`。官方页写明这是 Node 形状的子集，类型表就是运行时导出的全部。

限制（同一页）：

- 路径先对 `capabilities.fs` 的 `read` / `write` 根做检查，符号链接也不能走出授权根。
- `readFile` 最大 64 MiB；`writeFile` 最大 8 MiB。
- `readdir` 最多 10 000 个名字（合计 1 MiB），超出以 `ERR_OUT_OF_RANGE` 拒绝。
- `Dirent` 只有 `name` 和 `isDirectory()`。`rmdir` 只删除一个空目录。
- 用户粘贴或放下的文件，在当次运行中可读该精确路径；放下的文件夹只授权列出这一层，里面的条目不授权，也不授予任何写操作。仅进入拖拽（`onFileDragEnter`）不授权。

Rust 侧对应 `std::fs`，在 `blocking` 里调用，不受上述 TSX 配额约束，权限是进程权限。浏览器上的文件是源站私有文件系统（OPFS），进程和原始 TCP 不可用。

依据：<https://nsh.dev/modules/standard-modules.md>、<https://nsh.dev/docs/sandbox-and-capabilities.md>

### Shell 集成

`nsh/desktop` 提供的是应用自己的窗口、标题栏、显示器、应用菜单、上下文菜单、托盘、全局快捷键、登录启动项，以及系统用「打开方式」启动本应用时的 `openFiles`。菜单是系统菜单控件（Windows 上是 Win32 菜单），标签和角色由应用填写。托盘在 Windows 通知区只显示图标。登录项是当前用户 Run 键里的一项。`process.spawn` / `process.run` 直接执行程序和参数数组，不经过 shell；子进程环境是一小份宿主变量加显式授权的名字。

`picker` 能力授予的是系统相册选择器（以及打开 `nsh-extra` 的 Photos 时的照片库），不是通用文件对话框。`openUrl` 在任何授权下都不会打开 `javascript:`、`data:`、`file:`。

依据：<https://nsh.dev/modules/nsh-desktop.md>、<https://nsh.dev/modules/standard-modules.md>、<https://nsh.dev/docs/sandbox-and-capabilities.md>

在已打开的 `nsh/desktop` 页面中，与文件相关的应用级 API 是 `openFiles`（应用自己声明的文件类型）。该页检索没有看到 Shell 命名空间、`IContextMenu`、`IFileOperation`、资源管理器右键动词或通用的打开/保存对话框。

### 安装

`nsh package --target windows` 生成目录、zip 和 Inno Setup 6 脚本；本机装了 Inno Setup 6 时才编译出 `*-setup.exe`。安装器不要管理员权限，装到当前用户的 `%LOCALAPPDATA%\Programs\`，开始菜单快捷方式和「已安装的应用」项；升级先关掉应用，不碰应用数据。可执行文件不签名，要发行需自行 `signtool`。登录启动项由卸载程序在卸掉它所启动的那份副本时去掉。

依据：<https://nsh.dev/docs/windows.md>

### 文档明确写出的边界

这些是打开的页面里直接写明的，不是从缺页推断的：

- Windows 文本框是 NSH 自己的编辑器加 IMM32，不是系统文本控件。macOS / iOS / Android / Linux / Web 才用各自的系统文本控件。（<https://nsh.dev/docs/goals.md>、<https://nsh.dev/docs/windows.md>、<https://nsh.dev/docs/comparison.md>）
- Windows 上 UI Automation 不暴露 alert dialog 和 toast。（<https://nsh.dev/docs/windows.md>）
- `process` 不经过 shell。（<https://nsh.dev/modules/standard-modules.md>）
- `fs/promises` 是具名子集，并带上面的大小和条目上限。（<https://nsh.dev/modules/standard-modules.md>）
- 布局由 Taffy 做 flexbox 和 CSS grid，不是完整的浏览器 CSS。（<https://nsh.dev/docs/comparison.md>）
- NSH 不是 React Native 兼容层；「NSH does not replace every Qt component」。（<https://nsh.dev/docs/comparison.md>）
- 文件索引、音视频处理和 OS API 由应用以 nshm 自己带进来，不是框架内置的索引器或媒体管线。（<https://nsh.dev/docs/comparison.md>）
- 安装器不要管理员，也不改应用数据；程序不签名。（<https://nsh.dev/docs/windows.md>）
- 对比页认为持续、高密度、每帧成千上万视图更新的场景更适合 GPUI Fast，而不是 NSH。（<https://nsh.dev/docs/comparison.md>）

以下能力在本次打开的模块目录（<https://nsh.dev/llms.txt>）、标准模块、桌面模块、Windows 页、沙箱页和安装说明里都没有对应 API：Windows 服务、NTFS MFT / USN、Shell 上下文菜单宿主、回收站、FTP/FTPS 客户端、OneDrive / 云占位符、DirectComposition、资源管理器替换、Win+E、打开/保存对话框接管。缺页不能证明源码里绝对没有私有实验，只能说明公开契约没有把它们当作 nsh 的能力。GitHub 代码搜索页没有返回可用的源码命中，见文末。

## Keel 能力面（仓库）

Keel 是 Windows C++20 文件管理器，UI 用 Win32、Direct2D 和 DirectComposition。文件系统、索引、预览和 Shell 工作放在后台或独立进程，不放到 UI 线程。（`AGENTS.md`、`README.md`）

发行目标（`CMakeLists.txt`）包括：

| 目标 | 角色 |
| --- | --- |
| `keel` | 主界面 `keel.exe` |
| `keel_index` | `Keel.Index.exe`，索引与查询宿主，会话助手或 Windows 服务 |
| `keel_content` | `Keel.Content.exe`，内容搜索增强包 |
| `keel_ai` | `Keel.AI.exe`，MCP 与助手宿主 |
| `keel_shell` | `keel_shell.exe`，Shell COM 隔离（回收站 / `IFileOperation`，以及上下文菜单） |
| `keel_preview` | `Keel.Preview.exe`，缩略图与预览解码隔离 |
| `keel_elevated` | 提权后的文件操作 |
| `keel_hotkey_broker` | 提权快捷键接收 |
| `keel_start_pin` | 开始菜单固定用的 DLL |

产品面向 Windows 10/11 x64，另有 Windows 8.1 x64 安装包。界面是简体中文、繁体中文和英文。（`README.md`）

抽读到的产品行为：

- 目录枚举在 `src/fs/fs_enum.cpp`（`FindFirstFileExW`、重解析点、盘符标签、BitLocker、网络 API、FTP 路径）。
- 多窗格是可保存的自由分割树（`src/app/split_tree_shape.h`）。视图模式含图标、列表、详细信息、平铺、内容（`src/ui/view_layout.h`）；照片墙在 README 和该头文件的分组注释里是标签页状态。
- 复制、移动、回收站删除、永久删除、重命名、撤销在 `src/ops/ops_manager.h` 的 `OpType`。回收站撤销走 `$Recycle.Bin`。Shell 路径和提权操作走独立宿主。
- 上下文菜单在 `src/shell_host/ctx_handlers.cpp`，使用 `shlobj.h` / `shobjidl.h`。
- 全盘索引读 NTFS `$MFT`（`src/index/index_mft.cpp`）和 USN 日志（`src/index/usn_stream.h`，`FSCTL_READ_USN_JOURNAL`）。服务名 `KeelIndex`（`src/setup/setup_common.h`）。
- 预览进程经命名管道服务请求（`src/preview_host/main.cpp`），解码范围包括图片、PDF、Office、压缩包列表、文件夹缩略图等（`CMakeLists.txt` 里 `keel_preview` 的源文件列表）。列表缩略图缓存在 `src/ui/thumbnail_cache.h`，绘制结果含位图、文本、压缩包、Markdown、表格、树。
- 拖放使用 Shell 的 `CFSTR_PREFERREDDROPEFFECT`、`CFSTR_PERFORMEDDROPEFFECT`、`CFSTR_FILENAMEW`（`src/ui/drag_drop.cpp`）。
- FTP/FTPS 是 `keel:ftp:` 位置（`src/fs/ftp_path.h`），连接对话框在 `src/ui/connect_server_dialog.h`。README 写明 FTP/SFTP/WebDAV 不算 SMB 支持；SMB 是 UNC / `smb://`。
- OneDrive 根内的行有同步状态（`src/ui/ui_view_model.h` 的 `OneDriveStateAt`），仅在线文件可显式下载后再预览（`README.md`）。
- 助手与外部 MCP 是增强包里的 `Keel.AI.exe`：`--mcp` 对 `keel.exe` 的工具代理说话，`--agent` 走兼容 OpenAI 的模型（`src/ai_host/main.cpp`）。README 写明外部 MCP、内置助手和原生插件 SDK 是三件不同的事。原生插件是同进程 C++20 DLL，不是沙箱。
- 合成器是 D3D11 + Direct2D + DirectWrite + DirectComposition，并处理 Mica（`src/ui/ui_compositor.h`）。
- 安装引导程序管理 `KeelIndex` 服务的停止、切换和卸载（`src/setup/setup_engine.cpp`、`src/setup/setup_uninstall.cpp`）。测试安装明确不碰机器范围安装和该服务（`src/setup/setup_common.h`）。

## 分组对照

判定只用三档：**可直接做**、**可包一层但丢失产品特性**、**做不到**。

「可包一层」指公开契约里有一块 UI 或一条 Rust/nshm 出口，应用得自己再写 Keel 已经有的行为，并且写完也不是现在的产品。它不是迁移路径。

| 能力组 | Keel 能力 | 最接近的 nsh 机制 | 判定 | 依据 |
| --- | --- | --- | --- | --- |
| 文件列表与导航 | `FindFirstFile` 枚举、重解析点、盘符/BitLocker、UNC/SMB、地址栏与别名、每目录记忆的视图与排序 | `List` / `Tree` 加 `fs/promises.readdir`，或 Rust `std::fs`。TSX 目录最多 1 万项，`Dirent` 只有名字和是否目录 | 可包一层但丢失产品特性 | Keel：`src/fs/fs_enum.cpp`、`README.md`。nsh：<https://nsh.dev/modules/standard-modules.md>、<https://nsh.dev/llms.txt>、<https://nsh.dev/docs/architecture.md> |
| 窗格 / 标签 / 布局 | 自由分割树、每标签一套目录和布局、工作区、窗口并排/平铺/合并并可撤销、双栏对比 | `Dock`、`SplitView`、`Tabs`、`Resizable`、多个 `Window`。Dock 保存的是面板布局数据，不是文件管理器工作区 | 可包一层但丢失产品特性 | Keel：`src/app/split_tree_shape.h`、`src/ui/view_layout.h`、`README.md`。nsh：<https://nsh.dev/llms.txt>、<https://nsh.dev/modules/nsh-desktop.md> |
| 选择与文件操作 | 复制/移动/删除/重命名/新建、暂停、冲突、撤销；回收站恢复；提权宿主；Shell 文件操作 | TSX 只有 `rename` / `unlink` / `rmdir` / `mkdir` / 有大小上限的 `writeFile`。没有复制、递归删除、回收站、进度或撤销。Rust 进程里可以调用 `std::fs` 或 Win32，那是重写 `OpsManager` | 可包一层但丢失产品特性 | Keel：`src/ops/ops_manager.h`、`CMakeLists.txt`（`keel_shell`、`keel_elevated`）。nsh：<https://nsh.dev/modules/standard-modules.md> |
| Shell 上下文菜单与资源管理器集成 | 系统与程序的右键菜单、回收站、默认文件管理器、Win+E、「打开文件所在位置」、实验性打开/保存对话框接管 | 应用自己填的 Win32 菜单、托盘、全局快捷键、声明文件类型后的 `openFiles`。没有 Shell 扩展宿主 | 做不到 | Keel：`src/shell_host/ctx_handlers.cpp`、`README.md`。nsh：<https://nsh.dev/modules/nsh-desktop.md>、<https://nsh.dev/docs/sandbox-and-capabilities.md> |
| 搜索 / 索引（MFT/USN） | `Keel.Index` 服务读 `$MFT` 与 USN；拼音与全文搜索在增强包和独立 `Keel.Content` 进程 | 无索引器。对比文档把「file indexing」和 OS API 算作应用自己写的 nshm。没有 MFT、USN 或 Windows 服务 API | 可包一层但丢失产品特性 | Keel：`src/index/index_mft.cpp`、`src/index/usn_stream.h`、`CMakeLists.txt`。nsh：<https://nsh.dev/docs/comparison.md>、<https://nsh.dev/docs/nshm.md>。公开契约没有索引 API：<https://nsh.dev/llms.txt> |
| 预览 | 独立 `Keel.Preview`：Markdown、代码、PDF、表格、Office、压缩包、图片/视频、文件夹；悬停与空格预览 | `Text` / `TextView`（Markdown、HTML）、`Image`、`Video`（本机媒体栈）、`WebView`、`Editor`、`DiffView`、`Canvas`。没有预览处理程序宿主，也没有独立预览进程 | 可包一层但丢失产品特性 | Keel：`src/preview_host/main.cpp`、`CMakeLists.txt`、`README.md`。nsh：<https://nsh.dev/llms.txt>、<https://nsh.dev/docs/windows.md> |
| 缩略图 | 图标与文件夹缩略图经预览协议和 UI 缓存，照片墙保持横竖比 | `Image` 按视图尺寸在主线程外解码。没有 Shell 缩略图提供程序或图标提取 | 可包一层但丢失产品特性 | Keel：`src/ui/thumbnail_cache.h`、`src/ui/view_layout.h`、`README.md`。nsh：<https://nsh.dev/docs/architecture.md>、<https://nsh.dev/llms.txt> |
| 拖放 | Shell 拖放，含首选/已执行效果和文件名格式，可跨应用拖出 | `onFileDrop` / `onPaste` 只读放下的那个文件路径；文件夹内容不授权；不授予写入；拖入未放下不授权。`windowDrag` 拖的是窗口，不是文件 | 可包一层但丢失产品特性 | Keel：`src/ui/drag_drop.cpp`。nsh：<https://nsh.dev/modules/standard-modules.md>、<https://nsh.dev/modules/nsh-desktop.md> |
| 压缩包 | 内置 ZIP 预览与解压；7z/RAR 走可选原生插件。1.0.63 的解压进度是产品行为 | `zlib` 是 deflate/gzip/brotli/zstd 字节流，解压产出上限 64 MiB。不是 ZIP/7z/RAR 目录，也不是解压到文件夹 | 做不到 | Keel：`README.md`、`docs/releases/1.0.63.md`、`CMakeLists.txt`（`archive_listing.cpp`、`zip_catalog.cpp`）。nsh：<https://nsh.dev/modules/standard-modules.md> |
| FTP | `keel:ftp:` / FTPS 会话：主机、端口、显式/隐式 TLS、被动模式、证书信任，并进入文件操作 | 无 FTP 客户端。`net.connect` 是授权后的原始 TCP；`fetch` 是 HTTP | 做不到 | Keel：`src/fs/ftp_path.h`、`src/ui/connect_server_dialog.h`、`README.md`。nsh：<https://nsh.dev/modules/standard-modules.md>、<https://nsh.dev/llms.txt> |
| 云 | OneDrive 等目录的在线/本地/固定状态，显式下载后才预览，浏览不整目录拉取 | 无云占位符或同步根 API | 做不到 | Keel：`src/ui/ui_view_model.h`、`README.md`。nsh 公开模块目录无此项：<https://nsh.dev/llms.txt> |
| AI / MCP | 内置助手先给方案再确认；`Keel.AI.exe` 用 stdio MCP 连接 `keel.exe` 的工具代理。与原生插件不是同一能力 | 签名 TSX 模块、`TextView`、Gallery 用 `process.spawn` 调用本机 Claude/Codex CLI。这是生成界面或拉起外部 CLI，不是文件管理器的 MCP 工具面 | 可包一层但丢失产品特性 | Keel：`src/ai_host/main.cpp`、`README.md`。nsh：<https://nsh.dev/docs>、<https://nsh.dev/modules/standard-modules.md>、<https://nsh.dev/llms.txt> |
| 设置 / 本地化 | 主题、行高、快捷键、菜单、工作区与标签的备份导入；文案唯一来源是 `tools/l10n/catalog.tsv`，繁体可由 OpenCC 生成 | `nsh/i18n` 的 `locales/`（YAML/JSON/TOML）、`t` / `setLocale`，格式化数据含简体和繁体中文。桌面内置菜单有简体、繁体和英文。没有 Keel 的设置项、分类备份或 catalog 管线 | 可包一层但丢失产品特性 | Keel：`README.md`、`AGENTS.md`、`tools/l10n/catalog.tsv`。nsh：<https://nsh.dev/docs/i18n.md>、<https://nsh.dev/modules/nsh-desktop.md> |
| 安装器与 Windows 服务 | 管理员安装包可注册并启动 `KeelIndex`，卸载时移除；另有 8.1 通道。更新校验安装包 | 当前用户、无需管理员的 Inno 安装器，不签名，不修改应用数据，不安装服务。平台下限是 Windows 10 1809 | 做不到 | Keel：`src/setup/setup_common.h`、`README.md`、`AGENTS.md`。nsh：<https://nsh.dev/docs/windows.md>、<https://nsh.dev/docs/installation.md> |
| Direct2D / DirectComposition UI | D3D11 + Direct2D + DirectWrite + DirectComposition 自绘列表、合成与 Mica；文件列表绘制保持 `/O2` | Windows 后端用 Direct2D / DirectWrite 绘制保留模式视图，窗口背景可映射到 Mica / Acrylic。公开的 Windows 绘制说明没有 DirectComposition，也没有 Keel 的列表合成器 | 可包一层但丢失产品特性 | Keel：`src/ui/ui_compositor.h`、`AGENTS.md`、`CMakeLists.txt`（设置页 `/Os`、列表保持 `/O2` 的注释）。nsh：<https://nsh.dev/docs/windows.md>、<https://nsh.dev/>、<https://raw.githubusercontent.com/longbridge/nsh/main/README.md> |

没有任何一组是「可直接做」。

## 重写会丢掉什么

若坚持用 nsh 做「Keel 的替代品」，下面这些现有产品不会跟着框架走，只能放弃或在 nsh 之外重写：

- 整套 C++20 界面：DirectComposition 合成、详细信息列、照片墙、框选、每目录视图记忆、工作区与窗口排列撤销。
- 多进程隔离：`Keel.Index` 服务、`Keel.Preview`、`Keel.Shell`、`Keel.Content`、`Keel.AI`、`keel_elevated`、`keel_hotkey_broker`。nsh 应用是一个引擎进程；TSX 与 Rust 在同一响应式图上，主线程仍要接收挂载批次。
- Shell 产品：系统右键菜单与动词、`IFileOperation`、回收站撤销、此电脑 / 库 / 手机存储等命名空间、默认文件管理器、Win+E、打开/保存对话框接管。
- 现有的 MFT 解析、USN 日志、拼音/全文索引和内容搜索增强包。对比文档允许用 nshm 自己做文件索引，那是新索引，不是把 `src/index` 接上。
- 预览与缩略图管线：PDF、Office、压缩包、Shell 预览处理程序、FFmpeg/增强包、文件夹缩略图和隔离进程崩溃边界。
- OLE 拖放（拖出、效果格式、文件夹树）。nsh 的放下授权是单文件只读。
- `keel:ftp:` / FTPS，以及 OneDrive 占位状态和按需下载。
- 同进程 C++20 原生插件 SDK。nsh 的插件是签名 TSX 沙箱或 Rust crate，权限模型相反：Keel 的 README 写明原生 DLL 与主程序同进程、同权限，不是沙箱。
- 需要管理员的安装、`KeelIndex` 服务生命周期，以及 Windows 8.1 构建。nsh 安装器明确不要管理员，Windows 下限是 10 1809。
- `catalog.tsv` → `gen_strings.py` 这条文案管线。三种语言可以用 `nsh/i18n` 重写，但不是把现有 catalog 接进去。

`AGENTS.md` 要求阻塞的文件系统、预览提供程序和 Shell 工作离开 UI 线程。nsh 把应用逻辑放在引擎线程、绘制放在 UI 线程，方向相近，但没有 Keel 这些隔离进程。把 Shell COM 或 MFT 读进 nsh 的引擎线程，会直接违反 Keel 现在的进程边界。

## 更窄的判断

证据支持的窄结论只有这一句：nsh 适合作为全新的、小得多的跨平台界面外壳（列表、分栏、多窗口、有限的本地文件读写、图片/视频/Markdown 显示）。它不适合作为 Keel 的重写底座。

用 nsh 做出的那个外壳不再是 Keel：没有资源管理器集成，没有全盘索引服务，没有现有预览宿主，没有 FTP 和云盘状态，也不能用现在的安装器接管 Windows。Rust nshm 可以调用 Win32，但这只是在 nsh 窗口旁边把 Keel 再写一遍，框架没有提供这些机制。

## 材料与缺口

本次打开并作为 nsh 依据的 URL：

- <https://nsh.dev/>
- <https://nsh.dev/docs>
- <https://nsh.dev/llms.txt>
- <https://nsh.dev/docs/goals.md>
- <https://nsh.dev/docs/windows.md>
- <https://nsh.dev/docs/architecture.md>
- <https://nsh.dev/docs/installation.md>
- <https://nsh.dev/docs/comparison.md>
- <https://nsh.dev/docs/nshm.md>
- <https://nsh.dev/docs/sandbox-and-capabilities.md>
- <https://nsh.dev/docs/i18n.md>
- <https://nsh.dev/modules/standard-modules.md>
- <https://nsh.dev/modules/nsh-desktop.md>
- <https://raw.githubusercontent.com/longbridge/nsh/main/README.md>（仓库 <https://github.com/longbridge/nsh>）

加载不完整的页面：

- <https://github.com/longbridge/nsh> 的 HTML 抓取没有带回 README 正文（只得到仓库标题和空的 star/fork 计数）。README 改由上面的 raw URL 读到。
- <https://github.com/search?q=repo%3Alongbridge%2Fnsh+onFileDrop&type=code> 只返回搜索页外壳，没有源码命中。因此 `onFileDrop`、`fs/promises` 导出表和配额以官方标准模块页为准，没有用源码行号复核。

元素页 `Dock`、`List`、`DataTable`、`Tree`、`TextView`、`Terminal`、`Video` 的行为描述来自已经打开的 <https://nsh.dev/llms.txt> 官方索引，没有再逐页打开每个元素长文。索引与后文打开的架构页、Windows 页一致的部分才写入上表。

Keel 侧没有把 `tools/l10n/catalog.tsv` 的设置分区整表抄进来。设置面的范围用 `README.md` 和 `AGENTS.md` 的文案规则概括。

## 补充：界面用 NSH、功能用 Rust

上表的「做不到」指公开契约没有这条机制。Rust 进程仍可自己实现协议和 Win32 调用。按这个分法，能做和不能做要拆开。

Rust 文档有系统打开/保存对话框、用默认程序打开、在资源管理器中显示，以及 `move_to_trash`（<https://nsh.dev/docs/rust.md>）。上文「没有回收站、没有通用打开/保存对话框」只覆盖 `nsh/desktop` 和标准模块，没有覆盖这一页。

能做：目录浏览与大目录枚举、虚拟列表上的排序筛选、多窗格和标签、复制移动删除重命名与进度、MFT/USN 索引服务、FTP/FTPS、压缩包、常见图片文本视频预览、设置托盘热键、拖入、上面的系统对话框和回收站、默认文件管理器与提权操作、AI/MCP 宿主。功能在 Rust，NSH 只显示。

不能做：Shell 的 `IContextMenu` 动词（Win32 菜单的条目由应用填写，不是 Shell 菜单宿主）、把文件拖出到其他程序（文档只有拖入）、把预览处理程序的子窗口嵌进 NSH 绘制区并一起裁剪（子窗口盖在 NSH 绘制之上）、现有 DirectComposition 合成、Windows 8.1、用 NSH 自带安装器注册管理员服务。
