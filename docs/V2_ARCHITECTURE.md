# MiniObsidian v2.0 架构升级方案

> **版本基线**：基于 `v1.0`（`7b0c0f9`），面向 **500~800 篇 Markdown 笔记**的真实个人知识库场景，全面重构升级 **双链（Wikilinks & Backlinks）、知识图谱（Graph View）、全文检索（Global Search & Quick Switcher）** 三大核心引擎。

---

## 1. 升级背景与量化验收标准

`v1.0` 在 19 篇样例库上已跑通完整闭环，但在真实规模知识库下存在显著体验短板：
- **双链**：缺少编辑态 `[[` 补全与语法高亮、分栏预览编辑时退化、悬停卡片无真实正文、反链无上下文与“未链接提及”、`#anchor` 跳转与 YAML `aliases` 失效。
- **图谱**：每次保存笔记均在主线程同步运行 $O(N^2)$ 布局计算导致卡顿；`1000×700` 硬边界把外围节点挤到墙角；局部图谱不按中心重排且写死 1 跳；无节点文字 LOD 淡出与物理弹性联动；缺少搜索/孤立节点/箭头等筛选。
- **全文搜**：把整个查询字符串塞进 FTS5 `"..."` 导致多词搜索失效；中文 1~2 字退化 `LIKE` 后无标题加权排序；左侧标签筛选 `m_tagFilter` 隐形锁死无清除入口；前端 38 字硬截断且只展示首处命中、不支持点击跳行与页内 `Ctrl+F`。

### v2.0 量化验收红线（500 篇互联测试库基准）
| 能力域 | 关键指标 | v2.0 验收要求 |
| :--- | :--- | :--- |
| **保存与索引** | 编辑停顿保存单篇笔记主线程耗时 | **`< 15 ms`**（图谱计算彻底剥离出保存路径） |
| **知识图谱** | 500 节点 / ~1500 边布局计算耗时 | **`< 150 ms`**（`QThreadPool` 后台线程执行，UI 零阻塞） |
| **全文检索** | 500 篇库多词 AND / 中文 2 字词 / 算子检索 | **`< 50 ms`**（含标题加权排序与多处命中行提取） |
| **双链体验** | `[[` 补全弹窗响应 / 锚点跳转 / 未链接提及 | 补全 `< 20 ms`，点击反链或 `[[笔记#标题]]` 精准定位行号 |

---

## 2. 模块架构与三条工程铁律

```mermaid
flowchart LR
    UI["界面层 src/ui/ (王婷)<br/>[[补全 / 高亮 / Ctrl+单击 / Ctrl+F<br/>LOD图谱 / 物理拖拽 / 多命中搜索树"] <-->|"信号 / 槽"| APP["总装层 src/app/ (肖子翎)<br/>QThreadPool 异步图谱调度<br/>实时预览 / 悬停 / 锚点跳行"]
    APP -->|"主线程独占 SQLite"| DATA["数据层 src/data/ (焦怡煖)<br/>Schema v2 自动重建<br/>多词 BM25 / 行号反链 / 未链接提及"]
    APP -->|"纯逻辑 & 后台线程计算"| CORE["核心层 src/core/ (黄曲月)<br/>Query AST / 锚点&别名解析<br/>Barnes-Hut 图谱 / 提及转链"]
    UI -.-> C["v2.0 冻结契约 src/contracts/"]
    DATA -.-> C
    CORE -.-> C
    APP -.-> C
```

### 三条不可违背的工程铁律
1. **SQLite 连接严禁跨线程**：后台线程池只执行纯内存的 `IKnowledgeEngine::computeGraphLayoutEx()`，主线程先拷贝 `QVector<NoteMeta>` 和 `QVector<NoteLink>` 快照传入；所有 `INoteRepository` 调用严格留在主线程，杜绝 `database is locked` 与随机崩溃。
2. **索引库 Schema 自动无感升级**：`.miniobsidian/index.db` 只是缓存，在 `SqliteNoteRepository::openVault()` 中检查 `PRAGMA user_version`；若 `< 2`，事务内 `DROP` 旧表重建 v2 Schema 并写入 `PRAGMA user_version = 2`，随后的 `scanDiskChanges()` 自动全量重建索引。
3. **契约向后兼容 + 四目录物理隔离**：`src/contracts/` 所有新增结构体字段带显式默认初值，新增虚函数均提供非纯虚默认实现（带 `Q_UNUSED` 确保 GCC 13 `-Wall -Wextra` 零警告），保证 `v2.0-m0` 合入后四线并行编译零阻塞。

---

## 3. `src/contracts/` v2.0 冻结契约清单

### 3.1 `VaultModels.h` 新增与扩展结构
- **`NoteMeta`**：新增 `QStringList aliases = {}`。
- **`NoteLink`**：新增 `QString anchor = {}`、`int lineNumber = -1`（0-based）、`QString contextSnippet = {}`。
- **`ParsedNote`**：新增 `QStringList aliases = {}`、`QVector<QPair<int, QString>> headings = {}`（0-based 行号 + 标题文本）；`outgoingLinks` 不再按 `targetTitle` 粗暴去重，保留每次出现及行号上下文。
- **`SearchMatchLine`**：`lineNumber`（0-based）、`column`、`length`、`lineText`。
- **`SearchHit`**：保留兼容字段，新增 `int totalMatches = 0` 与 `QVector<SearchMatchLine> matches = {}`。
- **`SearchQuerySpec`**：`rawQuery`、`includeTerms`、`excludeTerms`、`tagFilters`、`pathPrefix`、`titleFilter`、`caseSensitive`。
- **`UnlinkedMention`**：`sourcePath`、`sourceTitle`、`lineNumber`、`matchStart`、`matchLength`、`matchedTerm`、`contextSnippet`。
- **`GraphFilterOptions`**：`centerRelPath`、`maxHops`（`1..3`）、`showDangling`、`showOrphans`、`searchFilter`。
- **`HoverPreviewData`**：`targetTitle`、`relPath`、`previewMarkdown`、`tags`、`exists`。
- **MetaType 注册**：`registerContractMetaTypes()` 注册全部跨线程 `QueuedConnection` 所需类型。

### 3.2 `IKnowledgeEngine.h` 新增方法
- `parseSearchQuery(rawQuery, extraTagFilter)`：将原始查询拆解为 `SearchQuerySpec`。
- `computeGraphLayoutEx(notes, links, options)`：支持过滤、局部中心多跳重排、无界自适应尺度与 Barnes-Hut $O(N \log N)$ 布局。
- `linkMentionInMarkdown(rawMarkdown, mention, targetTitle)`：安全将未链接提及改写为 `[[targetTitle]]` 或 `[[targetTitle|matchedTerm]]`。
- `toHoverPreviewMarkdown(rawMarkdown, resolveTarget, maxChars = 500)`：去 frontmatter 并安全截断后预处理双链，供悬停浮窗渲染。

### 3.3 `INoteRepository.h` 新增方法
- `searchNotesAdvanced(spec)`：多词 AND、排除、算子过滤、BM25 标题强加权与多处命中行提取。
- `findUnlinkedMentions(relPath, maxResults = 50)`：查找正文提及目标笔记标题或别名但尚未加 `[[ ]]` 的引用。
- `getNoteHeadings(relPath)`：返回 `(0-based lineNumber, headingText)` 列表，用于 `[[笔记#` 补全与锚点跳转。

---

## 4. `src/ui/MainWindow.h` v2.0 新增非破坏性信号/槽约定

> **红线**：`MainWindow.h` 中已有的 `v1.0` 11 个 `public slots` 与 11 个 `signals` 签名**严禁改动**；以下由界面组在 `feat/ui-v2` 中增量追加：

### 新增 Signals
```cpp
void noteLineSelected(const QString& relPath, int lineNumber, const QString& highlightTerm);
void wikilinkClickedWithAnchor(const QString& targetTitle, const QString& anchor);
void hoverPreviewRequested(const QString& targetTitle, const QString& fromRelPath);
void livePreviewRequested(const QString& relPath, const QString& rawContent);
void graphOptionsChanged(const miniobsidian::GraphFilterOptions& options);
void linkUnlinkedMentionRequested(const miniobsidian::UnlinkedMention& mention,
                                  const QString& targetTitle);
void noteHeadingsRequested(const QString& targetTitle);
```

### 新增 Public Slots
```cpp
void openNoteAtLine(const QString& relPath, int lineNumber, const QString& highlightTerm = {});
void setLivePreviewMarkdown(const QString& relPath, const QString& previewMarkdown);
void setHoverPreviewData(const miniobsidian::HoverPreviewData& data);
void setUnlinkedMentions(const QString& relPath,
                         const QVector<miniobsidian::UnlinkedMention>& mentions);
void setNoteHeadings(const QString& targetTitle, const QStringList& headings);
void setGraphLoading(bool loading);
```

---

## 5. 三大核心子系统技术方案

### 5.1 数据层：SQLite Schema v2 与检索算法（`src/data/`）
```sql
PRAGMA user_version = 2;

CREATE TABLE notes (
    id INTEGER PRIMARY KEY,
    path TEXT UNIQUE,
    title TEXT,
    mtime INTEGER,
    summary TEXT
);

CREATE TABLE links (
    source TEXT,
    target TEXT,
    target_path TEXT,
    alias TEXT,
    key_title TEXT,
    anchor TEXT DEFAULT '',
    line_no INTEGER DEFAULT -1,
    context TEXT DEFAULT ''
);

CREATE TABLE tags (
    path TEXT,
    tag TEXT,
    PRIMARY KEY(path, tag)
);

CREATE TABLE note_aliases (
    path TEXT,
    alias TEXT,
    PRIMARY KEY(path, alias)
);

CREATE TABLE note_headings (
    path TEXT,
    line_no INTEGER,
    heading TEXT
);

CREATE VIRTUAL TABLE notes_fts USING fts5(title, body, tokenize='trigram');
```
- **双链解析优先级**：`[[目录/笔记]]` 路径精确匹配 > 同目录同名 > 根目录同名 > 全库字典序 > `note_aliases` 别名匹配。
- **`searchNotesAdvanced()` 组合查询**：
  1. `includeTerms` 中 `>= 3` 字符（按 UCS-4 字符数）的词构造 FTS5 `MATCH` 交集（每个词独立转义双引号，用空格 `AND` 连接）；`< 3` 字符的短词与 `excludeTerms`、`pathPrefix`、`titleFilter`、`tagFilters` 通过参数化 `LIKE ... ESCAPE '!'` 与子查询条件联合过滤；
  2. 排序：`bm25(notes_fts, 10.0, 1.0)` 取负作为基础分，再叠加标题精确匹配（`+100.0`）、标题包含主词（`+20.0`）的 SQL 计算分；
  3. 对命中的每篇文档正文逐行扫描 `includeTerms`（跳过 frontmatter 视需求保留行号，保证 `lineNumber` 与 `NoteEditor` 0-based 块号一致），每篇最多收集 20 条 `SearchMatchLine`。
- **`findUnlinkedMentions()`**：先用 `title` 与 `aliases` 做候选预筛（排除自身），再逐行排除代码块围栏/行内代码及 `[[...]]` 区域，匹配非单词中间粘连的纯文本提及。

### 5.2 核心层：解析、查询语法与 Barnes-Hut 图谱布局（`src/core/`）
1. **`parseNote()`**：
   - 解析 YAML `aliases`（兼容 `[a, b]` 与多行 `- a`）；
   - 按 0-based 行号遍历正文（避开围栏/行内代码），收集 `headings`（`#` ~ `######`）；
   - 提取每条 `[[target#anchor|alias]]` 及 `[[#anchor]]`，记录精确 `lineNumber` 与约 120 字的 `contextSnippet`。
2. **`parseSearchQuery()`**：
   - 状态机扫描输入：识别双引号短语 `"..."`、前缀 `-` 排除词、`tag:`、`path:`、`title:` 算子，其余按空白拆为 `includeTerms`。
3. **`computeGraphLayoutEx()`**：
   - 先过滤：`searchFilter`（匹配标题/路径/标签）、`showDangling`、`showOrphans`、以及 `centerRelPath` + `maxHops`（`1..3` 跳 BFS）；对边按无向/有向主键去重；
   - **无界自适应画布**：去除 `1000×700` 硬裁剪墙，以 `(0, 0)` 为中心，理想边长 `idealLen` 与初始环半径随 `sqrt(N)` 自适应扩展；局部模式下中心节点固定在 `(0, 0)`，按跳数分层排布初始环；
   - **Barnes-Hut 四叉树力导向**：当 `N > 60` 时每轮构建平面四叉树（`theta = 0.7`）计算斥力，复杂度从 $O(N^2)$ 降至 $O(N \log N)$；随后做网格桶局部碰撞松弛，保证 500 节点耗时 `< 150ms` 且确定性可复现。

### 5.3 界面层 & 总装层协同（`src/ui/` + `src/app/`）
1. **双链编辑器升级**：
   - `MarkdownHighlighter`：`[[已存在]]` 亮紫、`[[悬空]]` 虚线下划线暗紫、`#标签`、标题、代码块着色；
   - `[[` 补全浮层：支持键盘上下回车补全；输入 `#` 时触发 `noteHeadingsRequested(target)` 动态加载目标笔记标题列表；IME 组合输入期间不抢焦点；
   - `Ctrl+悬停/单击` 编辑区双链直接发 `wikilinkClickedWithAnchor`；
   - 150ms 编辑防抖触发 `livePreviewRequested`，分栏/预览模式实时更新 `m_previewSource` 保持双链可点击；
   - 悬停 300ms 触发 `hoverPreviewRequested`，弹窗内嵌精简 `QTextBrowser` 渲染真实笔记前 500 字内容；
   - `Ctrl+F` 页内查找条 + `openNoteAtLine(relPath, line, term)` 跳行高亮闪烁。
2. **图谱交互升级**：
   - 视口刷新改为 `MinimalViewportUpdate`，缩放 `< 0.55` 时自动渐隐低度数节点标题；
   - 拖动节点启动 16ms `QTimer` 轻物理阻尼回弹（1 跳邻居弹性联动，能量衰减后自动停表）；
   - 悬浮控制条支持「全局 / 局部（1/2/3 跳）」、齿轮展开过滤面板（图谱内搜索、孤立开关、悬空开关、方向箭头开关），变更发 `graphOptionsChanged`。
3. **搜索与快速切换升级**：
   - 搜索框下展示激活标签 Chip（带 `×` 清除按钮，彻底消灭隐形 `m_tagFilter`）；
   - 搜索结果树按文件分组展示多处命中行，点击发 `noteLineSelected`；
   - `Ctrl+O` 升级为模糊子序列打分，支持无命中时回车新建。
4. **异步调度（`AppController`）**：
   - 使用 `QThreadPool::globalInstance()->start(...)` 跑 `computeGraphLayoutEx()`，通过递增 `m_graphGeneration` 丢弃过期结果，经 `QMetaObject::invokeMethod(this, ..., Qt::QueuedConnection)` 回主线程调用 `m_window->setGraphData()`。

---

## 6. 里程碑与 PR 合入顺序

1. **M4-0（`v2.0-m0`）**：肖子翎合入 `feat/v2-contracts`，冻结 `src/contracts/` 与架构/任务文档，开好 4 张 Issue。
2. **M4-1（四线并行）**：焦怡煖（`feat/data-v2`）、黄曲月（`feat/core-v2`）、王婷（`feat/ui-v2`）、肖子翎（`feat/app-v2`）各自在专属目录开发并本地跑通 `scripts/build.ps1 -Test`。
3. **M4-2（顺序总装）**：按 **`core` → `data` → `ui` → `app`** 顺序 Merge Commit 合入 `main`，全量 CTest（含 500 篇大库性能基准测试）100% 通过。
4. **M4-3（实机回归 & `v2.0` 发布）**：焦怡煖 500 篇模拟库 + 真实流走查填 `docs/DEFECTS.md` 至 0 未关闭缺陷 → 打包 `MiniObsidian-v2.0-win64.zip` 并发布 GitHub Release `v2.0`。
