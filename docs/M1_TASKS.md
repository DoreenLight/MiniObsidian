# M1 核心闭环任务分解（目标：12.29 17:00 合出 v0.1）

## 总目标
打通单机知识库最小闭环：
`选择本地 Vault -> 扫描入库 -> 文件树展示 -> 编辑/预览切换与保存 -> [[双链]] 点击跳转与自动新建 -> 右侧出链/入链面板 -> 全局图谱节点连线与点击跳转 -> FTS5 中英文全文搜索`。

---

## 焦怡煖（`feat/data-m1`）— `src/data/` & `tests/sample_vault/` & `tests/test_data/`
1. 在 `tests/sample_vault/` 扩充 15–20 篇相互关联的测试 Markdown 笔记（含多级子目录、双链、悬空双链、`#标签`、YAML frontmatter、`_templates/` 模板、中文与特殊符号）。
2. 完善 `SqliteNoteRepository`（禁止依赖 `core` 或 `ui`）：
   - SQLite Schema 建表：`notes`、`links`（含 `target_path` 可空表示悬空双链）、`tags`、`notes_fts USING fts5(..., tokenize='trigram')`。
   - `scanDiskChanges()`：递归扫描 `.md`（跳过 `.miniobsidian` 和 `_templates`），对比 `mtimeMs` 输出新增/修改/删除清单。
   - `upsertNoteIndex()` / `removeNoteIndex()` / `saveNote()` / `createNote()` / `renameNote()` / `deleteNote()`（全部写磁盘 + 事务更新 SQLite 4 张表）。
   - `resolveLinkTarget()`：支持 `[[标题]]` 匹配与 `[[目录/标题]]` 路径消歧。
   - `searchNotes()`：>=3 字符走 `FTS5 trigram`，1–2 字符自动降级 `LIKE` 匹配，生成命中摘要 `snippet`。
3. 补齐 `tests/test_data/` 单元测试并全过。

## 黄曲月（`feat/core-m1`）— `src/core/` & `tests/test_core/`
1. 完善 `DefaultKnowledgeEngine`（禁止依赖 `data` 或 `ui`）：
   - `parseNote()`：提取 YAML frontmatter、`[[目标|别名]]` 双链（忽略代码块内假链接）、`#标签`、前 150 字摘要 `summary`。
   - `toPreviewMarkdown()`：将 `[[目标|别名]]` 预处理为标准链接 `[别名](wikilink://目标)`（区分已存在/悬空标记），方便 `QTextBrowser::setMarkdown()` 渲染与点击。
   - `computeGraphLayout()`：构建图拓扑（全局 / 局部 N 跳子图），把 `resolved == false` 的双链生成 `isDangling = true` 的灰点与虚线边；用稳定的力导向或分层环形布局在 `canvasSize` 内输出无明显重叠的 `(x, y)` 坐标。
2. 补齐 `tests/test_core/` 单元测试并全过。

## 王婷（`feat/ui-m1`）— `src/ui/`
1. 严格遵守 `AGENTS.md` 中的 **UI 审美铁律**（零“说明书式标签”、克制深色 Obsidian 风格）。
2. 完善 `MainWindow` 与子组件：
   - 左侧功能条（Ribbon）+ 侧边栏切换：文件树（支持右键新建/删除/打开目录）、搜索面板（输入框 + 命中列表 + 摘要）、标签面板占位。
   - 中间 `QTabWidget` 多标签页：右上角单栏切换图标（`QPlainTextEdit` 编辑 ↔ `QTextBrowser` 预览）+ 分栏开关；`QTextBrowser` 拦截 `wikilink://` 发 `wikilinkClicked` 信号；顶部预留单行外部变更横幅（`文件已在外部更新` + `重载` / `忽略`）。
   - 右侧栏：当前笔记出链/反向链接列表（可点击跳转）+ 预留 Claudian AI 面板容器。
   - 图谱画布 Tab（`QGraphicsView` + `QGraphicsScene`）：滚轮缩放、画布平移、节点拖拽、常规节点 vs 悬空双链（半透明灰点 + 虚线边）、点击节点发 `noteSelected` 或 `wikilinkClicked`。
3. 交付 UI 截图并保证 `build.ps1` 编译通过。

## 肖子翎（`main` / 集成组装）— `src/app/`
1. 完善 `AppController`：串联 `Vault` 打开/增量同步、500ms 保存防抖、双链跳转与自动建新笔记、图谱刷新、搜索调度、外部变更横幅逻辑。
2. 准备并评审 M1 PR 合入，输出 `v0.1` 整合版本与组装清单。
