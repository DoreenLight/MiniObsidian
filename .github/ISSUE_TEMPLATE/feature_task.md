---
name: 功能任务 (Feature Task)
about: 拆解里程碑任务与接口联调事项
title: "feat(模块): 简述功能目标"
labels: enhancement
assignees: ''
---

## 1. 任务目标
- **关联里程碑**：`M3` / 后续迭代
- **负责模块目录**：`src/ui/` / `src/core/` / `src/data/` / `src/app/`
- **参考施工图 / 契约**：`docs/SPEC_*.md` / `src/contracts/*.h`

## 2. 验收标准
- [ ] 功能实现符合对应施工图与 `AGENTS.md` 边界规范
- [ ] `powershell -ExecutionPolicy Bypass -File scripts/build.ps1 -Test` 编译通过且 CTest 全绿
- [ ] PR 标题遵循 `操作(模块): 功能` 并在正文写明 `Closes #<本Issue编号>`
