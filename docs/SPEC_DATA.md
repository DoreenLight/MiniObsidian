# SPEC_DATA — 焦怡煖（数据 / 测试组）专属施工图

> **执行说明**：请先阅读根目录 `AGENTS.md` 与冻结契约 `src/contracts/VaultModels.h`、`src/contracts/INoteRepository.h`。
> 本文档为 `src/data/`、`tests/test_data/`、`tests/sample_vault/`、`docs/DEFECTS.md` 的唯一施工规范。

---

## 1. 硬性边界与构建命令

- **唯一可写目录**：`src/data/`、`tests/test_data/`、`tests/sample_vault/`、`docs/DEFECTS.md`
- **绝对禁止**：修改 `src/contracts/`、`src/core/`、`src/ui/`、`src/app/`。**`SqliteNoteRepository` 严禁 `#include` 任何 `core/` 或 `ui/` 头文件**（所有 Markdown 解析结果均由外部通过 `ParsedNote` 传入）。
- **唯一路径格式**：`relPath` 必须相对 Vault 根目录、使用正斜杠 `/`、带 `.md` 后缀（例如 `"算法/二分查找.md"`）；`folderPath` 在根目录时为 `""`，子目录为 `"算法"`（不含首尾 `/`）。
- **构建与自测命令**：
  ```powershell
  powershell -ExecutionPolicy Bypass -File scripts/build.ps1 -Test
  ```

---

## 2. 数据库存储位置与完整 SQLite DDL

### 2.1 存储与连接规则
- 数据库路径：`<vaultRootPath>/.miniobsidian/index.db`（打开时自动 `QDir::mkpath` 创建 `.miniobsidian` 目录）。
- 单例连接管理：使用唯一命名的 `QSqlDatabase` 连接（如 `"miniobsidian_repo_<ptr>"`），在 `closeVault()` 和析构函数中确保先销毁所有 `QSqlQuery` 再 `db.close()` + `QSqlDatabase::removeDatabase(connName)`。
- 启动时执行：
  ```sql
  PRAGMA foreign_keys = ON;
  PRAGMA journal_mode = WAL;
  PRAGMA synchronous = NORMAL;
  ```

### 2.2 四张核心表与索引（精确建表语句）

```sql
CREATE TABLE IF NOT EXISTS notes (
    id          INTEGER PRIMARY KEY AUTOINCREMENT,
    rel_path    TEXT NOT NULL UNIQUE,
    title       TEXT NOT NULL,
    folder_path TEXT NOT NULL DEFAULT '',
    mtime_ms    INTEGER NOT NULL DEFAULT 0,
    summary     TEXT NOT NULL DEFAULT ''
);

CREATE TABLE IF NOT EXISTS links (
    id            INTEGER PRIMARY KEY AUTOINCREMENT,
    source_path   TEXT NOT NULL,
    target_title  TEXT NOT NULL,
    target_path   TEXT,            -- NULL 或空串表示目标尚未创建（悬空双链）
    alias         TEXT NOT NULL DEFAULT '',
    FOREIGN KEY(source_path) REFERENCES notes(rel_path) ON DELETE CASCADE
);

CREATE TABLE IF NOT EXISTS tags (
    id        INTEGER PRIMARY KEY AUTOINCREMENT,
    note_path TEXT NOT NULL,
    tag_name  TEXT NOT NULL,       -- 不含前导 '#'，例如 "算法" 或 "qt/ui"
    UNIQUE(note_path, tag_name),
    FOREIGN KEY(note_path) REFERENCES notes(rel_path) ON DELETE CASCADE
);

CREATE VIRTUAL TABLE IF NOT EXISTS notes_fts USING fts5(
    rel_path UNINDEXED,
    title,
    body,
    tokenize='trigram'
);

CREATE INDEX IF NOT EXISTS idx_links_source       ON links(source_path);
CREATE INDEX IF NOT EXISTS idx_links_target_path  ON links(target_path);
CREATE INDEX IF NOT EXISTS idx_links_target_title ON links(target_title);
CREATE INDEX IF NOT EXISTS idx_tags_name          ON tags(tag_name);
```

---

## 3. 分阶段功能施工细则

### 【M1 必做 — 今日 17:00 合入 `v0.1`】

#### 3.1 磁盘扫描与增量同步
- **`scanDiskChanges()`**：
  - 递归扫描 `vaultRootPath` 下所有 `.md` 文件。
  - **严格跳过目录**：`.miniobsidian`、`.git`、`_templates`（任何隐藏 `.` 开头的目录也建议跳过）。
  - 对比磁盘 `QFileInfo::lastModified().toMSecsSinceEpoch()` 与 `notes.mtime_ms`：
    - 磁盘有而数据库无 → `VaultFileEntry{relPath, mtimeMs, false}`
    - 磁盘 `mtimeMs != dbMtimeMs` → `VaultFileEntry{relPath, mtimeMs, false}`
    - 数据库有而磁盘无 → `VaultFileEntry{relPath, 0, true}`

#### 3.2 索引更新与安全写盘
- **写盘安全**：`saveNote()` / `createNote()` 必须使用 **`QSaveFile`**（UTF-8 编码写入），并在写入前 `QDir::mkpath` 创建父目录。
- **单篇事务更新 `upsertNoteIndex(doc, parsed)`**：
  1. 在 SQLite 事务（`db.transaction()`）中 `INSERT OR REPLACE / ON CONFLICT(rel_path) DO UPDATE` 更新 `notes`；
  2. 删除 `links WHERE source_path = :relPath`，再插入 `parsed.outgoingLinks`（插入时立即调用一次 `resolveLinkTarget` 尝试填充 `target_path`）；
  3. **关键闭环补齐（自动消除悬空）**：每当一篇**新笔记**被创建/入库时，检查 `links` 表中 `target_path IS NULL` 且 `target_title = :newTitle`（或匹配带路径写法）的记录，把它们的 `target_path` 更新为该新笔记的 `relPath`！这样“点击悬空灰点新建笔记”后，原有连线立刻变为实线。
  4. 删除 `tags WHERE note_path = :relPath`，去重插入 `parsed.tags`；
  5. 先 `DELETE FROM notes_fts WHERE rel_path = :relPath`，再 `INSERT INTO notes_fts(rel_path, title, body)` 写入最新全文。
- **`removeNoteIndex(relPath)` & `deleteNote(relPath)`**：
  - 删除物理文件（若存在）后，在事务内删除 `notes`（级联清 `links`/`tags`）、删除 `notes_fts`，并把其他笔记指向该 `relPath` 的 `links.target_path` 置回 `NULL`（自动退化为悬空双链）。

#### 3.3 双链消歧规则：`resolveLinkTarget(targetTitle, fromRelPath)`
按 Obsidian 规则严格按以下 3 级优先级查找：
1. 若 `targetTitle` 含 `/`：按规范化相对路径精确匹配 `notes.rel_path`（自动补 `.md` 后缀）。
2. 同目录优先：取 `fromRelPath` 所在 `folder_path`，查找 `title = targetTitle AND folder_path = fromFolder`（大小写不敏感优先精确匹配）。
3. 全局匹配：查找 `title = targetTitle` 的所有笔记，若存在多个同名，返回 `rel_path` 长度最短（目录最浅）的那一篇；找不到返回空 `QString`。

#### 3.4 查询与角标数据
- **`listAllNotes()`**：返回所有 `NoteMeta`，其中 `backlinkCount` 通过 SQL 统计 `SELECT COUNT(DISTINCT source_path) FROM links WHERE target_path = notes.rel_path` 填充。
- **`folderNoteCounts()`**：返回 `QHash<QString, int>`。统计每个目录及其祖先目录的**累计笔记总数**（例如 `"算法/排序/快排.md"` 会让 `"算法/排序"` 和 `"算法"` 都 `+1`，根目录用 `""`），供左侧文件树直接显示角标。
- **`getOutgoingLinks(relPath)` / `getBacklinks(relPath)` / `getAllLinks()`**：从 `links` 表完整返回，`resolved = !targetPath.isEmpty()`。

#### 3.5 中文 + 英文全文检索：`searchNotes(query, tagFilter)`
1. `q = query.trimmed()`；若 `q` 和 `tagFilter` 都为空，返回空。
2. **当 `q.size() >= 3` 时（走 FTS5 `trigram`）**：
   - 将 `q` 中的双引号 `"` 转义为 `""`，构造安全的字面量短语 `'"' + escaped + '"'`，防止 `-`/`*`/`[[` 等字符触发 FTS5 语法错误。
   - 查询 `notes_fts WHERE notes_fts MATCH :ftsQuery`（可按 `bm25(notes_fts)` 排序），若 `tagFilter` 非空则 `JOIN tags` 过滤。
   - 用 `snippet(notes_fts, 2, '[', ']', '...', 18)` 或基于原文件提取命中前后各 30 字符作为 `SearchHit.snippet`。
3. **当 `1 <= q.size() <= 2` 时（1–2 字中文必走 `LIKE` 兜底！）**：
   - SQLite `trigram` 不支持少于 3 字符的 `MATCH`，此时直接对 `notes_fts` 或 `notes` 执行 `title LIKE '%' || :q || '%' ESCAPE '\' OR body LIKE '%' || :q || '%' ESCAPE '\'`（对 `%`、`_`、`\` 做转义），手动截取关键词前后各 30 字符生成 `snippet`。
4. **仅按标签过滤（`q` 为空但 `tagFilter` 非空）**：直接联查 `notes` + `tags`。

---

### 【M2 轻插件与个人习惯 — 今晚 ~ 明早 10:30 合入 `v0.2`】

#### 3.6 重命名笔记并自动更新全库双链：`renameNote(oldRelPath, newRelPath, parsed)`（对应 `alwaysUpdateLinks: true`）
1. 移动物理文件（`QFile::rename`，确保目标父目录存在），更新自身 `notes` / `notes_fts` / `tags` 记录，同时把其他笔记中 `target_path = oldRelPath` 更新为 `newRelPath`。
2. 当旧标题 `oldTitle != newTitle` 时，**安全扫描全库引用了 `oldRelPath` 的源笔记**：
   - 在源笔记正文中（**跳过围栏代码块 ```` ```...``` ```` 和行内代码 `` `...` ``**），将 `[[oldTitle]]`、`[[oldTitle|别名]]`、`[[oldRelPathNoExt]]` 替换为 `[[newTitle]]`、`[[newTitle|别名]]`；
   - 写回源笔记文件并刷新源笔记的 `notes_fts` 与 `links.target_title`。

#### 3.7 标签面板与批量重命名
- **`listTagStats()`**：`SELECT tag_name, COUNT(DISTINCT note_path) AS cnt FROM tags GROUP BY tag_name ORDER BY cnt DESC, tag_name ASC`。
- **`getNotesByTag(tagName)`**：返回包含该标签的所有 `NoteMeta`。
- **`renameTagAcrossVault(oldTag, newTag)`**：
  - 去掉可能的前导 `#`；遍历所有含 `oldTag` 的笔记文件，替换 YAML Frontmatter `tags:` 中的条目和正文中的 `#oldTag`（跳过代码块与 `#标题`），写盘并更新 `tags` 与 `notes_fts`，返回实际修改的文件数量。

#### 3.8 模板读取：`listTemplates()` & `readTemplate(templateRelPath)`
- 扫描 `<vaultRootPath>/_templates/*.md`（递归），返回相对 Vault 的路径列表（如 `"_templates/日记模板.md"`），`readTemplate` 读取并返回 UTF-8 文本。

---

## 4. `tests/sample_vault/` 标准测试知识库规划（18 篇）

在 `tests/sample_vault/` 下构建以下结构，供全组开发与最终答辩演示使用：
1. **根目录（4 篇）**：`欢迎使用.md`、`知识图谱说明.md`、`MiniObsidian使用指南.md`、`孤立灵感节点.md`（故意无任何入链出链，测试 `showOrphans`）
2. **`网安数学/`（5 篇）**：`模运算与同余.md`、`扩展欧几里得算法.md`、`中国剩余定理.md`、`Rabin公钥密码.md`、`素性检测.md`（互相密集双链 + `#网安数学` / `#密码学` 标签）
3. **`算法与数据结构/`（5 篇）**：`二分查找.md`、`图论与BFS.md`、`力导向布局.md`、`倒排索引与FTS5.md`、`同名消歧示例.md`
4. **`Qt开发/`（4 篇）**：`信号与槽机制.md`、`QGraphicsView图谱绘制.md`、`SQLite全文检索实践.md`、`同名消歧示例.md`（与 `算法与数据结构/同名消歧示例.md` 故意同名，验证路径消歧）
5. **`_templates/`（2 个模板）**：
   - `_templates/日记模板.md`（含 `{{title}}`、`{{date}}`、`{{time}}`、`#日记`）
   - `_templates/概念卡片.md`（含 YAML `tags:`、`status: draft` 与结构化双链骨架）
6. **必须包含的边界用例**：至少 3 个故意不创建文件的悬空双链（如 `[[待创建的节点]]`、`[[椭圆曲线密码]]`）、`[[目标|自定义别名]]`、含代码块内假 `[[不应被解析]]` 与假 `#NotATag`。

---

## 5. `tests/test_data/test_data.cpp` 必测清单

1. 打开临时目录 Vault：验证 `.miniobsidian/index.db` 与 4 张表创建成功；
2. 增量扫描 `scanDiskChanges()`：新增、修改 `mtimeMs`、删除文件均准确检出；
3. 悬空双链转正测试：先插一条指向 `未建笔记` 的 `links`，随后 `createNote("未建笔记.md", ...)`，验证原 `links.target_path` 自动补全且 `getBacklinks("未建笔记.md")` 非空；
4. 同名双链消歧：同目录优先 vs 全局最短路径匹配；
5. 全文搜索：3 字中文 `"图谱算"`（FTS5 `trigram`）、1–2 字中文 `"双链"` / `"模"`（`LIKE` 兜底）、特殊字符 `"[[双链"`（不报 SQL 语法错）、`tagFilter` 联合过滤；
6. 文件夹累计计数 `folderNoteCounts()` 与 `backlinkCount` 准确；
7. （M2）`renameNote` 自动更新全库双链、`renameTagAcrossVault` 批量重命名与代码块保护、`listTemplates`/`readTemplate`。
