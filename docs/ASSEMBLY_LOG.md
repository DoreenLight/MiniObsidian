# MiniObsidian 集成组装清单 (Assembly Log)

| 版本 | 里程碑 | 合入分支 / PR | 一键编译 & 测试状态 | 组装说明 | 负责人 |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `v0.0-m0` | M0 骨架与契约冻结 | `main` 初始提交 | 通过 (3/3 CTest, FTS5 trigram 中文检索已验证) | 工程骨架、4 份冻结契约、`build.ps1`、FTS5 中文检索烟雾测试 | 肖子翎 |
| `v0.1` | M1 核心闭环 | `feat/data-m1 (48361ec)`, `feat/core-m1 (fbfed88)`, `feat/ui-m1 (bd73bdb)` | 通过 (3/3 CTest, 真实 4 模块 + 19 篇 sample_vault 联调通过) | 完成 M1 核心闭环总装、搜索 180ms 防抖、空词标签筛选转接及四模块端到端验证 | 肖子翎 |
| `v0.2` | M2 轻插件补齐 | `PR #2 feat/core-m2`, `PR #3 feat/data-m2`, `PR #4 feat/ui-m2` | 通过 (3/3 CTest, 改名双链同步与四模块联调通过) | 完成 M2 轻插件、明暗双主题、大纲、快捷键、图谱聚焦、Claudian 双后端与改名双链全库同步总装 | 肖子翎 |
| `v1.0` | M3 Claudian + 精修 | `PR #9 feat/core-m3`, `PR #10 feat/ui-m3`, `PR #11 feat/test-m3`, `PR #12 fix/ui-defects`, `PR #13 fix/app-templates-sync`, `PR #14 feat/app-icon`, `PR #15 test/verify-m3-defects` | 通过 (3/3 CTest, 4/4 缺陷复测归零, 独立绿色版裸环境验证通过) | 完成 Claudian 双后端与完整对话面板、标签重命名、专属图标、M3-01~M3-04 缺陷清零与 v1.0 正式封板发布 | 肖子翎 |
| `v2.0-m0` | M4-0 v2.0 契约冻结与分工 | `feat/v2-contracts` (`cb212d1`) | 通过 (3/3 CTest, `-Wall -Wextra` 零警告) | 冻结 v2.0 双链/图谱/全文检索增量契约（向后兼容），产出 `V2_ARCHITECTURE.md` 与 `V2_TASKS.md` 4 人任务包 | 肖子翎 |
| `v2.0` | v2.0 架构与性能全量集成 | `PR #22 feat/app-v2`, `PR #23 feat/core-v2`, `PR #24 feat/ui-v2`, `PR #25 feat/data-v2`, `PR #26 perf/core-graph-alloc` | 通过 (Schema v2 + Barnes-Hut 性能优化联调通过) | 完成 Schema v2 多词 BM25 检索、行号反链、未链接提及、双链补全悬停与 `QThreadPool` 异步图谱组装 | 肖子翎 |
| `v2.2` | v2.1–v2.2 主题、Live Preview 与主库对齐 | `PR #27`–`PR #31` (`feat/v2.2-obsidian-parity`, `596c4ea`) | 通过 (14 套主题 + Typewriter 渲染 + 工作区持久化联调通过) | 合入 `ThemeManager` 14 套主题、Typewriter 渲染、Claudian 连接测试与真实库索引加固 | 肖子翎 |
| `v3.0` | v3.0 Phase 1–4 引擎与架构总装 | `c67ecdb`, `d27eaea`, `30949ab`, `02c0266` | 通过 (WebEngine CM6 + `.base` + Claudian Tool-Use 联调通过) | 合入 Templater `QJSEngine` 沙箱、实时文件监听、Qt WebEngine + CodeMirror 6、Schema v3 `.base` 引擎与图谱分组配色 | 肖子翎 |
| `v3.1.0` | Phase A–G 全量功能交付 | `5e3e16b`–`fc62740` | 通过 (双分屏、日历轮播、Claudian Pro、图谱重置验证通过) | 合入递归分屏工作区、3 日日记轮播、Claudian Pro 会话面板、`.base` 实时刷新与状态栏同步 | 肖子翎 |
| `v3.1.1` | 全仓重构与精简 | `52089d1`, `1d82558`, `7608a54` | 通过 (MSVC / MinGW 编译零警告) | 统一 YAML Frontmatter 解析器、表格化主题配置、移除 CLI 后端仅保留 HTTP API 协议路径 | 肖子翎 |
| `v3.2.0` | P0–P2 视觉与微交互打磨 | `f8ce011`, `5c9e87d`, `ceea63d` | 通过 (无边框窗口与矢量图标引擎验证通过) | 合入无边框标题栏、命令面板、面包屑导航、HiDPI 矢量图标引擎与字数统计浮窗 | 肖子翎 |
| `v3.3.0` | P3 细节打磨与仓库精简 | `61993b9`, `a6ee96b`, `c2e0204` | 通过 (编译零警告) | 标题折叠、可读行宽切换、WebEngine 大纲同步、属性类型选择器；清理旧 `tests/` 目录及冗余依赖与 `StubAiBackend` | 肖子翎 |
| `v3.3.0-release` | 交付规范与打包加固 | `main` (`build.ps1`, `main.cpp`, `CMakeLists.txt`, `MainWindow`, `SqliteNoteRepository`) | 通过 (`MinGW` & `MSVC+WebEngine` Release 双包构建、PATH 剥离干净环境启动、`--self-check` 4/4 PASS) | 统一版本号 `3.3.0`、补齐 `install()`/CPack、`logs/miniobsidian.log` 日志落盘、关于弹窗、内置 `--self-check` SQLite 自检与分离目录 Release 打包 | 肖子翎 |
