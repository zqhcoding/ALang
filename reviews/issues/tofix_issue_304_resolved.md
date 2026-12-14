# tofix_issue_304: 协程配额异常族统一

- **状态**: resolved（2026-11-24 修复合入，2026-11-25 审计方复验守卫 rc=0）
- **修复**（提交 `23f59aa2f`）: 协程上限抛点改为 `BudgetExceededError`
  （`.kind = "coroutines"`，消息不变），覆盖 `--max-coroutines` 与
  `capability.setQuota` 双入口。
- **守卫**: `tests/safety/test_safety_quotas.al`。
- **验证**: 守卫直跑 rc=0；`type_annot,cli,safety` 聚焦套件全绿。
