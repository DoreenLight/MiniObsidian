# AGENTS.md — MiniObsidian 团队与 AI Agent 协作铁律

本项目为 4 人小组使用 Qt 6.8 (C++17 + CMake + Ninja) 与 AI Agent 并行开发的单机版 Obsidian 风格知识库系统。
所有成员的 AI Agent 在读取本仓库后，必须严格遵守以下规则。

---

## 1. 团队分工与目录物理隔离（绝对红线）

| 成员 | GitHub | 角色 | 唯一可写目录 | 职责 |
| :--- | :--- | :--- | :--- | :--- |
| **肖子翎** | `DoreenLight` | 集成负责人 / 架构师 | 根目录、`src/contracts/`、`src/app/`、`scripts/`、`docs/` | 接口冻结、主控组装、Claudian AI 双后端、PR 合并与发布 |
| **王婷** | `JujUbeeeeR` | 界面组 | `src/ui/` | 四区布局、多 Tab 编辑预览、双链悬浮预览、图谱画布、Claudian 对话面板、深色 QSS |
| **黄曲月** | `hqy-1` | 核心组 | `src/core/`、`tests/test_core/` | Markdown 预处理、`[[双链]]`/`#标签`/YAML 解析、Note Refactor、模板、图谱坐标算法、AI 上下文与动作解析 |
| **焦怡煖** | `Jiao-Yixuan18` | 数据 / 测试组 | `src/data/`、`tests/test_data/`、`tests/sample_vault/`、`docs/DEFECTS.md` | `.md` 扫描读写、SQLite + FTS5 全文索引、标签重命名、标准测试库、验收缺陷表 |

### 铁律：
1. **严禁越界修改他人目录**。如确需改动其他模块或新增源文件需注册进根 `CMakeLists.txt`，必须在 PR 说明中标注，由肖子翎统一合入。
2. **`src/contracts/` 已冻结**：任何人不得擅自修改契约头文件中的结构体字段或纯虚函数签名；如发现缺失，先报给组长统一冻结更新。
3. **模块严格解耦**：
   - `src/contracts/` 只依赖 `Qt6::Core`。
   - `src/data/` 只依赖 `contracts` + `Qt6::Core` + `Qt6::Sql`（**禁止** `#include` `core` 或 `ui`）。
   - `src/core/` 只依赖 `contracts` + `Qt6::Core`（**禁止** `#include` `data` 或 `ui`）。
   - `src/ui/` 只依赖 `contracts` + `Qt6::Core/Gui/Widgets`（**禁止**直接读写 SQLite 或直接调网络/进程）。

---

## 2. 技术规范与统一约定

- **环境基线**：Windows 11 + Qt 6.8.x + MinGW 13.1.0 (64-bit) + C++17 + CMake + Ninja。
- **统一构建与测试命令**（严禁使用系统里可能存在的旧版 MinGW 8.1.0）：
  ```powershell
  powershell -ExecutionPolicy Bypass -File scripts/build.ps1 -Test
  ```
- **中文路径说明**：Qt 6.8 的 `moc.exe` 在 Windows 下不支持直接输出到含中文的路径。`scripts/build.ps1` 会自动通过纯英文 NTFS 联接绕过该问题；若需在 Qt Creator 中直接打开 `CMakeLists.txt`，建议将仓库克隆到纯英文路径（如 `D:\MiniObsidian`）。
- **唯一路径约定 (`relPath`)**：所有跨模块传递的笔记路径均为**相对 Vault 根目录、使用正斜杠 `/`、带 `.md` 后缀**的字符串（例如 `"算法/二分查找.md"`），严禁混用反斜杠 `\`。
- **数据真相原则**：本地 `.md` 文件是唯一真相（Single Source of Truth），SQLite（`.miniobsidian/index.db`）只是可随时删除重建的索引缓存。
- **SQLite 中文全文检索**：统一使用 `FTS5` 的 `trigram` 分词器；对 1–2 个字的极短中文查询词自动回退 `LIKE` 查询，确保中文分词无遗漏。

---

## 3. UI 审美与交互铁律（界面组必读）

1. **严禁任何“说明书式标签”**：界面上绝对不要出现“快捷指令按钮”、“图谱展示区”、“功能操作区”、“双链管理面板”这类生硬提示字样。所有功能直接呈现简洁控件本身（如胶囊按钮、图标 + Hover Tooltip）。
2. **Obsidian 克制极简风**：默认深色主题，紧凑间距，高对比度但不刺眼。
3. **编辑与预览**：单栏切换（右上角书本/铅笔图标切换编辑与预览，并支持点击分栏按钮开双栏）。预览区 `[[双链]]` 预处理为 `wikilink://` 协议，点击直接跳转或创建不存在的笔记。
4. **悬空双链图谱表现**：目标笔记尚未创建时，图谱中节点渲染为**半透明灰点**，连线渲染为**虚线**；点击该灰点可直接创建并打开笔记。
5. **外部修改横幅规则**：当磁盘笔记被外部/CLI 修改时，若当前 Tab 无未保存改动则**静默无感自动刷新**；仅当当前 Tab 有未保存草稿时，才在编辑器顶部滑出极简单行横幅（`文件已在外部更新` + `重载` / `忽略`）。
6. **Claudian 读写边界**：API 模式默认自动感知当前笔记 + 1 跳关联笔记（出链/入链），写盘范围严格限制在当前 Vault 根目录内；默认提供审阅卡片确认，同时支持切换自动模式。

---

## 4. Git 分支、PR 规范与安全纪律

- **无需 Fork**：全员直接在主仓库各自 `feat/*` 或 `fix/*` 分支开发，禁止直接向 `main` 推送大改动；`main` 永远保持可一键编译、测试全过。
- **PR 与 Commit 标题格式**：严格使用 **`操作(模块): 功能`**
  - **模块名**：`data` / `core` / `ui` / `app` / `docs` / `build`
  - **11 类常见操作**：
    1. `build`：修改项目构建系统（如 CMake、`build.ps1`）
    2. `ci`：修改持续集成流程（如 GitHub Actions）
    3. `docs`：文档更新（如施工图、缺陷表、README）
    4. `feat`：新增功能
    5. `fix`：Bug 修复
    6. `perf`：性能优化
    7. `refactor`：重构代码（既没有新增功能，也没有修复 Bug）
    8. `style`：不影响程序逻辑的代码修改（空白字符、格式化、分号等）
    9. `test`：新增测试用例或更新现有测试
    10. `revert`：回滚某个更早之前的提交
    11. `chore`：不属于以上类型的其他类型
  - **示例**：`feat(data): M2 祖先目录计数、改名双链同步与标签重命名`
- **提交流程**：本地通过 `scripts/build.ps1 -Test` → 推送分支 → 在 GitHub 创建合入 `main` 的 PR（自动加载 `.github/pull_request_template.md` 模板填写）→ 由集成负责人（肖子翎）使用 **Create a merge commit** 合并。
- **严禁将真实 API Key、个人本地路径配置（`*.user`、`.qtcreator/`）或 `build/` 目录提交到仓库。**
