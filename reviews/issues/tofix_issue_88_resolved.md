# tofix_issue_88: open 列于内建表却需 import fs（设计评审）

- **来源**: issue_88_design_open_builtin_import_paradox_20260923.md
- **根因**: 内建别名依赖模块导入，违反内建契约自洽
- **修复**: Owner 结论：不做别名——open 从内建表移除（符号池索引占位保持枚举偏移耦合），裸 open 抛引导性 NameError 指向 fs.open（e63c705d）
- **验证**: 引导性报错实测；套件中 open 相关测试全部通过
- **验收**: 2026-09-27 审计方验收通过，按 §3.2.1 流程重命名为 tofix_issue_88_resolved.md 完成。
