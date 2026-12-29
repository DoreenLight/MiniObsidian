# SPEC_UI — 王婷（界面组）专属施工图

> **执行说明**：请先阅读根目录 `AGENTS.md` 与冻结契约 `src/contracts/VaultModels.h`、`src/ui/MainWindow.h`。
> 本文档为 `src/ui/` 的唯一施工规范（包含从组长本地 Obsidian 配置提炼的视觉风格、布局、交互细节与快捷键习惯）。

---

## 1. 硬性边界与接口铁律

- **唯一可写目录**：`src/ui/`（如果拆分子组件 `.h/.cpp`，记得同步更新 `src/ui/CMakeLists.txt`）。
- **绝对禁止**：
  1. 修改 `src/contracts/`、`src/data/`、`src/core/`、`src/app/`。
  2. **修改或删除 `src/ui/MainWindow.h` 中已经声明的 11 个 `public slots` 和 11 个 `signals` 的签名**（`AppController` 已全部对接完毕，新增按钮/组件只能在内部转发或新增不冲突信号）。
  3. 在 UI 层直接读写 `.md` 磁盘文件或直接操作 SQLite/网络请求——全部通过信号交给 `AppController`。
- **构建与自测命令**：
  ```powershell
  powershell -ExecutionPolicy Bypass -File scripts/build.ps1 -Test
  ```

---

## 2. UI 审美铁律（全界面必须严格遵守）

1. **严禁任何“说明书式标签”**：
   - 界面上**绝对不要出现**类似 `"快捷指令按钮"`、`"知识图谱展示区"`、`"双链管理面板"`、`"功能操作区"`、`"编辑器区域"` 的提示标题或文字。
   - 所有操作直接用**控件本身 + 图标/简短文字 + 悬停 Tooltip** 表达（例如胶囊直接写 `总结`，不要上面再加一行“快捷指令：”）。
2. **双主题风格（参考组长本地 Obsidian + Typewriter 习惯）**：
   - **默认深色主题（Obsidian Dark）**：
     - 主编辑背景 `#1e1e1e` / 侧栏与 Ribbon `#161616` / 卡片表面 `#242426` / 细分割线 `#2a2a2a`
     - 主文字 `#dcddde` / 次级灰 `#8e8e93` / 紫强调 `#7c3aed` / 链接高亮 `#a78bfa` / 悬空暗紫 `#7c6f9f` / 悬空灰点 `#6b7280`
   - **M2 亮色主题（Typewriter Light，按 `Ctrl+Shift+B` 或点 Ribbon 底部日/月图标切换）**：
     - 主编辑背景 `#f8f7f4` / 侧栏 `#f0eee9` / 卡片表面 `#ffffff` / 分割线 `#e2dfd8`
     - 主文字 `#2c2c2c` / 次级灰 `#6b7280` / 紫强调 `#6d28d9` / 链接高亮 `#7c3aed`

---

## 3. 四区界面布局与逐组件细则

### 3.1 最左侧窄导航条（Ribbon，固定宽 `44px`）
从上到下纯图标按钮（配合 `setToolTip`）：
1. **文件**（切换左栏到文件树）
2. **搜索**（切换左栏到全文搜索并聚焦输入框）
3. **标签**（M2，切换左栏到标签总览面板）
4. **图谱**（在中间 `QTabWidget` 打开或切换到「全局图谱」Tab）
5. **今日日记**（M2，发射 `createNoteRequested("YYYY-MM-DD.md", "_templates/日记模板.md")` 或打开今日笔记）
6. *(弹性空白 `addStretch()`)*
7. **Claudian AI**（M3，展开/切换右侧 Claudian 协作者面板）
8. **明暗切换**（M2，等同快捷键 `Ctrl+Shift+B`）

### 3.2 左侧栏（`220px ~ 300px` 可拖拽）
顶部仅一行 Vault 标题 + `打开` 按钮；下方 `QStackedWidget` 切换三个子视图：
1. **文件树视图（`M1` 核心 + `M2` 计数角标）**：
   - 顶部紧贴一排小图标按钮（无标题）：`+ 新建笔记`、`模板新建`（M2 下拉选模板）、`全部折叠`。
   - 按 `NoteMeta.folderPath` 构建真实多级目录树（不再平铺）：
     - **M2 文件夹笔记计数角标**：每个目录节点右侧用暗灰小字显示 `folderCounts[folderPath]`（例如 `网安数学   5`）。
   - 单击/双击笔记节点：发射 `noteSelected(relPath)`；若该笔记已在中心 Tab 打开，直接切换过去不重复开 Tab。
   - 右键菜单：`新建笔记`、`重命名`（M2）、`删除`（发射 `deleteNoteRequested`）。
2. **全文搜索视图（`M1`）**：
   - 顶部搜索输入框（输入停顿 `200ms` 自动发射 `searchRequested(query, tagFilter)`，回车立即触发），右侧可附带当前选中的 `#tag` 过滤小圆丸（点 `×` 清除）。
   - 下方列表展示 `SearchHit`：标题加粗 + 路径小字 + 摘要 `snippet`（关键词紫底高亮），点击发射 `noteSelected(hit.relPath)`。
3. **标签总览视图（`M2`）**：
   - 展示 `TagStat` 降序列表：`#标签名` + 右侧笔记数；点击切换搜索结果过滤；右键选 `重命名标签…` 弹出输入新名。

### 3.3 中间工作区（`QTabWidget` + 底部 `22px` 状态栏）
- **标签页复用与关闭**：
  - `openNoteTab(doc, previewMarkdown)` 优先查找是否已有 `relPath` 对应 Tab，有则刷新并切换，无则新建 Tab；Tab 标题显示 `doc.meta.title`。
  - **重要协议**：当用户关闭所有 Tab 导致当前没有任何笔记打开时，发射一次 `noteSelected("")`，通知 `AppController` 清空活跃笔记状态与右侧关系栏。
- **每个笔记 Tab 的内部结构（自上而下）**：
  1. **Tab 顶部极简栏（高 `32px`）**：
     - 左侧：相对路径面包屑（如 `算法 / 二分查找`）+ **被引用次数小圆丸**（M2，Strange New Worlds 风格：`doc.meta.backlinkCount > 0` 时才显示，点击滚动/高亮右侧反链面板）。
     - 右侧：3 个紧凑图标按钮（无文字标题，仅 Tooltip）：
       - **单栏切换**（铅笔 ↔ 书本图标）：在「纯编辑 `QPlainTextEdit`」和「纯预览 `QTextBrowser`」之间一键切换；
       - **分栏开关**：开启「左源码 + 右实时预览」双栏对照；
       - **更多 `···`**：`打开局部图谱`、`重命名`、`删除笔记`。
  2. **外部修改单行横幅（高 `30px`，默认隐藏）**：
     - 调用 `showExternalChangedBanner(relPath)` 时显示，调用 `hideExternalChangedBanner(relPath)` 时收起；
     - 内容克制极简：`文件已在外部更新` + `[重载]`（发射 `reloadExternalRequested(relPath)`）+ `[忽略]`（仅隐藏横幅）。
  3. **正文区（`QPlainTextEdit` + `QTextBrowser`）**：
     - **编辑模式**：内容变化或 `Ctrl+S` 时发射 `noteSaveRequested(relPath, text)`。
     - **预览模式**：调用 `m_preview->setMarkdown(previewMarkdown)`，`setOpenLinks(false)`。监听 `anchorClicked(QUrl)`：
       - `scheme == "wikilink"` 或 `"wikilink-dangling"` → URL 解码路径/标题后发射 `wikilinkClicked(target)`；
       - 通过 QSS / CSS 让常规链接显示 `#a78bfa`，`wikilink-dangling://` 链接显示偏暗虚色 `#7c6f9f`（提示尚未创建）。
     - **M2 悬浮预览（Hover Preview）**：在预览区通过 `anchorAt(pos)` 悬停在 `wikilink://` 上停顿 `350ms` 时，在鼠标旁弹出一个无边框深色圆角浮窗（约 `280×180px`），显示目标标题与前几行摘要（悬空则提示 `尚未创建，点击新建`），鼠标移开即关闭。
     - **M2 Note Refactor**：编辑器有选中文字时，右键菜单增加 `提取为新笔记…`，弹出输入标题（默认取首行），确认后发射 `refactorRequested(relPath, selStart, selLen, newTitle)`。
     - **M2 组长个人 Obsidian 顺手快捷键（全在编辑器/主窗口内部实现）**：
       - `url-into-selection`：编辑器选中文本时按 `Ctrl+V`，若剪贴板文本以 `http://` 或 `https://` 开头，自动替换为 `[选中文本](url)`；
       - `Ctrl+1` ~ `Ctrl+6`：将当前行设为 1~6 级 Markdown 标题（替换行首已有 `#`）；
       - `Ctrl+↑` / `Ctrl+↓`：当前行与上/下一行互换；
       - `Ctrl+D`：删除当前行；
       - `Ctrl+N`：触发新建笔记；
       - `Ctrl+[` / `Ctrl+]`：UI 内部维护打开历史栈，后退/前进切换笔记；
       - `Ctrl+O`：弹出极简快速切换弹窗（输入过滤已加载的 `NoteMeta`，回车跳转）。
- **窗口底部极简状态栏（`22px`，`M2`）**：
  - 仅右对齐显示紧凑纯数字统计：`386 字  ·  出链 4  ·  入链 2`（不加冗余说明）。

### 3.4 知识图谱 Tab（`QGraphicsView` + `QGraphicsScene` — `M1` 核心 + `M2` 局部联动）
- **画布渲染规则（对齐 `graph.json` 习惯）**：
  - 反走样 `QPainter::Antialiasing`；
  - 默认**不画箭头**（`showArrow=false`），线条清爽；
  - 常规节点半径：`qBound(7.0, 7.0 + node.degree * 1.8, 20.0)`；颜色按 `primaryTag` 哈希映射柔和低饱和色，无标签用 `#a78bfa`；当前打开的笔记外加一圈 `2px #c4b5fd` 亮描边；
  - **悬空节点（`node.isDangling == true`）**：固定半径 `6px`，颜色 `#6b7280`，透明度 `0.55`；悬空边（`edge.isDangling == true`）用 `Qt::DashLine` 虚线；
  - 节点下方用小号半透明字体绘制 `node.title`；
  - **悬停聚焦联动**：鼠标悬停在节点 A 上时，A 及其 1 跳邻居与相连边高亮，其余节点与边降到透明度 `0.2`；
  - **交互**：滚轮以鼠标为中心缩放（`0.2x ~ 3.0x`）；左键拖拽节点移动时相连边实时重绘；左键拖空白处平移；单击/双击常规节点发射 `noteSelected(node.relPath)`，点击悬空节点发射 `wikilinkClicked(node.title)`（自动新建并跳转！）。
- **画布左上角悬浮控件（严禁加“图谱控制区”标题）**：
  - 仅放 3 个半透明极简小胶囊：`全局 / 局部` 切换、`重置视图`、`悬空节点` 勾选开关。

### 3.5 右侧栏（`240px ~ 340px`）
顶部紧凑标签切换 3 个子面板（不用说明书标题）：
1. **关系面板（`M1`）**：上下两组列表——当前笔记的出链（`→ 目标`）与入链/反向链接（`← 来源`），点击直接发射 `noteSelected` 或 `wikilinkClicked`。
2. **大纲面板（`M2`）**：纯前端解析当前编辑器 `# / ## / ###` 标题树，点击直接将编辑器光标滚到对应行。
3. **Claudian AI 面板（`M3`）**：
   - 顶部 `32px` 极简条：左侧 `API / CLI` 模式下拉框 + 齿轮设置图标（弹出配置框填 API Base URL / Key / Model 或 CLI 路径模板）；右侧 `自动应用` 开关 + `↶` 撤销按钮。
   - 中间对话流：支持 `appendAiChunk` 流式追加，以及展示 `AiFileAction` 动作预览卡片（显示目标路径、类型徽标、`应用` / `放弃` 按钮；点 `应用` 发射 `aiActionApplyRequested`）。
   - 底部输入区：**绝不写“快捷指令按钮”五个字！**
     - 输入框正上方紧贴放 **4 颗暗底细描边圆角小胶囊**（`总结`、`推荐双链`、`梳理关联`、`生成索引`），点击直接触发或填入对应指令；
     - 输入框下方左端放紧凑上下文切换胶囊（`当前笔记 + 关联笔记` checkbox/toggle，对应 `includeLinkedNotes`），右端放发送图标按钮（发射 `aiSendRequested`）。

---

## 4. `MainWindow.h` 冻结信号槽完整映射表

| 类型 | 签名 | 触发/调用时机 |
| :--- | :--- | :--- |
| Slot | `setVaultPath(vaultRootPath)` | 更新左栏顶部知识库名 |
| Slot | `setNoteTree(notes, folderCounts)` | 重建多级目录树与文件夹笔记角标 |
| Slot | `openNoteTab(doc, previewMarkdown)` | 激活或新建 Tab，填充源码、预览与标题角标 |
| Slot | `setBacklinks(relPath, outgoing, incoming)` | 刷新右栏出链/反向链接与状态栏数字 |
| Slot | `setGraphData(graphData)` | 重绘 `QGraphicsScene` 节点与边 |
| Slot | `setSearchHits(hits)` | 刷新左栏搜索结果卡片 |
| Slot | `setTagStats(tags)` | 刷新左栏标签面板 |
| Slot | `showExternalChangedBanner(relPath)` | 在对应 Tab 顶部显示单行外部更新横幅 |
| Slot | `hideExternalChangedBanner(relPath)` | 收起横幅 |
| Slot | `appendAiChunk(delta)` | Claudian 回复区流式追加文本 |
| Slot | `setAiStatus(status)` | 更新 Claudian 状态提示 |
| Signal | `openVaultRequested(path)` | 点击打开知识库选择文件夹 |
| Signal | `noteSelected(relPath)` | 点击文件树/搜索/图谱/反链，或关闭最后一个 Tab 时传 `""` |
| Signal | `noteSaveRequested(relPath, content)` | 编辑器内容变更或 `Ctrl+S` |
| Signal | `createNoteRequested(relPath, templateRelPath)` | 新建笔记 / 模板新建 / 今日日记 |
| Signal | `deleteNoteRequested(relPath)` | 删除笔记确认后 |
| Signal | `wikilinkClicked(targetTitle)` | 点击预览区 `wikilink://` 或图谱悬空节点 |
| Signal | `searchRequested(query, tagFilter)` | 搜索输入防抖后或点标签过滤 |
| Signal | `refactorRequested(relPath, start, len, newTitle)` | 右键提取选中文本为新笔记 |
| Signal | `reloadExternalRequested(relPath)` | 横幅点击「重载」 |
| Signal | `aiSendRequested(prompt, includeLinked)` | Claudian 发送提问或点小胶囊 |
| Signal | `aiActionApplyRequested(action)` | 点击 AI 动作卡片「应用」 |
