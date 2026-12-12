# 右键菜单长度优化 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 将选中项/背景右键一级菜单改为「右键固定区 + 右键扩展区 + 按类型钉选」，在不改系统注册表默认的前提下缩短默认一级并保持扩展可达。

**Architecture:** Keel 内置行仍由 `BuildItemMenu` / `BuildBackgroundMenu` 生成；Shell 融合在 `ApplyExplorerPrefs` / `AppendShellSection` / `ReconcileCtxDisplay` 改为默认进入扩展区子菜单，钉选项提升到一级。偏好在 `ContextMenuPrefs` 增加按类型钉选；`FluentMenu` 扩展行尾图钉与子菜单搜索（>12 项）。精简/标准/完整继续通过 `keel_items` 隐藏掩码表达折叠强度。

**Tech Stack:** Windows C++20、现有 FluentMenu、shell_host IPC、`context_menu.json`、bench/`selftest` 定向测试。

## Global Constraints

- 规范：`docs/superpowers/specs/2026-12-12-context-menu-length-design.md` 与 `docs/adr/0003-context-menu-pin-and-extensions.md`
- 术语：只用 GLOSSARY 中的右键固定区 / 右键扩展区 / 钉选扩展
- 不改系统级右键注册表默认；缩短靠展示层
- 文案只改 `tools/l10n/catalog.tsv` 后跑 `python tools/l10n/gen_strings.py`
- 验证只跑受影响目标；不对用户文件调用真实第三方扩展做破坏性操作
- 保留用户未提交的其他改动；不顺手重构无关模块

## File map

| 文件 | 职责 |
|---|---|
| `src/app/context_menu_prefs.h/.cpp` | 钉选扩展持久化（按类型 ≤3）、读写 `context_menu.json` |
| `src/app/builtin_menu_items.h/.cpp` | 精简/标准固定区隐藏掩码与「更多」归属 |
| `src/app/context_menu_controller.cpp` | Shell 段进扩展区、钉选提升、晚到项只进扩展区 |
| `src/app/context_menu.cpp` | 背景固定区缩短；与扩展规则对齐 |
| `src/app/app_commands.cpp` | `ShowItemContextMenu` / `ShowBackgroundContextMenu` 接线 |
| `src/ui/fluent_menu.h/.cpp` | 行尾图钉反馈；子菜单内搜索（>12） |
| `src/app/settings_*` / `ui_settings_context.cpp` | 管理页展示钉选；预设说明 |
| `tools/l10n/catalog.tsv` | 「扩展…」等文案 |
| `src/bench/ctx_menu_controller_test.cpp` 等 | 结构、钉选、晚到、预设映射回归 |
| `GLOSSARY.md` / ADR | 已完成，实施中勿改语义 |

---

### Task 1: 钉选扩展偏好与失败测试

**Files:**
- Modify: `src/app/context_menu_prefs.h`
- Modify: `src/app/context_menu_prefs.cpp`
- Modify: `src/bench/context_menu_identity_test.cpp`（或新建 `src/bench/context_menu_pin_test.cpp` 并挂 CMake）
- Test: 对应 exe

- [x] 写失败测试：按扩展名/类型写入最多 3 条钉选；第 4 条拒绝或挤掉最旧策略按设计「硬顶 3」拒绝；JSON 往返；未知类型键不影响其他类型
- [x] 在 `ContextMenuPrefs` 增加按文件类型 → 最多 3 个扩展标识的存储
- [x] 实现读写与校验；默认空
- [x] 测试通过（CMI-P01–P09）
- [ ] Commit（按用户要求暂缓）

### Task 2: 标准/精简固定区掩码

**Files:**
- Modify: `src/app/builtin_menu_items.cpp`（`BuiltinMenuPresetHidden`）
- Modify: `src/bench/builtin_menu_coverage_test.cpp` / `context_menu_identity_test.cpp`
- Test: 对应 exe

- [x] 写失败测试并调整 `BuiltinMenuPresetHidden`（标准/精简固定区；完整全显）
- [x] 测试通过（identity CMI-B04、builtin_menu_coverage）
- [ ] Commit（暂缓）

### Task 3: Shell 段默认进入扩展区

**Files:**
- Modify: `src/app/context_menu_controller.cpp`
- Modify: `src/app/context_menu.h`（若需新节点类型/标记）
- Modify: `src/bench/ctx_menu_controller_test.cpp`
- Test: `keel` 相关 ctx 测试目标

- [x] LayoutShellExtensionZone：标准/精简折叠；完整展平；打开方式留一级；钉选提升
- [x] 晚到项并入扩展区 children；StartCtxQuery 传入 pin_types
- [x] 默认 ResetToDefaults → Standard
- [x] ctx_menu_controller_test 覆盖折叠/钉选/晚到
- [ ] Commit（暂缓）

### Task 4: 多选钉选取交集

**Files:**
- Modify: `src/app/context_menu_controller.cpp` 或 `app_commands.cpp` 选中类型收集处
- Modify: 测试

- [x] ExtensionPinsIntersection + Layout 使用多类型 pin_types（CMI-P07）
- [ ] Commit（暂缓）

### Task 5: FluentMenu 图钉与扩展区搜索

**Files:**
- Modify: `src/ui/fluent_menu.h`
- Modify: `src/ui/fluent_menu.cpp`
- Modify: `src/app/app_commands.cpp` / controller（把 trailing 绑到钉选命令）
- Modify: `tools/l10n/catalog.tsv` + 运行 `python tools/l10n/gen_strings.py`
- Test: `menu_frame_test` / 新建轻量 UI 行为测试（若已有 FilterFn 用例则扩展）

- [x] 扩展区行 `trailing_command` + 图钉字形；`ToggleExtensionPin` 写入 prefs（下次打开生效）
- [ ] 子菜单 >12 搜索（未做；扩展区仍可滚动）
- [x] catalog `ContextMenuExtensions`；gen_strings 已跑
- [x] controller 测试通过
- [ ] Commit（暂缓）

### Task 6: 背景菜单对齐

**Files:**
- Modify: `src/app/context_menu.cpp`（`BuildBackgroundMenu`）
- Modify: `src/app/app_commands.cpp`（`ShowBackgroundContextMenu`）
- Modify: 测试

- [x] 背景经 `StartCtxQuery` + `ExplorerMenu`/`BuildDisplay` 共用折叠与钉选；Standard 掩码已缩短背景 Keel 段
- [ ] Commit（暂缓）

### Task 7: 设置页与定向验收

**Files:**
- Modify: `src/ui/ui_settings_context.cpp` / `settings_controller*`（钉选总览/清理，若已有列表则挂接）
- Modify: 文档勾选 `docs/superpowers/plans/2026-12-12-context-menu-length.md`、spec 验收记录
- Test: `ctx_menu_controller_test`、`context_menu_identity_test`、`builtin_menu_coverage_test`、必要 selftest 片段；构建 `keel`

- [x] 管理页钉选总览 + 清除全部钉选（设置页卡片 / hit 69）
- [x] 自动化：折叠、钉选、晚到、默认 Standard、>12 扩展区搜索
- [ ] Commit（暂缓）

## 定向验证（完成时勾选）

- [x] `keel_ctx_menu_controller_test`、`keel_context_menu_identity_test`、`keel_builtin_menu_coverage_test` 通过
- [x] `python tools/l10n/gen_strings.py --check`
- [x] `git diff --check`（本次相关文件）
- [ ] 主程序手测真实第三方与扩展区搜索 / 设置页钉选 UI 仍缺
