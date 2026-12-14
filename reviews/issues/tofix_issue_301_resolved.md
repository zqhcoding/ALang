# tofix_issue_301: 参数注解元素级运行时校验

- **状态**: resolved（2026-11-24 修复合入，2026-11-25 审计方复验守卫 rc=0）
- **修复**（提交 `607921961`）: 参数注解运行时校验从容器形态扩展到元素级：
  `list`/`set` 逐成员、`dict` 逐键值递归，类元素按 MRO 判定，`int` 的压缩表示按
  内容判定；类名注解的 MRO 基类链修复（`baseClassCodeIndexes` 有界 BFS）。
- **守卫**: `tests/type_annot/test_param_container_runtime_depth.al`。
- **验证**: 守卫直跑 rc=0；`type_annot,cli,safety` 聚焦套件三模式 53/53 全绿。
