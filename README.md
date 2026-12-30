# MiniObsidian

[![Qt](https://img.shields.io/badge/Qt-6.8-41CD52?logo=qt&logoColor=white)](https://www.qt.io/)
[![C++](https://img.shields.io/badge/C%2B%2B-17-00599C?logo=cplusplus&logoColor=white)](https://isocpp.org/)
[![SQLite](https://img.shields.io/badge/SQLite-FTS5_trigram-003B57?logo=sqlite&logoColor=white)](https://www.sqlite.org/fts5.html)
[![Release](https://img.shields.io/github/v/release/DoreenLight/MiniObsidian?color=7c3aed)](https://github.com/DoreenLight/MiniObsidian/releases)
[![License](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

单机版 Obsidian 风格知识库桌面系统（Qt 6.8 + C++17 + CMake + SQLite FTS5 + Qt WebEngine / CodeMirror 6），完整还原暖纸 Typewriter 工作台体验，并深度兼容本地 Obsidian 主库生态。

---

## 核心特性（v3.3.0）

- **Typewriter 暖纸工作台与双分屏**：无边框融合多标签页、固定标签页与水平/垂直递归分屏；右侧栏支持独立上下双分屏（右上可搜索树形大纲/反链/出链/标签，右下日历 ⇄ Claudian AI）。
- **CodeMirror 6 离线 Live Preview 引擎**：基于 Qt WebEngine 打包 CodeMirror 6 + KaTeX + Mermaid + Highlight.js，并保留 MinGW QWidget 纯原生兜底；文档顶部一体滚动呈现 **Inline Title**（直接重命名）、可视化 **笔记属性表单**（读写 `.obsidian/types.json` 与无损 YAML）及 **3 日日记轮播导航卡**。
- **日记与周期笔记系统**：`JournalCalendarWidget` 实时标出已有日记日期、周数与悬浮提示，点击任意日期按 Templater 沙箱（`QJSEngine`）+ 目标日期模板创建或打开日记，与正文 3 日轮播双向联动。
- **SQLite 属性索引与 `.base` 递归查询引擎**：支持 `[属性:值]`、`[属性:=精确]`、`[属性:>=数值或日期]`、`[属性:empty]`、`-[属性:排除]` 检索；支持多层 `and`/`or`/`not`、`formulas`、`duration`/`date`/`number`/`if`、`file.hasLink`、卡片/表格双视图、`columnSize`/`rowHeight`、列筛选、Markdown 一键复制，以及编辑保存后的标签页和内嵌视图实时刷新。
- **Claudian Pro AI 协作者**：可折叠 `SESSIONS` 时间分组侧栏与归档持久化、上下文占用环、审阅卡片/代我审批模式、AI 修改写入后快捷跳转 Chip；HTTP API 支持 `search_notes` / `list_properties` / `query_base` / `read_note` / `list_notes` / `get_backlinks` / `propose_file_action` 跨库 Agent Tool-Use；CLI 后端支持 `stream-json` 过程可视化。
- **知识图谱与 Obsidian 生态互通**：Barnes-Hut 四叉树力导向布局、Tag 聚类节点、`.obsidian/graph.json` 配色分组（`#标签` / `tag:#标签` / `path:"目录"`）与「重置默认」、`.obsidian/bookmarks.json` 互通（含 `.base` 视图收藏）及 `.obsidian/hotkeys.json` 快捷键映射。

---

## 模块架构

```mermaid
flowchart LR
    UI["界面层 src/ui/ (@JujUbeeeeR)"] <-->|"信号 / 槽"| APP["总装与 AI 后端 src/app/ (@DoreenLight)"]
    APP --> CORE["核心解析与图谱算法 src/core/ (@hqy-1)"]
    APP --> DATA["文件与 SQLite FTS5 src/data/ (@Jiao-Yixuan18)"]
    UI -.->|"仅依赖纯契约"| C["冻结契约层 src/contracts/"]
    CORE -.-> C
    DATA -.-> C
    APP -.-> C
```

---

## 小组分工

| 成员 | GitHub | 角色 | 负责目录 |
| :--- | :--- | :--- | :--- |
| 肖子翎 | `@DoreenLight` | 集成负责人 | 架构与 `src/contracts/` 冻结、`src/app/`（总装 + Claudian 双后端） |
| 王婷 | `@JujUbeeeeR` | 界面组 | `src/ui/`、`editor-web/`（多栏布局、WebEngine 渲染、图谱画布、月历、Claudian Pro） |
| 黄曲月 | `@hqy-1` | 核心组 | `src/core/`（双链/标签/属性检索解析、Templater 沙箱、图谱布局、AI 协议） |
| 焦怡煖 | `@Jiao-Yixuan18` | 数据 / 测试组 | `src/data/`、`tests/`（SQLite FTS5 + 属性索引、`.base` 引擎、单元测试与冒烟集） |

---

## 快速构建与运行（Windows 11 + Qt 6.8）

因 Qt 6.8 `moc.exe` 对 Windows 中文路径敏感，`scripts/build.ps1` 会自动建立纯英文 NTFS 目录联接；**如需启用 WebEngine 完整特性请使用 MSVC 2022 工具链，两种工具链请勿并发运行**。脚本默认使用 `Release` 构建，并按工具链与配置隔离构建目录（`build-msvc-release` / `build-mingw-release`）：

```powershell
# 1. 完整特性版（MSVC 2022 + Qt WebEngine + CodeMirror 6 + 部署 + --self-check 自检 + 打 Release ZIP 包）
powershell -ExecutionPolicy Bypass -File scripts/build.ps1 -Toolchain MSVC -BuildType Release -EnableWebEngine -Deploy -Test -Package

# 启动 MSVC 版桌面端
Start-Process .\build-msvc-release\src\app\MiniObsidian.exe

# 2. 轻量兜底版（MinGW 13.1.0 + QWidget 预览，编译 + 部署 + --self-check 自检 + 打 Release ZIP 包）
powershell -ExecutionPolicy Bypass -File scripts/build.ps1 -Toolchain MinGW -BuildType Release -Deploy -Test -Package

# 3. 单独执行 SQLite 驱动与建表/FTS5 四步自检（结果写入 logs/miniobsidian.log）
.\dist\MiniObsidian-v3.3.0-win64-webengine\MiniObsidian.exe --self-check
```

> **在 Qt Creator 中一键切换两个版本**：仓库根目录已提供 [CMakePresets.json](CMakePresets.json)，在 Qt Creator 的 **Projects** 页即可直接切换 **`轻量版 Lite (MinGW 64-bit · Release)`** 与 **`完整版 WebEngine (MSVC 2022 64-bit · Release)`** 两个预设，分别对应 `build-mingw-release/` 与 `build-msvc-release/`。
> 若修改了 `editor-web/src/` 前端代码，请先进入 `editor-web` 目录执行 `npm run build` 重新生成 `resources/editor/editor.bundle.js`。
> 最终交付压缩包（`MiniObsidian-v3.3.0-win64-lite.zip` 与 `MiniObsidian-v3.3.0-win64-webengine.zip`）及校验码生成在 `dist/` 目录（不纳入 Git 版本库）。

---

## 工程文档与规范

- 协作指南与提交流程：[CONTRIBUTING.md](CONTRIBUTING.md) · 许可证：[LICENSE](LICENSE)
- 团队与 AI 协作铁律：[AGENTS.md](AGENTS.md) · 目录负责人：[CODEOWNERS](.github/CODEOWNERS)
- 模块施工图：[数据/测试组 SPEC_DATA.md](docs/SPEC_DATA.md) · [核心组 SPEC_CORE.md](docs/SPEC_CORE.md) · [界面组 SPEC_UI.md](docs/SPEC_UI.md) · [v3.0 路线图](docs/V3_ROADMAP.md)
- 集成与质量台账：[组装清单 ASSEMBLY_LOG.md](docs/ASSEMBLY_LOG.md) · [联调缺陷表 DEFECTS.md](docs/DEFECTS.md) · [迭代记录 Sprints.md](docs/Sprints.md) · [交付验收表 DELIVERY_ACCEPTANCE.md](docs/DELIVERY_ACCEPTANCE.md)

---

## 里程碑路线

- ✅ **M0（骨架与契约冻结）**：工程结构、`src/contracts/`、跨机一键构建、FTS5 中文检索烟雾测试
- ✅ **M1（`v0.1` 核心闭环）**：Vault 读写 + 编辑预览 + `[[双链]]` 跳转新建 + 反向链接 + 图谱展示点击 + 全文检索
- ✅ **M2（`v0.2` 轻插件与体验打磨）**：祖先目录计数、改名自动更新全库双链、标签批量重命名、Note Refactor、大纲、悬停预览、明暗双主题与快捷键、Claudian 双后端与协议底层
- ✅ **M3 / `v3.0`（Phase A–G 全量交付）**：Typewriter 暖纸双分屏、WebEngine CodeMirror 6 + Inline Title/Properties/3日轮播 + 交互式月历、Claudian Pro + 跨库工具调用、SQLite 属性检索 + 递归 `.base` 实时刷新与导出、图谱分组与状态栏实时同步
