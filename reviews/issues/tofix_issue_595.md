# tofix_issue_595 — 严格沙箱策略守卫统一临时路径的斜杠（#595）

- **状态**: tofix（2026-12-30 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_595_sandbox_strict_policy_windows_path_escaping_20261230.md`

## 修复内容

`tests/safety/test_safety_sandbox_strict_policy.al` 取临时目录后把反斜杠换成斜杠，策略文档里的路径不再产生非法的
JSON 转义，与其他沙箱守卫一致。

## 验证记录

macOS 构建主机上守卫通过。Windows 构建主机上的结果见本单末尾的验证记录。
