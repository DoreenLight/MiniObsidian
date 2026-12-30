# MiniObsidian 迭代记录 (Sprints)

本文档按《Qt 大型项目 Agent 分组迭代法》记录从 Sprint 0 到 Sprint 6 的任务拆分、模块认领、真实 Agent 出错与人工修正案例，以及每轮复盘与再拆分决策。

---

## 团队角色与模块边界

| 成员 | GitHub | 角色 | 认领目录 | 组装交付物 |
| :--- | :--- | :--- | :--- | :--- |
| 肖子翎 | `@DoreenLight` | 集成负责人 / 架构师 | `CMakeLists.txt`、`src/contracts/`、`src/app/`、`scripts/`、`docs/` | 契约冻结、总装控制器、Claudian API 后端、构建打包脚本 |
| 王婷 | `@JujUbeeeeR` | 界面组 | `src/ui/`、`editor-web/` | 多栏布局、WebEngine CM6 编辑器、知识图谱画布、日历与主题 |
| 黄曲月 | `@hqy-1` | 核心组 | `src/core/` | 双链/标签/属性语法解析、Templater 沙箱、Barnes-Hut 图谱布局 |
| 焦怡煖 | `@Jiao-Yixuan18` | 数据 / 测试组 | `src/data/`、`docs/DEFECTS.md` | SQLite + FTS5 trigram 索引、`.base` 查询引擎、缺陷走查复测 |

---

## Sprint 0（M0）：骨架搭建与契约冻结（`13a296f`）

- **目标**：搭通四层静态库 CMake 工程、NTFS 中文路径联接规避、`src/contracts/` 头文件冻结与 SQLite FTS5 trigram 中文检索烟雾验证。
- **Agent 出错与人工修正**：
  - **问题**：初期未考虑仓库位于 Windows 中文路径（`软件实习`），Qt 6.8 `moc.exe` 在 `cmake_autogen` 阶段处理中文目录失败。
  - **人工修正**：在 [scripts/build.ps1](../scripts/build.ps1) 中通过纯英文 NTFS 目录联接（`%TEMP%\MiniObsidian_src`）透明映射工程根目录，并写入 [AGENTS.md](../AGENTS.md) 作为环境铁律。
- **复盘三问与再拆分**：骨架与编译链路通过；进入并行开发前冻结 `INoteRepository`、`IKnowledgeEngine`、`IAiBackend` 接口，避免各模块自行定义数据结构。

---

## Sprint 1（M1：`v0.1`、`d06b9a3`）：核心读写与图谱闭环

- **目标**：实现本地 `.md` 扫描、编辑预览、`[[双链]]` 跳转新建、反向链接、力导向图谱与中文全文搜索闭环。
- **Agent 出错与人工修正**：
  - **问题**：UI 侧输入搜索框每次击键直接同步查库，且输入空关键词只点选标签时无检索结果回传。
  - **人工修正**：在 `AppController` 中加入 180ms 搜索防抖，并由总装层显式转接空词标签筛选查询路径，完成四模块端到端联调。
- **复盘三问与再拆分**：核心闭环跑通；将轻插件（目录计数、改名双链重写、大纲、快捷键、主题）拆入下一轮 Sprint。

---

## Sprint 2（M2–M3：`v0.2` → `v1.0`、`eebcfd4` → `7b0c0f9`）：轻插件补齐与缺陷清零

- **目标**：补齐改名全库双链同步、标签批量重命名、Note Refactor 抽离笔记、明暗主题、Claudian 对话面板与缺陷清零。
- **Agent 出错与人工修正（可追溯真实提交）**：
  1. **M3-01 CRLF 换行下 Note Refactor 偏移错位（`b6441e0`）**：
     - **现象**：日记模板使用 CRLF 换行时，Agent 实现的文本选区字节/字符偏移未对齐 `\r\n`，提取 `## 回顾` 导致任务行 `- [ ] [[复习清单]]` 被错改且新笔记内容截断。
     - **修正**：人工核对磁盘原文对照后，统一文本行号与选区偏移计算并在落盘/解析前规范化换行边界，经焦怡煖在 CRLF/LF 双格式模板复测通过（见 [DEFECTS.md](DEFECTS.md)）。
  2. **M3-03 / M3-04 改名旧标签残留与动态模板菜单未刷新（`a46d7eb`、`0f4ef37`）**：
     - **现象**：文件树重命名笔记后新旧标签并存且引用页关系栏滞后；在已打开库新增 `_templates/*.md` 后菜单不显示。
     - **修正**：拆成界面组与集成组两个小任务分别修复标签页同步信号与 `setTemplates()` 接线，复测后合入 `v1.0`。
- **复盘三问与再拆分**：同一模块连续出现 UI/数据同步问题，下一轮把“契约冻结与增量开发文档（`V2_ARCHITECTURE.md`）”前置。

---

## Sprint 3（`v2.0` → `v2.2`、`cb212d1` → `596c4ea`）：架构升级与真库适配

- **目标**：Schema v2 多词 BM25、行号反链、未链接提及、`QThreadPool` 异步图谱布局、`ThemeManager` 14 套主题与 Typewriter 渲染。
- **Agent 出错与人工修正**：
  - **问题**：初版图谱力导向布局在主线程同步计算且每帧重复分配空间网格内存；同时初版社区主题解析遇到复杂变量表达式会回退失真。
  - **修正**：通过 `6f6cbcc` 复用 Barnes-Hut 四叉树与扁平空间网格，在 `AppController` 用 `QThreadPool m_graphPool` + `std::atomic<quint64>` 版本戳将图谱计算移出 UI 线程，主线程仅在计算前快照 SQLite 数据并通过 `Qt::QueuedConnection` + `QPointer` 安全回传；同时通过 `e3c141d`、`322554b` 修复真实大库索引、附件嵌入与主题混色。
- **复盘三问与再拆分**：将纯 QWidget 伪预览的局限剥离，在 `V3_ROADMAP.md` 中拆出 Phase 1（Templater/监听）→ Phase 2（WebEngine CM6）→ Phase 3–4（`.base`/Claudian Pro）分步演进。

---

## Sprint 4（`v3.0`–`v3.1.1`、`c67ecdb` → `7608a54`）：WebEngine CM6、`.base` 与 Claudian Pro

- **目标**：MSVC 2022 + Qt WebEngine 离线打包 CodeMirror 6 / KaTeX / Mermaid，完成递归 `.base` 引擎、日历 3 日轮播、Claudian Pro 工具调用与结构精简。
- **Agent 出错与人工修正（可追溯真实提交）**：
  1. **编辑器内嵌状态泄漏与语法边界错误（`c6c0144`、`694d57c`）**：
     - **现象**：`.base` 嵌入视图缓存失效不及时；日历导航 `calendar-nav` 代码围栏在预览中误显；`tags`/`aliases` 未映射 `.obsidian/types.json`。
     - **修正**：人工走查后补充 `invalidateOpenNoteEmbeds()` 精准失效逻辑，并在 `editor-web` 与 `MainWindow` 隐藏 `calendar-nav` 围栏与映射标准属性类型。
  2. **跨模块 Frontmatter 解析重复与多余 CLI 后端（`1d82558`、`7608a54`）**：
     - **现象**：多个模块各自维护了 YAML frontmatter 切片逻辑，且本地 CLI AI 后端在无外部 CLI 环境易报错。
     - **修正**：抽取统一 `contracts/Frontmatter.h/.cpp` 共享解析器，并裁剪仅保留协议稳定的 `HttpApiAiBackend`。
- **复盘三问与再拆分**：功能已完备，下一步专门安排视觉微交互打磨和工程交付清理，不与大功能开发混杂。

---

## Sprint 5（`v3.2.0`–`v3.3.0`、`f8ce011` → `c2e0204`）：视觉精修与仓库精简

- **目标**：无边框标题栏、命令面板、HiDPI 矢量图标、标题折叠、可读行宽Toggle，并清理历史大型测试与冗余依赖。
- **Agent 出错与人工修正**：
  - **问题**：`a6ee96b` 与 `c2e0204` 移除了旧 `tests/` 目录与孤立的 `StubAiBackend`、冗余 npm/CMake 链接，导致原依赖外部 `test_smoke` 的验证入口缺失。
  - **修正**：在 Sprint 6 将 SQLite 驱动与建表自检内建到 `MiniObsidian.exe --self-check`，无需维护几千行重型测试套件即可在任何机器一键验证运行期环境。

---

## Sprint 6（`v3.3.0` 交付加固，本轮完成）：工程化打包、日志与干净环境自检

- **目标**：逐项对照实训四份 PPT（分组迭代、CMake 目标清单、Qt 多线程、构建打包与部署），补齐工程交付短板。
- **Agent 出错与人工修正（本轮实测记录）**：
  1. **打包脚本默认 Debug 且混用构建目录**：
     - **问题**：原 `scripts/build.ps1` 默认 `-BuildType "Debug"`，MinGW 与 MSVC 产物未按 Debug/Release 分目录，`windeployqt` 未传 `--release`，且 MSVC 模式缺少 app-local VC++ CRT DLL 拷贝。
     - **修正**：改默认值为 `Release`，构建目录按 `build-<toolchain>-<debug|release>` 严格隔离，强制校验零 Qt Debug DLL 泄漏，新增 `-Package` 自动归档 `dist/` 与 SHA-256 校验值。
  2. **PowerShell 5.1 无 BOM UTF-8 脚本解析失败**：
     - **问题**：在 `scripts/build.ps1` 直接写入带中文的 here-string（无 BOM UTF-8）时，Windows PowerShell 5.1 按系统 ANSI (CP936) 解析导致字符串引号错位报错。
     - **修正**：将 `scripts/build.ps1` 保持纯 ASCII，生成 `使用说明.txt` 时用 `[Regex]::Unescape` 解码后以 UTF-8 BOM 落盘，彻底消除跨机编码差异。
  3. **MinGW `<cstdio>` 中 `std::stderr` 宏展开冲突**：
     - **问题**：`src/app/main.cpp` 日志处理器写成 `std::stderr`，在 MinGW GCC 13.1 下因 `stderr` 为宏定义而编译失败。
     - **修正**：改为标准 `stderr` 并重新编译，48/48 目标一次零警告通过。
  4. **版本号不一致与运行期排障缺失**：
     - **问题**：根 `CMakeLists.txt` 停留在 `0.1.0`，应用未设 `applicationVersion()`，无关于弹窗与运行日志文件，且缺少 `QSqlDatabase::drivers()` 显式检测。
     - **修正**：统一版本至 `3.3.0`，补全 `install()`/`CPack`、`logs/miniobsidian.log`（2MB 自动轮转）、设置菜单「关于 MiniObsidian…」、`SqliteNoteRepository` 显式驱动提示及 `--self-check` 四步自检；已在剥离 `PATH` 与 `QT_PLUGIN_PATH` 的干净环境中完成 MinGW 与 MSVC+WebEngine 双版本启动验收。
