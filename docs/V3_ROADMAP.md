# MiniObsidian v3.0 演进路线图（对标本地 Obsidian 主库）

> **基线提交**：`38238ac`（`feat(p2): harden CLI AI backend, graph cooling, app.json config, and note embeds`）
> **对标样本**：本机 Obsidian 主库 `D:\develop\可以可以`（449 篇 Markdown 笔记、1,115 张图片、132 篇含 YAML 属性、169 篇含代码块、75 张表格、67 处标题锚点、25 处 Callout、36 个 PDF、9 个 `.base`、1 个 `.canvas`、8 个 Templater 模板、24 个社区插件；默认 `Typewriter` 主题 + `Minimal Theme cards.css` 片段 + `realclaudian` v2.3.24）。

---

## 0. 总体演进路线

```mermaid
flowchart LR
    P1["Phase 1: P0 稳定性与主库兼容<br/>Templater 沙箱 / 实时监听 / 4项Bug清零"] --> P2["Phase 2: 真 Live Preview 与阅读渲染<br/>Qt WebEngine + CodeMirror 6 / KaTeX / Mermaid"]
    P2 --> P3["Phase 3: 工作区、文件管理与生态<br/>多栏分屏 / 拖拽回收站 / Properties / .base"]
    P3 --> P4["Phase 4: Claudian Agent 与高阶图谱<br/>stream-json / Tool-Use / Color Groups"]
```

---

## 1. 工具链与架构前提

### 1.1 本机环境现状与 WebEngine 迁移路径
- **当前环境**：本机已安装 **Visual Studio Community 2022**，但 `D:\Qt\6.8.2\` 目前仅安装了 `mingw_64`（配套 MinGW 13.1.0）。
- **Phase 1 构建方式**：无需更换工具链，直接在现有 MinGW 13.1.0 下完成；仅在需要引入 `QJSEngine` 时向 [CMakeLists.txt](../CMakeLists.txt) 和 [src/core/CMakeLists.txt](../src/core/CMakeLists.txt) 增量链接 `Qt6::Qml`。
- **Phase 2 迁移前提**：Qt 6.8 在 Windows 平台仅提供基于 MSVC 2022 的 `Qt WebEngine` 预编译二进制。进入 Phase 2 前需完成以下步骤：
  1. 通过 `D:\Qt\MaintenanceTool.exe` 勾选安装 `Qt 6.8.2 -> MSVC 2022 64-bit` 与 `Qt WebEngine` 组件；
  2. 在 [scripts/build.ps1](../scripts/build.ps1) 增加 `-Toolchain MSVC` 参数支持（定位 VS2022 `vcvars64.bat` 与 `msvc2022_64` 前缀并配合 `windeployqt6` 部署）；
  3. 在根 [CMakeLists.txt](../CMakeLists.txt) 与 [src/ui/CMakeLists.txt](../src/ui/CMakeLists.txt) 增加 `option(MINIOBSIDIAN_ENABLE_WEBENGINE "Enable Qt WebEngine editor/PDF" OFF)` 条件编译开关，保留现有 `NoteTab`（`NoteEditor` + `QTextBrowser`）Qt Widgets 实现作为无头 CTest 与 MinGW 兜底路径。

### 1.2 工程铁律（延续 v2.0）
1. **SQLite 连接严禁跨线程**：所有 `INoteRepository` 读写与检索严格留在主线程，后台线程池仅执行纯内存算法与静态快照分析。
2. **契约向后兼容**：`src/contracts/` 新增结构体字段全部带默认初值，新增接口方法均提供非纯虚默认实现（带 `Q_UNUSED` 保证 `-Wall -Wextra` 零警告）。
3. **四目录物理隔离**：`src/contracts/`、`src/data/`、`src/core/`、`src/ui/`、`src/app/` 职责边界不变，禁止跨层反向依赖。

---

## 2. Phase 1：P0 稳定性、主库模板兼容与实时监听（板块一）

**目标**：在不更换 MinGW 工具链的前提下，消除源码级性能与正确性隐患，实现本机主库模板、外部改动与日/常编辑流 100% 可用。

### 2.1 Templater 模板引擎与模板发现
- **模板目录发现**（`src/data/SqliteNoteRepository.cpp`）：
  - 在 `obsidianTemplateConfig()` 中新增读取 `.obsidian/plugins/templater-obsidian/data.json` 的 `templates_folder` 字段，`listTemplates()` 与 `readTemplate()` 统一纳入该目录。
- **契约增量扩展**（`src/contracts/VaultModels.h`、`src/contracts/IKnowledgeEngine.h`）：
  - 新增 `TemplateRenderResult { QString content; QString targetRelPath; }`；
  - 在 `IKnowledgeEngine` 新增非纯虚方法 `renderTemplateEx(templateContent, title, now)`（默认回退调用 `renderTemplate()`）。
- **`QJSEngine` 沙箱执行器**（`src/core/DefaultKnowledgeEngine.cpp`、`src/core/CMakeLists.txt`）：
  - 链接 `Qt6::Qml`，在局部受限的 `QJSEngine` 实例中注入 `tp.file.title`、`tp.date.now(fmt, offsetDays, baseDate)`（兼容 Moment 风格 `YYYY`/`DD` 映射及日期偏移）、`tp.file.move(targetPath)` 与输出缓冲 `tR`；
  - 同时兼容传统 `{{title}}` / `{{date}}` / `{{time}}` / `{{datetime}}` 变量替换；
  - 全面覆盖主库 8 个模板：既能执行 `04. 日记模版.md` 中的艾宾浩斯 `<%* ... tR += ... %>` 复习清单脚本，也能解析采集/归类/表达/观影/读书等 6 个模板中的 `<% await tp.file.move("/目标目录/" + tp.file.title) %>`，从正文剥离该指令行并将归档路径写入 `TemplateRenderResult.targetRelPath`。
- **落盘路径重定向**（`src/app/AppController.cpp`）：
  - `onCreateNoteRequested()` 调用 `renderTemplateEx()`，若返回合法的 `targetRelPath`，经 `sanitizeRelativeNotePath()` 校验后直接创建到对应归档目录。

### 2.2 实时文件监听与 CLI 自动同步
- **目录级文件监听**（`src/app/AppController.h/.cpp`）：
  - 新增 `VaultFileWatcher` 封装 `QFileSystemWatcher`，打开 Vault 时递归注册有效目录；
  - 显式过滤 `.git`、`.miniobsidian`、`.obsidian`、`.trash`、`node_modules` 与纯附件目录（如 `assets`），防止大库目录句柄膨胀；
  - 目录变更事件经过 250ms 防抖合并后调用 `syncVaultFromDisk(true)`；
  - 自身写盘操作（保存、新建、重命名、删除、AI 应用改动）设置短时自写抑制窗口，避免自触发循环刷新。
- **CLI 任务联动**：
  - 在 `LocalCliAiBackend::finished` 对应回调链中主动触发一次增量 `syncVaultFromDisk(true)`，确保 Claude Code / Codex 直接修改磁盘文件后，文件树、图谱和当前笔记无需切出窗口即可立即更新。
- **平滑更新策略**：
  - 当前打开的笔记若处于干净状态（未在 `m_dirtyNotes` 中），静默热更新并保留当前光标/滚动条位置；若存在未保存编辑，保留顶部冲突横幅提示“重载 / 忽略”。

### 2.3 四项源码级隐性 Bug 清零
| 序号 | 问题定位 | 根因分析 | 修复方案 |
| :--- | :--- | :--- | :--- |
| 1 | 分栏模式输入一次触发 3 次重渲染 | `NoteTab.cpp` 在 `textChanged` 同步调 `refreshPreview()`，150ms 后 `m_liveTimer` 再发一次，500ms 后 `flushPendingSaves()` 又调一次 `onLivePreviewRequested()` | 移除 `textChanged` 内的同步 `refreshPreview()`，统一走 `150ms` `m_liveTimer` 防抖；自动保存时若内容与 `m_liveSnapshot` 一致则不再重复渲染 |
| 2 | 静态附件索引缓存不失效 + 重复读盘 | `MarkdownRenderer.cpp` 中 `vaultFileIndex()` 和 `readObsidianAttachmentFolder()` 使用进程级 `static QHash`，重命名/替换图片后失效；每次渲染均同步调用 `QImageReader::size()` | 新增 `invalidateVaultRenderCache(vaultRoot)`，在文件增删改/粘贴图片/监听触发时清理；增加 `(absPath, mtimeMs) -> QSize` 图片尺寸缓存 |
| 3 | 预览勾选框行号偏移 | `toPreviewMarkdown()` 剥离 frontmatter 后，`NoteTab::refreshPreview()` 再拼回 frontmatter 时若空行数与原文不一致，导致 `task://line/%1` 改错行 | `toPreviewMarkdown()` 保留与原文一致的 frontmatter 行结构（或精准传递行偏移映射），移除拼接逻辑，保证行号 100% 对应原文档块号 |
| 4 | 切 Tab 丢光标且漏记导航历史 | `MainWindow::openNoteTab()` 复用已打开 Tab 时未调用 `recordHistory()`；且切换标签页触发 `noteSelected` 会再次执行 `openAndRenderNote() -> updateContent()` 重灌内容 | 复用已打开 Tab 时补录 `recordHistory(relPath)`；`NoteTab::updateContent()` 及切 Tab 路径仅在磁盘/外部内容确有变化时重载文本，保持光标与滚动位置 |

### 2.4 语法高亮器边界修复
- **YAML Frontmatter 与行内代码豁免**（`src/ui/MarkdownHighlighter.cpp`）：
  - 在 `highlightBlock()` 开头增加 YAML frontmatter 多行状态机（`blockState == 3`），避免 frontmatter 内的 `#` 注释、`key: value` 或链接被正文规则误高亮或隐藏；
  - 在加粗 `**`、斜体 `*`、双链 `[[...]]`、标签 `#tag` 匹配前先扫描 `` `...` `` 行内代码区间掩码，确保代码片段内的符号保持等宽代码样式而不被误解析。

### 2.5 Phase 1 验收标准
1. 使用主库全部 8 个模板（重点验证 `04. 日记模版.md` 与 `01. 采集笔记模版.md`）创建笔记，正文无残留 `<% %>` 源码，且归档类模板直接创建到目标子目录；
2. 外部编辑器或 Claudian CLI 修改笔记后，1 秒内自动完成索引同步与 UI 更新；
3. CTest 全部用例 100% 通过，`-Wall -Wextra` 零警告。

---

## 3. Phase 2：Qt WebEngine + CodeMirror 6 真 Live Preview 与阅读渲染（板块二）

**目标**：以离线打包的 `Qt WebEngine + CodeMirror 6` 替代“1pt 隐藏符号”的伪 Live Preview，把单篇笔记的编辑/阅读质感与语法覆盖率拉齐原生 Obsidian。

### 3.1 底层桥接与离线资源架构
- **新增组件**：`src/ui/WebNoteEditor.h/.cpp`（封装 `QWebEngineView`、`QWebChannel` 双向桥接对象与本地 URL Scheme 处理器），在 `NoteTab` 中以 `MINIOBSIDIAN_ENABLE_WEBENGINE` 条件接入。
- **零联网离线包**：CodeMirror 6、Markdown 解析扩展、Highlight.js、KaTeX（含字体）、Mermaid JS 打包至 `resources/editor.qrc`（`qrc://editor/...`），完全离线运行。
- **本地资源 Scheme**：注册自定义 `QWebEngineUrlSchemeHandler`（`vault://asset/...`），由 C++ 侧安全解析 Vault 内的相对图片/附件路径（兼容 `.obsidian/app.json` 的 `attachmentFolderPath`）并流式返回，避免 `file://` 跨域拦截与路径编码隐患。
- **兜底兼容**：保留现有 `NoteEditor` + `QTextBrowser` 路径用于无头测试及非 WebEngine 构建。

### 3.2 三态编辑与操作习惯无缝衔接
- **三态模式**（`Ctrl+E` 快速切换，工具栏保留切换按钮）：
  - **实时预览（Live Preview，默认）**：非当前光标行/选区实时渲染标题字号、加粗/斜体/高亮/删除线、可点击复选框、渲染后表格、图片、Callout 块、KaTeX 公式与 Mermaid 图表；光标进入该块或选中时自动展开源码；
  - **阅读模式（Reading View）**：纯只读排版视图，支持点击标题锚点跳转与任务勾选写回；
  - **源码模式（Source Mode）**：纯语法高亮源码视图。
- **完整快捷键与交互继承**：
  - 保留 `Ctrl+1..6` 标题级别、`Ctrl+Up/Down` 移段、`Ctrl+D` 删行、`Ctrl+B/I/K`、`Ctrl+Shift+H` 高亮、选中文字粘贴 URL 自动包成 `[text](url)`、粘贴剪贴板图片存入附件目录并插入 `![[Pasted image ...png]]`；
  - JS 侧输入 `[[` 或 `[[笔记#` 通过 `QWebChannel` 查询主进程实时列表，配合中文 IME `compositionstart/compositionend` 状态锁实现零打断补全；
  - `Ctrl+单击` 双链跳转与 300ms 悬停卡片：悬停浮窗复用同一套离线渲染器（支持公式、代码块与图片），不再只渲染简版 HTML。

### 3.3 主库高频 Markdown 语法补齐
- **代码块（169 篇）**：语言识别高亮、右上角语言标签与「复制代码」按钮（点击通过 `QWebChannel` 写入系统剪贴板并反馈状态）。
- **图片渲染与 Lightbox（1,115 张图）**：支持 `![[img.png|500]]` / `![[img.png|500x300]]` 尺寸语法；单击图片弹出轻量 Lightbox 遮罩层支持滚轮缩放与拖拽平移。
- **Callout 完整交互（25 篇）**：支持标准 Obsidian Callout 图标/色系，并对 `[!type]+` / `[!type]-` 支持点击标题栏折叠与展开。
- **表格（75 篇）与行内扩展**：GFM 管道表格完整边框与列对齐；补充 `_斜体_`、`[^1]` 脚注互跳、以及白名单安全 HTML 标签（`<details>`、`<summary>`、`<kbd>`、`<br>`、`<sup>`、`<sub>`、`<mark>`）。
- **KaTeX 公式与 Mermaid 图表**：离线渲染行内 `$...$`、块级 `$$...$$` 以及 ```` ```mermaid ```` 流程图/时序图/甘特图。

### 3.4 大纲折叠与 Outliner 习惯
- 支持 H1–H6 标题区块与多级缩进列表在左侧栏点击三角图标折叠/展开；
- 新增 `Ctrl+Shift+Up` / `Ctrl+Shift+Down` 整体上下移动当前列表项及其缩进子列表（对标 `obsidian-outliner`）。

### 3.5 原生主题变量与 CSS Snippets 接轨
- **打开库自动跟随**：读取 `.obsidian/appearance.json` 中的 `cssTheme`（如 `Typewriter`、`Blue Topaz`）和 `theme`（`moonstone` 浅色 / `obsidian` 深色）自动切换对应主题；
- **CSS 变量与片段注入**：将 Vault 下 `.obsidian/themes/<cssTheme>/theme.css` 与 `appearance.json` 中 `enabledCssSnippets` 指定的 `.obsidian/snippets/*.css`（如 `Minimal Theme cards.css`）经作用域隔离后注入 Web 编辑器视图；
- **复杂色值解析补全**：扩展 `ThemeManager::parseColorToken()` 支持嵌套 `hsl(var(--accent-h), var(--accent-s), var(--accent-l))` 与算术表达式，修复社区主题强调色解析回退问题；
- **外观调节**：支持 `Ctrl++` / `Ctrl+-` / `Ctrl+0` 调节正文缩放倍率并持久化。

### 3.6 Phase 2 验收标准
1. 在 `D:\develop\可以可以` 中抽检含代码块、表格、图片、Callout、公式、Mermaid 的真实笔记，断网环境下渲染完整无报错；
2. 中文输入法下输入双链、连续输入长文、切换三态模式无焦点丢失与卡顿；
3. 开启 `Minimal Theme cards.css` 后卡片式列表/视图能正确继承样式。

---

## 4. Phase 3：多栏工作区、文件树全功能、Properties、书签与 `.base` 只读视图（板块三）

**目标**：完善“日常主力桌面工作台”能力——支持多笔记对照、安全的目录组织、PDF/附件浏览、结构化 YAML 属性管理与 `.base` 嵌入表格。

### 4.1 多栏分屏工作区与标签页系统
- **可拆分中央工作区**（新增 `src/ui/WorkspaceArea.h/.cpp` 替换 [MainWindow.cpp](../src/ui/MainWindow.cpp) 的单一 `m_centerTabs`）：
  - 支持嵌套水平/垂直 `QSplitter`，每个叶节点是一个独立 `QTabWidget`（带当前活动分栏视觉指示）；
  - **Pin 固定标签页**：固定后展示紧凑标签与 Pin 图标，免疫 `Ctrl+W` 误关闭；
  - **完整 Tab 右键菜单**：向右分屏、向下分屏、固定/取消固定、关闭其他标签、关闭右侧标签、复制笔记路径 / 复制 `[[双链]]`、在系统资源管理器中定位；
  - **布局持久化**：将分屏树结构、各栏打开标签、Pin 状态与活动页按 Vault 持久化到 `<vault>/.miniobsidian/workspace.json`。

### 4.2 文件管理器全功能 + WebEngine 内置 PDF 预览
- **目录 CRUD 与全库双链联动**：
  - `INoteRepository` 新增 `renameFolder(oldFolder, newFolder)` 与 `moveToTrash(relPath)`；
  - 重命名文件夹时在单事务内批量迁移子笔记、重写全库受影响的双链（`[[旧目录/笔记]]` 等显式路径引用）并更新索引；
  - 删除文件与文件夹默认调用 `QFile::moveToTrash()` 移入系统回收站（而非直接永久删除）。
- **文件树拖拽移动**：启用内部 Drag & Drop，支持将笔记或文件夹拖入目标文件夹（或根目录），自动复用 `alwaysUpdateLinks` 更新全库引用。
- **文件树顶部工具栏增强**：增加排序菜单（文件名 A–Z/Z–A、修改时间新→旧/旧→新）、一键“在文件树中定位当前笔记”、文件名实时过滤框。
- **附件显示与内置 PDF 预览**：
  - 读取 `.obsidian/app.json` 的 `showUnsupportedFiles`，在文件树中展示 `.pdf`、图片及文档附件（区分图标）；
  - 点击 `.pdf` 在新标签页通过 `QWebEngineView` 内置 Chromium PDF 查看器直接预览（支持翻页、缩放、页内搜索）；点击图片打开看图页；其他二进制附件调用 `QDesktopServices::openUrl()` 交由系统程序打开。

### 4.3 可视化 YAML Properties + 书签互通 + 周期笔记
- **可视化 Properties 面板**（对标主库 132 篇含 YAML 笔记及 `.obsidian/types.json`）：
  - 在笔记正文上方提供可折叠属性区，根据 `.obsidian/types.json` 的字段类型定义（`text` / `multitext` / `date` / `number` / `checkbox` / `aliases` / `tags`）渲染对应交互控件；
  - 修改属性值后仅增量重写 YAML frontmatter，保留正文与非结构化字段顺序不变；
  - `SqliteNoteRepository` 升级到 **Schema v3**（`PRAGMA user_version = 3` 自动无感重建），新增 `note_properties(path, key, value)` 表，支持 `[属性:值]` 语法搜索。
- **书签面板（Bookmarks）**：
  - 左侧 Ribbon 新增书签图标与面板，直接读写 `<vault>/.obsidian/bookmarks.json`（兼容文件、分组与搜索书签格式），与本地 Obsidian 共享书签列表。
- **周期笔记与随机漫步**：
  - 左侧 Ribbon 日历按钮扩展下拉菜单，支持打开/创建「日 / 周 / 月 / 季 / 年」周期笔记（可配置目录与命名格式）；命令面板补充“打开随机笔记”。

### 4.4 全局搜索增强 & `.base` 只读表格视图
- **全局搜索（`Ctrl+Shift+F`）补齐**（`src/data/NoteSearch.cpp`、`src/ui/MainWindow.cpp`）：
  - 支持 `/正则表达式/`、`Aa` 区分大小写开关、排序切换（相关性 / 文件名 / 修改时间）、结果树一键全部展开/折叠；
  - 新增**全库查找与替换**：列出各文件命中行复选框预览，确认后单事务批量写入并保持受影响笔记索引同步。
- **`.base` 只读表格视图**（覆盖主库 9 个 `.base` 与日记模板嵌入）：
  - 新增 `BaseQueryEngine` 解析 `.base` YAML 定义中的全局/视图 `filters`（文件目录、标签、属性条件、日期匹配如今天创建的笔记）与显示列 `order`；
  - 基于 SQLite `notes` / `tags` / `note_properties` 执行查询，在独立标签页或 `![[xxx.base#视图名]]` 嵌入块中渲染为可点击跳转的只读数据表格（`.canvas` 白板留在后续 v3.1+ 版本规划）。

### 4.5 Phase 3 验收标准
1. 支持左右分屏对照两篇笔记，固定标签页在 `Ctrl+W` 与重启后保持存在；
2. 在文件树中拖拽移动带双链引用的笔记或文件夹，全库双链自动更新无断链；删除文件进入 Windows 回收站；
3. 打开主库中的 `.pdf` 文件可在标签页内直接浏览；打开当日日记时 `![[链接笔记.base#今天创建的笔记]]` 渲染出表格列表；修改 YAML Properties 后与本地 Obsidian 重启互读无损。

---

## 5. Phase 4：Claudian Agent 化与知识图谱高阶（板块四）

**目标**：让内置 Claudian 面板对齐本地 `realclaudian` 的透明执行体验与跨库检索能力，同时补齐知识图谱的自定义分组与流畅参数调优。

### 5.1 Claudian CLI 结构化流 & HTTP API 跨库 Agent
- **契约新增工具事件流**（`src/contracts/VaultModels.h`、`src/contracts/IAiBackend.h`）：
  - 新增 `AiToolEvent { QString callId; QString toolName; QString summary; QString detail; bool finished; bool ok; }`；
  - `IAiBackend` 新增非纯虚信号 `toolEventReceived(const miniobsidian::AiToolEvent& event)`。
- **CLI 模式 `stream-json` 过程可视化**（`src/app/LocalCliAiBackend.cpp`）：
  - 检测 Claude CLI 时启用 `--output-format stream-json --verbose`（Codex 兼容 `--json`；若 CLI 报参数不支持则自动回退纯文本模式）；
  - 逐行解析 JSON 事件，实时提取 Thinking、工具调用（`Read` / `Grep` / `Glob` / `Edit` / `Write` / `Bash`）并派发 `toolEventReceived`；
  - 对话气泡内以紧凑折叠卡片展示工具执行进度、参数摘要与输出，完成后附带本轮修改的文件快捷跳转 Chip（配合 Phase 1 文件监听自动更新磁盘）。
- **HTTP API 模式升级为跨库 Tool-Use Agent**（`src/app/HttpApiAiBackend.cpp`、`src/app/AppController.cpp`）：
  - 支持 OpenAI 兼容 `tools`（Function Calling）多轮代理循环（最大步数上限 6 轮防死循环）；
  - 向模型暴露 5 个受控本地工具：
    - 只读：`search_notes(query)`（直连 SQLite FTS5）、`read_note(relPath)`、`list_notes(folderPrefix)`、`get_backlinks(relPath)`；
    - 写入：`propose_file_action(type, targetRelPath, content, description)`（仍强制经过路径沙箱校验与 diff 确认卡片，除非开启自动应用）；
  - 与 CLI 模式共用同一套气泡工具过程条 UI。
- **会话按 Vault 隔离与管理增强**：
  - 将对话历史持久化路径从全局 `AppDataLocation/claudian_sessions.json` 迁移至 `<vault>/.miniobsidian/claudian_sessions.json`，切换知识库自动隔离上下文；
  - 历史菜单支持重命名、删除单条会话，并新增“将本段对话导出为笔记”。

### 5.2 知识图谱高阶升级
- **契约扩展**（`src/contracts/VaultModels.h`、`src/core/DefaultKnowledgeEngine.cpp`）：
  - 新增 `GraphColorGroup { QString query; QColor color; }`；
  - `GraphFilterOptions` 扩展 `showTags`、`colorGroups`、`textFadeThreshold`、`nodeSizeScale`、`linkThickness` 与力参数（`centerStrength`、`repelStrength`、`linkDistance`）；
  - `computeGraphLayoutEx()` 支持在 `showTags == true` 时生成 `tag:<name>` 虚拟聚类节点及连边，并按外部力参数调节斥力与理想边长。
- **图谱交互与外观对齐**（`src/ui/GraphView.cpp`）：
  - 齿轮折叠面板重新组织为「过滤 / 分组 / 显示 / 受力」四组控件，支持添加/删除 Color Groups（按 `#tag` / `path:` / 关键词着色）；
  - 兼容读写 `<vault>/.obsidian/graph.json` 中的 `colorGroups`、显示开关与力参数；
  - **彻底消除双次重建闪烁**：`updateOptionsFromOverlay()` 修改需要重算拓扑/布局的选项时，仅发 `graphOptionsChanged` 等待后台 `setGraphData()` 一次性更新场景；修改纯视觉选项（箭头、配色、节点大小、文字淡出阈值）时直接在主线程原地刷新样式，不触发异步重算也不重置当前缩放和平移视角。

### 5.3 Phase 4 验收标准
1. 使用 Claudian（无论 CLI 还是 HTTP API）询问“全库有哪些笔记提到了某概念”，可观察到工具调用过程条并基于真实跨库检索作答；
2. 切换两个不同 Vault，Claudian 历史会话互不串库；
3. 在图谱设置中添加 2 条 Color Groups、开启 Show Tags 并拖动斥力滑块，界面无双闪重置且重启后配置保留。

---

## 6. 契约与 Schema 演进总览

| 所属文件 / 组件 | 变更阶段 | 增量内容摘要 | 向后兼容性 |
| :--- | :--- | :--- | :--- |
| `src/contracts/VaultModels.h` | Phase 1 / 4 | 新增 `TemplateRenderResult`、`AiToolEvent`、`GraphColorGroup`；扩展 `GraphFilterOptions` | 全部带默认初值，不改既有字段 |
| `src/contracts/IKnowledgeEngine.h` | Phase 1 | 新增非纯虚 `renderTemplateEx()` | 默认回退调用 `renderTemplate()` |
| `src/contracts/INoteRepository.h` | Phase 3 | 新增非纯虚 `renameFolder()`、`moveToTrash()`、`getProperties()` / `searchByProperty()` | 提供默认空实现/报错返回 |
| `src/contracts/IAiBackend.h` | Phase 4 | 新增信号 `toolEventReceived(AiToolEvent)` | 纯新增信号，旧后端无需改动 |
| `SqliteNoteRepository` Schema | Phase 3 (`v2 -> v3`) | `PRAGMA user_version = 3`；新增 `note_properties(path, key, value)` 与索引 | 沿用自动 `DROP` 重建 + 磁盘全扫机制，零迁移成本 |
| 构建依赖 | Phase 1 / 2 | Phase 1 新增 `Qt6::Qml`；Phase 2 新增 MSVC + `Qt6::WebEngineWidgets`（条件编译） | 保留 MinGW / Widgets 兜底编译路径 |

---

## 7. 推荐推进检查点

建议每完成一个 Phase 都执行一轮独立回归再进入下一阶段：
1. **Milestone 1（Phase 1 完成）**：主库只读/测试副本上验证 8 个模板、实时文件监听、4 项源码 Bug 修复，打标签 `v2.2-p0`；
2. **Milestone 2（Phase 2 完成）**：配置好 Qt 6.8 MSVC + WebEngine，完成 `CodeMirror 6` 离线包联调与主库高覆盖语法验收，打标签 `v3.0-alpha`；
3. **Milestone 3（Phase 3 完成）**：完成多栏分屏、文件树拖拽/回收站、PDF 内置浏览、Properties、书签与 `.base` 表格，打标签 `v3.0-beta`；
4. **Milestone 4（Phase 4 完成）**：完成 Claudian Agent 化与图谱高阶交互，全库性能与真机稳定性走查归零，正式发布 `v3.0`。
