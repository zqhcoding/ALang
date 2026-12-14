# tofix_issue_303: capability-scan 动态派发两遍制

- **状态**: resolved（2026-11-24 修复合入，2026-11-25 审计方复验守卫 rc=0）
- **修复**（提交 `9f73036b1`）: `--capability-scan` 改为两遍制：先收集 import 绑定
  与别名赋值，再解析别名链接收者；未映射的成员名计入该模块的全部能力词汇，恢复
  SPEC §20.10 的超集近似承诺。
- **守卫**: `tests/cli/test_capability_scan_dynamic_dispatch.al`。
- **验证**: 守卫三臂直跑 rc=0；`type_annot,cli,safety` 聚焦套件全绿。
