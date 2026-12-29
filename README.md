# MiniObsidian

[![Qt](https://img.shields.io/badge/Qt-6.8-41CD52?logo=qt&logoColor=white)](https://www.qt.io/)
[![C++](https://img.shields.io/badge/C%2B%2B-17-00599C?logo=cplusplus&logoColor=white)](https://isocpp.org/)
[![SQLite](https://img.shields.io/badge/SQLite-FTS5_trigram-003B57?logo=sqlite&logoColor=white)](https://www.sqlite.org/fts5.html)
[![Release](https://img.shields.io/github/v/release/DoreenLight/MiniObsidian?color=7c3aed)](https://github.com/DoreenLight/MiniObsidian/releases)
[![License](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

单机版 Obsidian 风格知识库系统（Qt 6.8 + CMake + SQLite FTS5），支持本地 Markdown Vault 管理、双向链接与悬空节点、力导向知识图谱、中英文全文检索、明暗双主题切换，以及类似 Claudian 的 HTTP API / 本地 CLI 双后端 AI 知识库协作者。

---

## 模块架构

```mermaid
flowchart LR
    UI["界面层 src/ui/ (@JujUbeeeeR)"] <-->|"信号 / 槽"| APP["总装与 AI 后端 src/app/ (@DoreenLight)"]
    APP --> CORE["核心解析与图谱算法 src/core/ (@hqy-1)"]
    APP --> DATA["文件与 SQLite FTS5 src/data/ (@Jiao-Yixuan18)"]
    UI -.->|"仅依赖纯契约"| C["冻结契约层 src/contracts/"]
    CORE -.-> C
    DATA -.-> C
    APP -.-> C
```

---

## 小组分工

| 成员 | GitHub | 角色 | 负责目录 |
| :--- | :--- | :--- | :--- |
| 肖子翎 | `@DoreenLight` | 集成负责人 | 架构与 `src/contracts/` 冻结、`src/app/`（总装 + Claudian 双后端） |
| 王婷 | `@JujUbeeeeR` | 界面组 | `src/ui/`（四区布局、编辑预览、图谱画布、双主题、Claudian 面板） |
| 黄曲月 | `@hqy-1` | 核心组 | `src/core/`（双链/标签解析、Note Refactor、模板、图谱布局、AI 协议） |
| 焦怡煖 | `@Jiao-Yixuan18` | 数据 / 测试组 | `src/data/`、`tests/`（SQLite + FTS5 索引、文件扫描、测试库、缺陷表） |

---

## 快速构建与运行（Windows 11 + Qt 6.8 + MinGW 13.1.0）

脚本会自动探测本机 Qt 6.8 路径，锁定配套 MinGW 13.1.0，并在需要时自动部署运行时 DLL：

```powershell
# 仅编译
powershell -ExecutionPolicy Bypass -File scripts/build.ps1

# 编译并运行全部 QtTest 单元测试
powershell -ExecutionPolicy Bypass -File scripts/build.ps1 -Test

# 编译、打包独立运行时并启动桌面端（推荐直接选择 tests/sample_vault 体验）
powershell -ExecutionPolicy Bypass -File scripts/build.ps1 -Deploy -Run
```

> **路径提示**：因 Qt 6.8 `moc.exe` 对 Windows 中文目录存在编码问题，`scripts/build.ps1` 会自动通过纯英文 NTFS 目录联接处理中文路径；如需在 Qt Creator 内直接打开工程，建议克隆到纯英文路径（如 `D:\MiniObsidian`）。

---

## 工程文档与规范

- 协作指南与提交流程：[CONTRIBUTING.md](CONTRIBUTING.md) · 许可证：[LICENSE](LICENSE)
- 团队与 AI 协作铁律：[AGENTS.md](AGENTS.md) · 目录负责人：[CODEOWNERS](.github/CODEOWNERS)
- 模块施工图：[数据/测试组 SPEC_DATA.md](docs/SPEC_DATA.md) · [核心组 SPEC_CORE.md](docs/SPEC_CORE.md) · [界面组 SPEC_UI.md](docs/SPEC_UI.md)
- 集成与质量台账：[组装清单 ASSEMBLY_LOG.md](docs/ASSEMBLY_LOG.md) · [联调缺陷表 DEFECTS.md](docs/DEFECTS.md)

---

## 里程碑路线

- ✅ **M0（骨架与契约冻结）**：工程结构、`src/contracts/`、跨机一键构建、FTS5 中文检索烟雾测试
- ✅ **M1（`v0.1` 核心闭环）**：Vault 读写 + 编辑预览 + `[[双链]]` 跳转新建 + 反向链接 + 图谱展示点击 + 全文检索
- ✅ **M2（`v0.2` 轻插件与体验打磨）**：祖先目录计数、改名自动更新全库双链、标签批量重命名、Note Refactor、大纲、悬停预览、明暗双主题与快捷键、Claudian 双后端与协议底层
- ⏳ **M3（`v1.0` Claudian 界面联调与最终验收）**：Claudian 对话面板与动作确认卡片、全流程回归验收、缺陷表归零
