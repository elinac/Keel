# Keel Logo Design

日期：2026-12-12  
状态：已确认，并已替换 `assets/pulse-logo.*`、`assets/global-search-logo.png`、`src/app/pulse.ico`（经 `tools/generate_app_icons.py`）

## 目标

为 Keel（Windows 文件管理器）设计**全新**品牌应用图标，不沿用现有紫系「翻折文件夹」资产。

主战场：任务栏 / 开始菜单 / 安装包图标（小尺寸可读优先）。  
本轮不交付完整字标 lockup。

## Brief

| 项 | 决定 |
|---|---|
| 产品 | Keel |
| 气质 | 冷静 / 克制 / 现代 + 轻快 / 友好 / 好上手 |
| 策略 | 全新概念 + 新配色（相对旧 logo） |
| 构成 | 字母 K 的几何抽象 mark |
| 定稿造型 | **ComboSlim**（Soft 微调：竖干略短、V 口略大、笔画略瘦、圆角一体剪影） |
| 定稿配色 | **青绿渐变** `#3A9B96 → #1F5F6B`，标为白色 `#FFFFFF` |
| 备用色 | 黑单色、反白（托盘 / 深浅底） |

## 造型说明

- 一体（或视觉上一体）的圆角几何 K：左侧竖干 + 右侧 V/箭头臂。
- 圆角克制：友好，但不卡通。
- 先保证黑白剪影成立，再上色。
- 刻意避开：旧紫系翻折文件夹；过细装饰；仅靠气隙才能读成 K 的过度分体（如 Stub）。

参考演进路径（决策记录，非交付物）：

1. 字母 K 方向（相对抽象龙骨 / 双窗格）
2. 一体几何 B → 更抽象 Chevron A → Soft（参考图「一体厚重 K」启发）
3. Soft vs Stub：选 Soft（小尺寸与友好感）
4. Soft 微调：选 **ComboSlim**
5. 配色多版比选：选 **青绿渐变 A**

## 色彩

| 角色 | 值 |
|---|---|
| 图标底渐变起 | `#3A9B96` |
| 图标底渐变止 | `#1F5F6B` |
| 标（正稿） | `#FFFFFF` |
| 单色黑 | `#111111` on `#FFFFFF` |
| 反白 | `#FFFFFF` on `#111111`（或系统深色底） |

任务栏场景优先验证纯色青绿也能认；渐变为默认应用图标表现。

## 交付范围（实现阶段）

1. 主标 SVG：青绿渐变底 + 白 ComboSlim K（`viewBox="0 0 256 256"`）
2. 几何单色 SVG：黑 / 白（无字标底）
3. Windows 图标阶梯：至少 256 / 64 / 32 / 16，并打包 `.ico`
4. 可选：16px 专用简化版（若实测糊边）
5. 本轮不做：横版字标 lockup、完整品牌指南长文

候选文件（探索稿，实现时可提升为正式资产）：

- `design/logo-k-preview/final-candidate/keel-app-icon.svg`
- `design/logo-k-preview/final-candidate/keel-mark-black.svg`
- `design/logo-k-preview/final-candidate/keel-mark-white-on-dark.svg`
- `design/logo-k-preview/final-candidate/renders/locked.png`

## 替换范围（实现时）

实现计划应覆盖（按仓库现状核对）：

- `assets/pulse-logo.svg` / `assets/pulse-logo.png`
- `src/app/pulse.ico`（及安装包/资源引用）
- README 等对外露出的 logo 引用
- 旧探索目录 `design/logo-fold/` 保留作历史，不作为新产品标识

## 验收

- 64 / 32 / 16px 下仍可辨认为 K 或稳定剪影
- 黑单色、反白版本可用
- 与旧紫系翻折标明显区分
- 气质符合「冷静现代 + 轻快友好」，不显街头 rough、不显通用冷科技箭头

## 非目标

- 动画 logo
- 吉祥物 / 具象文件夹插画
- 本轮全面品牌系统（子品牌、图案、动效规范）
