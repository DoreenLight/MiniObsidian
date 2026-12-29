# MiniObsidian

单机版 Obsidian 风格知识库系统（Qt 6.8 + CMake + SQLite FTS5），支持本地 Markdown Vault 管理、双向链接、知识图谱、中文全文检索，以及类似 Claudian 的本地/API 双后端 AI 知识库协作者。

## 小组分工

| 成员 | GitHub | 角色 | 负责目录 |
| :--- | :--- | :--- | :--- |
| 肖子翎 | `DoreenLight` | 集成负责人 | 架构与 `src/contracts/` 冻结、`src/app/`（总装 + Claudian 双后端） |
| 王婷 | `JujUbeeeeR` | 界面组 | `src/ui/`（主框架、编辑预览、图谱画布、Claudian 面板、QSS 主题） |
| 黄曲月 | `hqy-1` | 核心组 | `src/core/`（双链/标签解析、Note Refactor、模板、图谱布局、AI 上下文） |
| 焦怡煖 | `Jiao-Yixuan18` | 数据/测试组 | `src/data/`、`tests/`（SQLite + FTS5 索引、文件扫描、测试 Vault、缺陷表） |


## 快速构建与测试（Windows 11 + Qt 6.8 + MinGW 13.1.0）

脚本会自动探测本机 Qt 6.8 路径，并锁定配套的 MinGW 13.1.0（防止误抓其他版本编译器）：

```powershell
# 仅编译
powershell -ExecutionPolicy Bypass -File scripts/build.ps1

# 编译并运行全部 QtTest 单元测试
powershell -ExecutionPolicy Bypass -File scripts/build.ps1 -Test

# 编译并启动主程序
powershell -ExecutionPolicy Bypass -File scripts/build.ps1 -Run
```

> **路径提示**：因 Qt 6.8 `moc.exe` 对 Windows 中文目录存在编码问题，`scripts/build.ps1` 会自动通过纯英文目录联接处理中文路径；如需在 Qt Creator 内直接打开工程，建议克隆到纯英文路径（如 `D:\MiniObsidian`）。

## 模块施工图

- 数据 / 测试组（焦怡煖）：[docs/SPEC_DATA.md](docs/SPEC_DATA.md)
- 核心组（黄曲月）：[docs/SPEC_CORE.md](docs/SPEC_CORE.md)
- 界面组（王婷）：[docs/SPEC_UI.md](docs/SPEC_UI.md)
- 团队总规范与边界：[AGENTS.md](AGENTS.md)

## 里程碑路线

- **M0（骨架与契约冻结）**：工程结构、`src/contracts/`、跨机一键构建、FTS5 中文检索烟雾测试
- **M1（`v0.1` 核心闭环）**：Vault 读写 + 编辑预览 + `[[双链]]` 跳转新建 + 反向链接 + 图谱展示点击 + 全文检索
- **M2（`v0.2` 轻量插件）**：Note Refactor 抽离笔记、模板变量、标签管理重命名、文件/入链数量角标、双链悬浮预览、局部图谱
- **M3（`v1.0` Claudian + 精修）**：API + 本地 CLI 双后端 AI 协作者、外部更改自动刷新/横幅、Obsidian 深色 QSS 皮肤、回归验收
