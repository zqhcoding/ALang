# tofix_issue_598 — verify 守卫按平台选择空设备（#598）

- **状态**: tofix（2026-12-30 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_598_verify_guards_redirect_to_dev_null_20261230.md`

## 修复内容

`tests/cli/test_cli_verify_seed.al` 与 `tests/cli/test_cli_fault_window.al` 的命令行重定向改为按 `sys.platform`
选择 `nul` 或 `/dev/null`。

## 验证记录

macOS 构建主机上两个守卫通过。Windows 构建主机上的结果见本单末尾的验证记录。
