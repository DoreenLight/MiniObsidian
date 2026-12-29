<!--
PR 标题必须严格遵循格式：操作(模块): 功能
- 常见操作：build | ci | docs | feat | fix | perf | refactor | style | test | revert | chore
- 模块名：data | core | ui | app | docs | build
- 示例：feat(data): M2 祖先目录计数、改名双链同步与标签重命名
-->

## 1. 本次改动摘要
- 关联里程碑 / 缺陷编号：
- 
- 

## 2. 本地验证结果
- [ ] 已运行 `powershell -ExecutionPolicy Bypass -File scripts/build.ps1 -Test`
- 编译与测试结果：
- 验收截图（如有 UI 改动请直接拖入）：

## 3. 联调提示 / 已知限制
- 

## 4. 提交前自检
- [ ] PR 标题符合 `操作(模块): 功能` 规范
- [ ] 已同步最新 `origin/main`，无合并冲突
- [ ] 严格遵守 `AGENTS.md` 目录隔离，未修改他人目录及冻结的 `src/contracts/`
- [ ] 未提交 `build/`、`*.user`、`.qtcreator/`、`*.db` 或任何真实 API Key
