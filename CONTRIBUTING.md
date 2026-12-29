# MiniObsidian 团队协作指南 (Contributing)

欢迎来到 **MiniObsidian** 团队协作规范文档。所有代码贡献与提交流程请结合 [AGENTS.md](AGENTS.md) 与 [CODEOWNERS](.github/CODEOWNERS) 执行。

---

## 1. 环境准备与本地构建

- **基线环境**：Windows 11 64-bit + Qt 6.8.x + MinGW 13.1.0 + C++17 + CMake + Ninja。
- **克隆建议**：因 Qt 6.8 `moc.exe` 对 Windows 中文目录存在编码问题，建议克隆到纯英文路径（如 `D:\MiniObsidian`）；若仓库位于中文路径，请统一使用内置构建脚本（自动建立纯英文 NTFS 目录联接并锁定 MinGW 13.1.0）：

```powershell
# 编译并运行全部 QtTest 单元测试
powershell -ExecutionPolicy Bypass -File scripts/build.ps1 -Test

# 编译、打包 Qt/MinGW 运行时 DLL 并启动独立桌面版
powershell -ExecutionPolicy Bypass -File scripts/build.ps1 -Deploy -Run
```

---

## 2. 目录边界与代码所有权

依据 [CODEOWNERS](.github/CODEOWNERS)，每位成员仅修改自己负责的目录，`src/contracts/` 为全局冻结契约：

| 模块目录 | 负责人 | GitHub |
| :--- | :--- | :--- |
| `src/contracts/`、`src/app/`、`scripts/`、`.github/` | 肖子翎 | `@DoreenLight` |
| `src/ui/` | 王婷 | `@JujUbeeeeR` |
| `src/core/`、`tests/test_core/` | 黄曲月 | `@hqy-1` |
| `src/data/`、`tests/test_data/`、`tests/sample_vault/`、`docs/DEFECTS.md` | 焦怡煖 | `@Jiao-Yixuan18` |

---

## 3. 分支、Commit 与 Pull Request 规范

1. **禁止向 `main` 直接推送**：所有开发均在主仓库新建分支（如 `feat/ui-m3`、`fix/data-tag`），**无需 Fork**。
2. **标题与 Commit 严格格式**：`操作(模块): 功能`
   - **11 类允许操作**：`feat`、`fix`、`docs`、`test`、`refactor`、`style`、`perf`、`build`、`ci`、`revert`、`chore`
   - **模块名**：`ui` / `core` / `data` / `app` / `docs` / `build`
3. **关联 Issue**：在 PR 正文写出 `Closes #<Issue编号>`，合入后自动关闭对应任务单。
4. **合并方式**：由集成负责人（`@DoreenLight`）审查并通过本地测试后使用 **Merge Commit** 合入 `main`，合并后自动删除已合入分支。
5. **安全纪律**：严禁提交 `build/`、`*.user`、`.qtcreator/`、`*.db` 或任何真实 API Key。
