# MiniObsidian 集成组装清单 (Assembly Log)

| 版本 | 里程碑 | 合入分支 / PR | 一键编译 & 测试状态 | 组装说明 | 负责人 |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `v0.0-m0` | M0 骨架与契约冻结 | `main` 初始提交 | 通过 (3/3 CTest, FTS5 trigram 中文检索已验证) | 工程骨架、4 份冻结契约、`build.ps1`、FTS5 中文检索烟雾测试 | 肖子翎 |
| `v0.1` | M1 核心闭环 | `feat/data-m1 (48361ec)`, `feat/core-m1 (fbfed88)`, `feat/ui-m1 (bd73bdb)` | 通过 (3/3 CTest, 真实 4 模块 + 19 篇 sample_vault 联调通过) | 完成 M1 核心闭环总装、搜索 180ms 防抖、空词标签筛选转接及四模块端到端验证 | 肖子翎 |
| `v0.2` | M2 轻插件补齐 | `PR #2 feat/core-m2`, `PR #3 feat/data-m2`, `PR #4 feat/ui-m2` | 通过 (3/3 CTest, 改名双链同步与四模块联调通过) | 完成 M2 轻插件、明暗双主题、大纲、快捷键、图谱聚焦、Claudian 双后端与改名双链全库同步总装 | 肖子翎 |
| `v1.0` | M3 Claudian + 精修 | `PR #9 feat/core-m3`, `PR #10 feat/ui-m3`, `PR #11 feat/test-m3`, `PR #12 fix/ui-defects`, `PR #13 fix/app-templates-sync`, `PR #14 feat/app-icon`, `PR #15 test/verify-m3-defects` | 通过 (3/3 CTest, 4/4 缺陷复测归零, 独立绿色版裸环境验证通过) | 完成 Claudian 双后端与完整对话面板、标签重命名、专属图标、M3-01~M3-04 缺陷清零与 v1.0 正式封板发布 | 肖子翎 |
| `v2.0-m0` | M4-0 v2.0 契约冻结与分工 | `feat/v2-contracts` | 通过 (3/3 CTest, `-Wall -Wextra` 零警告) | 冻结 v2.0 双链/图谱/全文检索增量契约（向后兼容），产出 `V2_ARCHITECTURE.md` 与 `V2_TASKS.md` 4 人任务包 | 肖子翎 |
