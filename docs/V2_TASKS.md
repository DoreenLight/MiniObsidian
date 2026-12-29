# MiniObsidian v2.0 团队分工任务包（M4-0 ~ M4-3）

> **执行说明**：请先阅读根目录 [AGENTS.md](../AGENTS.md) 与 [V2_ARCHITECTURE.md](V2_ARCHITECTURE.md)。
> `v2.0-m0` 已冻结 `src/contracts/` 全部新增契约（100% 向后兼容），全组直接基于 `origin/main`（`v2.0-m0`）拉出各自 `feat/*-v2` 分支并行开发。

---

## 1. 四人并行分工总览

| 成员 | GitHub | 分支名 | 唯一可写目录 | PR 标题规范 | 核心交付与验收红线 |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **肖子翎** | `@DoreenLight` | `feat/app-v2` | `src/app/`、`docs/`、`tests/test_smoke/` | `feat(app): v2.0 异步图谱调度、局部预览、悬停卡片、锚点跳行与总装` | 异步线程池图谱调度、保存不重置光标、锚点跳行、未链接提及转链、端到端烟雾测试 |
| **焦怡煖** | `@Jiao-Yixuan18` | `feat/data-v2` | `src/data/`、`tests/test_data/`、`tests/sample_vault/`、`docs/DEFECTS.md` | `feat(data): v2.0 Schema v2、多词 BM25 检索、行号反链与未链接提及` | `PRAGMA user_version = 2` 自动建表、多词/中文短词排序 `< 50ms`、500 篇大库基准测试 |
| **黄曲月** | `@hqy-1` | `feat/core-v2` | `src/core/`、`tests/test_core/` | `feat(core): v2.0 检索语法解析、Barnes-Hut 无界图谱布局与双链锚点/别名引擎` | `parseSearchQuery`、YAML `aliases`/标题/行号提取、500 节点 Barnes-Hut 布局 `< 150ms` |
| **王婷** | `@JujUbeeeeR` | `feat/ui-v2` | `src/ui/` | `feat(ui): v2.0 双链补全高亮悬停、交互式图谱与多命中搜索体验升级` | `[[` 补全+高亮+`Ctrl+F`、真实悬停卡片、图谱 LOD/物理拖拽/过滤浮层、多命中搜索与可见标签 Chip |

> **CMake 新增文件提示**：若在 `src/ui/`、`src/core/`、`src/data/` 下新建 `.h`/`.cpp` 文件，请同步加进该子目录自己的 `src/<module>/CMakeLists.txt`（不要改动根目录 `CMakeLists.txt` 或他人目录），并在 PR 说明中注明。

---

## 2. 各模块详细施工清单

### 2.1 焦怡煖（数据 / 测试组 — `feat/data-v2`）
1. **Schema v2 自动升级**（`src/data/SqliteNoteRepository.cpp`）：
   - `openVault()` 检查 `PRAGMA user_version`；若 `< 2`，在事务中清理旧表并建立 v2 表结构，设置 `PRAGMA user_version = 2`：
     - `links` 表增加 `anchor TEXT DEFAULT ''`、`line_no INTEGER DEFAULT -1`、`context TEXT DEFAULT ''`；
     - 新增 `note_aliases(path TEXT, alias TEXT, PRIMARY KEY(path, alias))` 与 `idx_aliases_name`；
     - 新增 `note_headings(path TEXT, line_no INTEGER, heading TEXT)` 与 `idx_headings_path`。
   - `upsertNoteIndex()` 同步写入 `note_aliases`、`note_headings` 和 `links` 的新字段；
   - `resolveLinkTarget()` 支持 `note_aliases` 解析（优先级：带路径精确 > 同目录同名 > 根目录同名 > 全库字典序 > 别名匹配）。
2. **多词 + 算子全文检索 `searchNotesAdvanced(const SearchQuerySpec& spec)`**：
   - 彻底修复 `v1.0` 将整段输入套进引号导致多词搜索失效的问题；
   - `includeTerms`：`>= 3` 字符走 FTS5 `trigram` 交集，`< 3` 字符走参数化 `LIKE` `AND` 过滤；
   - 支持 `excludeTerms`、`tagFilters`、`pathPrefix`、`titleFilter`、`caseSensitive`；
   - 排序使用 `bm25(notes_fts, 10.0, 1.0)` + 标题完全/前缀匹配显式加权；
   - 逐行提取命中上下文 `SearchMatchLine`（0-based `lineNumber`、`column`、`length`、`lineText`，每篇最多 20 条）及 `totalMatches`。
3. **未链接提及 & 标题查询**：
   - 实现 `findUnlinkedMentions(relPath, maxResults)`：用目标笔记标题与 YAML `aliases` 预筛候选，再逐行跳过代码块与 `[[...]]` 返回准确行号与偏移；
   - 实现 `getNoteHeadings(relPath)` 并完善 `getOutgoingLinks` / `getBacklinks` 返回 `anchor`、`lineNumber`、`contextSnippet`（保留 `backlinkCount = COUNT(DISTINCT source)`）。
4. **测试库与 500 篇大库压测**（`tests/sample_vault/` & `tests/test_data/test_data.cpp`）：
   - 补充 YAML `aliases`、`[[笔记#标题]]`、同一笔记多处引用、未链接提及样例；
   - 在 `test_data.cpp` 新增**动态生成 500 篇互联笔记的压测用例**，断言多词检索 `< 50ms`、中文 2 字词标题排第一、Schema v1→v2 自动升级无误。

---

### 2.2 黄曲月（核心组 — `feat/core-v2`）
1. **升级 `parseNote()`**（`src/core/DefaultKnowledgeEngine.cpp`）：
   - 解析 YAML `aliases`（支持 `[A, B]` 与多行 `- A`）写入 `ParsedNote.aliases`；
   - 忽略代码块提取正文各级标题写入 `ParsedNote.headings`（0-based `lineNumber` + `headingText`）；
   - **不再按 `target` 粗暴去重 `outgoingLinks`**：为每次出现的 `[[target#anchor|alias]]` 与 `[[#anchor]]` 填充 `anchor`、0-based `lineNumber` 与所在段落/行 `contextSnippet`（`<= 120` 字）。
2. **实现 `parseSearchQuery(rawQuery, extraTagFilter)`**：
   - 词法状态机拆解双引号短语 `"..."`、`-排除词`、`tag:`（兼容 `#` 前缀）、`path:`、`title:` 算子及普通 `AND` 词项，安全容错空引号和孤立符号。
3. **重写图谱算法 `computeGraphLayoutEx(notes, links, options)`**：
   - 先按 `options.searchFilter`、`showDangling`、`showOrphans` 过滤，再按 `centerRelPath` + `maxHops`（`1..3` 跳 BFS）裁出子图并对边去重；
   - **移除 `1000×700` 硬裁剪墙**：坐标空间以 `(0, 0)` 为中心，理想边长与初始半径按 `sqrt(N)` 自适应；局部图谱将 `centerRelPath` 锚定在 `(0, 0)`，按跳数分层放射排布；
   - **Barnes-Hut 四叉树近似斥力**：`N > 60` 时构建平面四叉树（`theta = 0.7`）将斥力复杂度从 $O(N^2)$ 降至 $O(N \log N)$，再做网格桶局部碰撞松弛，保证 **500 节点 `< 150ms`** 且结果确定性可复现。
4. **实现 `linkMentionInMarkdown()` 与 `toHoverPreviewMarkdown()`**：
   - `linkMentionInMarkdown()` 只改写目标行指定偏移，严格跳过代码块与已有 `[[...]]`；命中标题替换为 `[[targetTitle]]`，命中别名替换为 `[[targetTitle|matchedTerm]]`；
   - `toHoverPreviewMarkdown()` 剥离 frontmatter，安全截断前 `maxChars`（不把代码块围栏或 `[[...]]` 劈成两半），再经 `toPreviewMarkdown()` 渲染。
5. **单元测试**（`tests/test_core/test_core.cpp`）：
   - 覆盖 `parseSearchQuery` 全算子、YAML `aliases` & `headings` & 行号提取、`linkMentionInMarkdown` 安全边界、**500 节点 Barnes-Hut 布局 `< 150ms` 与无节点重合断言**、局部 `1/2/3` 跳居中布局断言。

---

### 2.3 王婷（界面组 — `feat/ui-v2`）
> 严格遵守 `AGENTS.md` 极简审美铁律（零“说明书式标签”），**严禁改动 `MainWindow.h` 中现有 v1.0 信号槽签名**，按 `docs/V2_ARCHITECTURE.md` 第 4 节追加新信号与槽函数。

1. **双链编辑、高亮、补全与页内搜索**（`src/ui/NoteTab.h/.cpp`，可新增 `MarkdownHighlighter.h/.cpp`、`FuzzyMatch.h`）：
   - **编辑态语法高亮**：高亮 `[[已存在]]`、`[[悬空]]`、`#标签`、Markdown 标题与行内代码；
   - **编辑态 `[[` 模糊补全浮层**：输入 `[[` 弹出候选列表（匹配标题/路径/别名），上下回车补全 `]]`；输入 `#` 发 `noteHeadingsRequested(target)` 补全小节标题；处理好中文 IME `inputMethodEvent` 防止打断拼音；
   - **编辑态 `Ctrl+单击` 跳转**：按住 `Ctrl` 悬停在 `[[...]]` 变手型，点击发 `wikilinkClickedWithAnchor`；
   - **修掉分栏预览双链回退**：编辑 `150ms` 防抖发 `livePreviewRequested`，收到 `setLivePreviewMarkdown` 后仅刷新预览区而不重载编辑器文本；
   - **真实悬停预览卡片**：悬停 300ms 发 `hoverPreviewRequested`，收到 `HoverPreviewData` 后用内嵌精简 `QTextBrowser` 渲染正文摘要与标签；
   - **页内查找条（`Ctrl+F`）+ 跳行高亮**：编辑器顶部极简查找条（上一处/下一处/计数/大小写/关闭），实现 `goToLine(lineNumber, highlightTerm)`。
2. **右侧关系面板**（`src/ui/MainWindow.cpp`）：
   - 反向链接改为**按源笔记分组、展示具体引用上下文**，点击直达对应 `lineNumber`；
   - 下方新增可折叠**未链接提及**列表，每条带极简「链接」小按钮，点击发 `linkUnlinkedMentionRequested`。
3. **图谱交互与性能**（`src/ui/GraphView.h/.cpp`）：
   - 视口更新模式改为 `MinimalViewportUpdate`；缩放 `< 0.55` 时按度数 LOD 淡出低权重节点标题；
   - 拖动节点启用 `16ms` 轻物理阻尼模拟（1 跳邻居弹性跟随，收敛后自动停表）；
   - 悬浮控制条支持「全局 / 局部（`1/2/3` 跳）」与可折叠设置小浮层（搜索过滤、孤立节点、悬空节点、方向箭头开关），统一发射 `graphOptionsChanged`。
4. **全文搜索 & `Ctrl+O` 升级**（`src/ui/MainWindow.cpp`）：
   - 搜索框下显示激活的 `#标签` 过滤 Chip（带 `×` 按钮一键清除，消除隐形锁定 Bug）；去掉重复的二次防抖（统一留一处 `150ms`）；
   - 搜索结果树按笔记折叠分组，展开显示每处命中完整行（取消 38 字硬截断），支持多词分别高亮，点击具体命中行发 `noteLineSelected`；
   - `Ctrl+O` 接入 `FuzzyMatch` 子序列打分（标题 > 别名 > 路径，最近访问优先），无完全匹配时底部提供「回车新建」。

---

### 2.4 肖子翎（集成负责人 — `feat/app-v2`）
1. **后台异步图谱调度**（`src/app/AppController.h/.cpp`）：
   - 用 `QThreadPool::globalInstance()->start(...)` + 递增 `m_graphGeneration` + `Qt::QueuedConnection` 跑 `computeGraphLayoutEx()`，保存单篇笔记只标记 `m_graphDirty = true`，仅当图谱 Tab 可见或过滤条件变化时异步重算。
2. **消除保存打断与接通双链新链路**：
   - `flushPendingSaves()` 成功后仅增量刷新反链、未链接提及与 `setLivePreviewMarkdown`，不再重调 `openAndRenderNote()` 打断输入；
   - 接通 `wikilinkClickedWithAnchor`（查询 `getNoteHeadings` 匹配标题并调 `openNoteAtLine`）、`hoverPreviewRequested`、`livePreviewRequested`、`linkUnlinkedMentionRequested`、`noteHeadingsRequested`；
   - `onSearchRequested()` 串联 `parseSearchQuery()` → `searchNotesAdvanced()`。
3. **联调集成测试与发布**（`tests/test_smoke/test_smoke.cpp`）：
   - 补充双链锚点跳转、未链接提及转双链、多词/短词搜索、异步图谱不阻塞测试；按 `core` → `data` → `ui` → `app` 顺序合入 `main` 并发布 `v2.0`。

---

## 3. 可直接发给队友 AI Agent 的任务包提示词

### 发给 焦怡煖（数据 / 测试组）的 Agent 任务包
```text
你是 MiniObsidian 项目的数据/测试组 Agent（负责人：焦怡煖，GitHub: Jiao-Yixuan18）。
请按以下步骤在本地仓库执行 v2.0 数据层开发：

1. 先同步最新 main（v2.0-m0 契约已冻结）并创建分支：
   git fetch origin && git checkout main && git pull --ff-only origin main
   git checkout -b feat/data-v2

2. 必读文档（严格按顺序阅读，严禁越界修改 src/contracts/、src/core/、src/ui/、src/app/）：
   - AGENTS.md
   - docs/V2_ARCHITECTURE.md
   - docs/V2_TASKS.md（2.1 节）
   - src/contracts/VaultModels.h & src/contracts/INoteRepository.h

3. 核心开发任务（仅写 src/data/、tests/test_data/、tests/sample_vault/）：
   - SqliteNoteRepository 升级到 PRAGMA user_version = 2（旧库自动重建），links 表补齐 anchor / line_no / context，新增 note_aliases 与 note_headings 表，resolveLinkTarget 支持 YAML aliases 解析；
   - 实现 searchNotesAdvanced(SearchQuerySpec)：多词 AND、-排除、"精确短语"、tag:/path:/title: 过滤，使用 bm25(notes_fts, 10.0, 1.0) + 标题加权排序（解决中文 1-2 字排序不准），提取每篇最多 20 条 SearchMatchLine（含 0-based lineNumber）；
   - 实现 findUnlinkedMentions() 与 getNoteHeadings()，完善 getOutgoingLinks/getBacklinks 返回行号与上下文；
   - 扩充 tests/sample_vault/ 边界样例，并在 tests/test_data/test_data.cpp 增加动态生成 500 篇互联笔记的性能基准测试（断言检索 < 50ms、v1->v2 升级、多词/短词/未链接提及全过）。

4. 本地验证与提交规范：
   - 运行 powershell -ExecutionPolicy Bypass -File scripts/build.ps1 -Test，必须 0 警告且 CTest 100% 通过；
   - 提交并向 DoreenLight/MiniObsidian main 提 PR，标题严格用：
     feat(data): v2.0 Schema v2、多词 BM25 检索、行号反链与未链接提及
   - PR 正文关联对应 Issue（Closes #<数据组Issue号>）。
```

---

### 发给 黄曲月（核心组）的 Agent 任务包
```text
你是 MiniObsidian 项目的核心组 Agent（负责人：黄曲月，GitHub: hqy-1）。
请按以下步骤在本地仓库执行 v2.0 核心层开发：

1. 先同步最新 main（v2.0-m0 契约已冻结）并创建分支：
   git fetch origin && git checkout main && git pull --ff-only origin main
   git checkout -b feat/core-v2

2. 必读文档（严格按顺序阅读，严禁越界修改 src/contracts/、src/data/、src/ui/、src/app/，严禁在 src/core/ 引入 QtSql/QtWidgets/文件IO）：
   - AGENTS.md
   - docs/V2_ARCHITECTURE.md
   - docs/V2_TASKS.md（2.2 节）
   - src/contracts/VaultModels.h & src/contracts/IKnowledgeEngine.h

3. 核心开发任务（仅写 src/core/、tests/test_core/）：
   - 升级 parseNote()：解析 YAML aliases、忽略代码块提取正文 headings (0-based lineNumber, text)、不再按 target 粗暴去重 outgoingLinks，记录每次 [[target#anchor|alias]] / [[#anchor]] 的精确 lineNumber 与 contextSnippet；
   - 实现 parseSearchQuery()：词法切分多词 AND、"精确短语"、-排除词、tag: / path: / title: 算子；
   - 实现 computeGraphLayoutEx()：过滤 searchFilter/showDangling/showOrphans 与 centerRelPath+maxHops (1..3跳) 子图；去掉 1000x700 硬裁剪墙，改为以 (0,0) 为中心的自适应尺度（局部模式中心锚定 (0,0)）；使用 Barnes-Hut 四叉树（theta=0.7）将斥力降为 O(N log N) 并做网格碰撞松弛，保证 500 节点计算 < 150ms 且确定性可复现；
   - 实现 linkMentionInMarkdown()（安全替换单行偏移，跳过代码块与已有双链）与 toHoverPreviewMarkdown()（去 frontmatter + 安全截断 + 双链预处理）；
   - 在 tests/test_core/test_core.cpp 补齐全部单测，包含 500 节点 Barnes-Hut 布局耗时 < 150ms 与无重合断言。

4. 本地验证与提交规范：
   - 运行 powershell -ExecutionPolicy Bypass -File scripts/build.ps1 -Test，必须 0 警告且 CTest 100% 通过；
   - 提交并向 DoreenLight/MiniObsidian main 提 PR，标题严格用：
     feat(core): v2.0 检索语法解析、Barnes-Hut 无界图谱布局与双链锚点/别名引擎
   - PR 正文关联对应 Issue（Closes #<核心组Issue号>）。
```

---

### 发给 王婷（界面组）的 Agent 任务包
```text
你是 MiniObsidian 项目的界面组 Agent（负责人：王婷，GitHub: JujUbeeeeR）。
请按以下步骤在本地仓库执行 v2.0 界面层开发：

1. 先同步最新 main（v2.0-m0 契约已冻结）并创建分支：
   git fetch origin && git checkout main && git pull --ff-only origin main
   git checkout -b feat/ui-v2

2. 必读文档（严格按顺序阅读，严禁越界修改 src/contracts/、src/core/、src/data/、src/app/，严禁修改 MainWindow.h 已有 v1.0 信号槽签名）：
   - AGENTS.md（务必遵守极简克制审美铁律，严禁“说明书式标签”）
   - docs/V2_ARCHITECTURE.md（重点看第 4 节 MainWindow.h 新增信号槽约定与第 5.3 节）
   - docs/V2_TASKS.md（2.3 节）
   - src/contracts/VaultModels.h & src/ui/MainWindow.h

3. 核心开发任务（仅写 src/ui/，如有新增 .h/.cpp 记得加入 src/ui/CMakeLists.txt）：
   - NoteTab / NoteEditor：新增 MarkdownHighlighter（高亮 [[已有]]/[[悬空]]/#tag/标题/代码）、[[ 和 [[笔记# 模糊补全浮层（兼容中文输入法）、Ctrl+单击跳转双链、150ms 防抖发 livePreviewRequested 修复分栏预览双链回退、真实 Markdown 悬停预览浮窗、Ctrl+F 页内查找条与 goToLine(line, term) 高亮闪烁；
   - 右侧关系面板：反链改为按源笔记展示引用上下文并支持点击跳行；下方增加可折叠“未链接提及”与一键「链接」按钮；
   - GraphView：改用 MinimalViewportUpdate、缩放 < 0.55 时按度数 LOD 淡出低度节点标签、16ms QTimer 轻物理阻尼拖拽联动、悬浮胶囊新增局部 1/2/3 跳与折叠过滤设置（搜索/孤立/悬空/箭头）并发射 graphOptionsChanged；
   - 搜索与 Ctrl+O：搜索框下显式展示可点 × 清除的 #标签 Chip（修复隐形过滤锁死 Bug）、去掉重复二次防抖、搜索结果按文件分组展示全部命中行上下文并支持点击跳行、Ctrl+O 升级模糊打分与无命中回车新建。

4. 本地验证与提交规范：
   - 运行 powershell -ExecutionPolicy Bypass -File scripts/build.ps1 -Test，必须 0 警告且 CTest 100% 通过；
   - 附上关键交互截图（双链补全与悬停卡片、局部图谱过滤、多命中搜索与标签 Chip），向 DoreenLight/MiniObsidian main 提 PR，标题严格用：
     feat(ui): v2.0 双链补全高亮悬停、交互式图谱与多命中搜索体验升级
   - PR 正文关联对应 Issue（Closes #<界面组Issue号>）。
```
