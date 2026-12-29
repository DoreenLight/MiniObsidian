# SPEC_CORE — 黄曲月（核心组）专属施工图

> **执行说明**：请先阅读根目录 `AGENTS.md` 与冻结契约 `src/contracts/VaultModels.h`、`src/contracts/IKnowledgeEngine.h`。
> 本文档为 `src/core/` 与 `tests/test_core/` 的唯一施工规范。

---

## 1. 硬性边界与构建命令

- **唯一可写目录**：`src/core/`、`tests/test_core/`
- **绝对禁止**：修改 `src/contracts/`、`src/data/`、`src/ui/`、`src/app/`。**`DefaultKnowledgeEngine` 严禁依赖 `QtSql`、`QtWidgets`、`QtNetwork` 或直接读写磁盘文件**。
- **编译器提醒**：请务必使用团队构建脚本，它会自动锁定 Qt 6.8.3 配套 MinGW 13.1.0，不会误抓你本机的旧版 MinGW 8.1.0：
  ```powershell
  powershell -ExecutionPolicy Bypass -File scripts/build.ps1 -Test
  ```

---

## 2. 分阶段功能施工细则

### 【M1 必做 — 今日 17:00 合入 `v0.1`】

#### 2.1 代码屏蔽辅助函数（解析前必做）
在提取 `[[双链]]` 与 `#标签` 之前，先构造一份“去代码块掩码文本” `maskedText`（**与原文本逐字符等长，把被屏蔽区域替换为空格**）：
1. 围栏代码块：```` ```[\s\S]*?``` ````（以及波浪线 `~~~[\s\S]*?~~~`）全部替换为等长空格；
2. 行内代码：`` `[^`\r\n]+` `` 替换为等长空格。
这样既保留了字符位置不变，又彻底避免代码块里的示例 `[[假链接]]` 和 `#include` / `#注释` 被误提取。

#### 2.2 `parseNote(relPath, rawMarkdown)` 精确规则
1. **标题**：`QFileInfo(relPath).completeBaseName()`。
2. **YAML Frontmatter**：
   - 若文本以 `---\r?\n` 开头，匹配到下一个 `\r?\n---(?:\r?\n|$)`：
   - 解析 `key: value` 写入 `ParsedNote.frontmatter`；
   - 解析 `tags:`：同时兼容单行 `tags: [算法, 图谱]`、`tags: 算法, 图谱` 以及多行 YAML `- 算法` 列表格式（去掉前导 `#` 与引号）。
3. **双链提取 (`outgoingLinks`)**：
   - 对去掉 Frontmatter 后的 `maskedText` 使用正则：
     `\[\[([^\]|#\r\n]+)(?:#([^\]|\r\n]*))?(?:\|([^\]\r\n]+))?\]\]`
   - 捕获组 1（trim 后）为 `targetTitle`；捕获组 3（若有，trim 后）为 `alias`；`sourcePath = relPath`；`resolved = false`（由数据层入库时解析）。
   - 按 `(targetTitle, alias)` 去重保留顺序。
4. **标签提取 (`tags`)**：
   - 使用正则 `(?:^|[\s，。；：(（\[])#([A-Za-z0-9_\-\/\p{Han}]+)`（**天然排除了行首 `# 标题`（因为 `#` 后有空格）、URL 中的 `#anchor`、以及路径字符**）。
   - 额外排除纯 3/6 位十六进制颜色值（如 `#fff`、`#1e1e1e`、`#7c3aed`）。
   - 合并 YAML 中的标签与正文标签，去重保持顺序。
5. **摘要 (`summary`)**：
   - 去掉 Frontmatter，去除 Markdown 标题符号 `#`、粗体/斜体 `*`/`_`、代码块标记及 `[[...]]` 外框（保留显示词），压缩连续空白为单空格，截取前 **150 个字符**。

#### 2.3 `toPreviewMarkdown(rawMarkdown, resolveTarget)` 精确规则
用于喂给 Qt `QTextBrowser::setMarkdown()` 并支持双链可点击：
1. 若存在 YAML Frontmatter，可将其转为简短标签行（如 `` `标签` ``）或剥离（避免渲染出横线乱码）。
2. **仅对非代码块区域**替换 `[[target(#heading)?(|alias)?]]`：
   - 显示文字 `displayText` = `alias`（非空时）或 `target`；
   - 若 `displayText` 包含 `[` `]` 则先转义；
   - 目标编码：`QString::fromUtf8(QUrl::toPercentEncoding(target))`；
   - 调 `resolveTarget(target)` 判断是否存在：
     - **非空（已存在）** → 输出 `[displayText](wikilink://<encoded>)`
     - **为空（悬空双链）** → 输出 `[displayText](wikilink-dangling://<encoded>)`
3. 围栏代码块与行内代码中的 `[[...]]` 保持原样不替换。

#### 2.4 `computeGraphLayout(notes, links, centerRelPath, maxHops, canvasSize)` 精确规则
参数与手感对齐用户本地 Obsidian `graph.json`（不隐藏悬空节点、保留孤立节点、节点间距舒展）：

1. **子图过滤**：
   - 若 `centerRelPath` 为空 → **全局图谱**，纳入全部 `notes` 与 `links`。
   - 若 `centerRelPath` 非空 → **局部图谱**：从 `centerRelPath` 出发在无向邻接表上做 **BFS**（`hops = maxHops > 0 ? maxHops : 1`），仅保留距离 `<= hops` 的节点和两端都在子集内的边（含从子集节点指出的悬空双链）。
2. **节点建表（含悬空灰点）**：
   - 为每个入围 `NoteMeta` 生成常规 `GraphNode`：`id = meta.relPath`, `title = meta.title`, `relPath = meta.relPath`, `isDangling = false`, `primaryTag = meta.tags.isEmpty() ? "" : meta.tags.first()`。
   - 遍历有效 `links`：
     - 若 `link.resolved && !link.targetPath.isEmpty()`：连接 `sourcePath` ↔ `targetPath`，`edge.isDangling = false`。
     - 若 `!link.resolved`（或 `targetPath` 为空）：生成或复用悬空节点 `id = "dangling:" + link.targetTitle`（`title = link.targetTitle`, `relPath = ""`, `isDangling = true`），并生成 `GraphEdge{sourcePath, danglingId, true}`。
   - 跳过自环（`sourceId == targetId`）并对无向重复边去重（保留 `isDangling` 标记）。
   - 计算每个节点的 `degree`（关联边数）。
3. **确定性力导向布局（Fruchterman-Reingold，无随机抖动）**：
   - **初始位置**：按节点顺序均匀放在圆周上（`angle = 2 * M_PI * i / N`，中心 `(W/2, H/2)`，半径 `0.32 * min(W, H)`），保证每次布局结果稳定可复现！若只有一个节点则放正中心。
   - **迭代 80 步力导向模拟**（参考参数：`area = W * H`，理想边长 `k = qSqrt(area / qMax(1, N)) * 1.15`，`centerPull = 0.04`，`edgePull` 吸引相连节点，`repel` 排斥所有节点防止重叠，温度随步数线性降温）。
   - 若 `centerRelPath` 非空，把中心节点固定或强拉在画布中心 `(W/2, H/2)`。
   - 每步结束后将所有节点坐标夹紧在 `[60, W - 60] × [60, H - 60]` 内，确保任何节点都不会飞出画布。

---

### 【M2 轻插件辅助 — 今晚 ~ 明早 10:30 合入 `v0.2`】

#### 2.5 Note Refactor：`refactorSelection(sourceContent, selStart, selLength, newTitle)`
- 检查边界：`selStart >= 0 && selLength > 0 && selStart + selLength <= sourceContent.size()`；若越界则安全返回原文本、空 `newNoteContent`。
- 提取 `extracted = sourceContent.mid(selStart, selLength).trimmed()`；
- `newNoteTitle = newTitle.trimmed()`（去掉可能自带的 `.md`）；
- `insertedWikilink = QStringLiteral("[[%1]]").arg(newNoteTitle)`；
- `newNoteContent = QStringLiteral("# %1\n\n%2\n").arg(newNoteTitle, extracted)`；
- `updatedSourceContent` 将 `[selStart, selLength)` 替换为 `insertedWikilink`。

#### 2.6 Templater & TimeStamper：`renderTemplate(templateContent, title, now)`
- 支持替换占位符：
  - `{{title}}` → `title`
  - `{{date}}` → `now.toString("yyyy-MM-dd")`
  - `{{time}}` → `now.toString("HH:mm")`
  - `{{datetime}}` → `now.toString("yyyy-MM-dd HH:mm")`

---

### 【M3 Claudian AI 协议 — 明天上午 10:30 合入 `v1.0`】

#### 2.7 `buildApiSystemPrompt(const AiRequest& request)`
组装清晰的中文 System Prompt，包含以下固定结构：
1. 角色设定：你是嵌在 `MiniObsidian` 本地知识库中的 AI 协作者（类似 Claudian），遵循**本地知识库事实优先**原则。
2. 写入沙箱约束：所有目标路径必须是相对知识库根目录的合法 `.md` 路径（禁止 `..` 或绝对路径），只读写当前笔记及其关联笔记，或新建被双链引用的笔记。
3. 注入上下文：
   - 若 `request.activeNote.meta.relPath` 非空：附带当前笔记路径、标题和正文（超长时截断至 6000 字符并提示）。
   - 若 `request.linkedNotes` 非空：逐篇附带 1 跳关联笔记的路径与正文（每篇最多 2500 字符，避免超出模型上下文）。
   - 若 `request.extraNotes` 非空：附带额外检索片段。
4. 约定文件改动输出格式：当需要新建或修改笔记时，在回复末尾附带一个或多个标准 ```` ```vault-action ```` 代码块（JSON 格式）：
   ```json
   {
     "type": "create_note | replace_note | append_note | insert_links",
     "targetRelPath": "相对路径/笔记名.md",
     "description": "一句话说明改动",
     "content": "完整 Markdown 内容或要追加的段落/双链"
   }
   ```

#### 2.8 `parseAiFileActions(const QString& aiResponseText)`
- 正则匹配所有 ```` ```vault-action\s*([\s\S]*?)``` ```` 代码块；
- 使用 `QJsonDocument::fromJson` 容错解析（支持单对象 `{...}` 或对象数组 `[...]`）；
- 映射 `type`：
  - `"create_note"` → `AiActionType::CreateNote`
  - `"replace_note"` → `AiActionType::ReplaceNote`
  - `"append_note"` → `AiActionType::AppendNote`
  - `"insert_links"` → `AiActionType::InsertLinks`
- 过滤掉 `targetRelPath` 为空或内容无效的项，返回 `QVector<AiFileAction>`。

---

## 3. `tests/test_core/test_core.cpp` 必测清单

1. `parseNote`：YAML frontmatter 多行/单行 `tags`、正文 `#标签` 与 `# 标题` 区分、`[[目标|别名]]`、代码块内 `[[假链接]]` 和 `#1e1e1e` 均被正确屏蔽忽略、150 字摘要生成；
2. `toPreviewMarkdown`：已存在链接输出 `wikilink://`、悬空输出 `wikilink-dangling://`、中文目标 URL 编码正确、代码块内不被替换；
3. `computeGraphLayout`：全局图谱（含悬空灰点、虚线边、孤立节点）、局部 1 跳与 2 跳 BFS 过滤、所有节点坐标严格落在 `canvasSize` 边距内且互不完全重合；
4. `refactorSelection` & `renderTemplate`；
5. （M3）`buildApiSystemPrompt`（含 `activeNote` + `linkedNotes`）与 `parseAiFileActions`（单对象、数组、非法 JSON 容错不崩溃）。
