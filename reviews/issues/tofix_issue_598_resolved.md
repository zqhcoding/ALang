# tofix_issue_598 — verify 守卫按平台选择空设备（#598）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-30 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_598_verify_guards_redirect_to_dev_null_20261230.md`

## 修复内容

`tests/cli/test_cli_verify_seed.al` 与 `tests/cli/test_cli_fault_window.al` 的命令行重定向改为按 `sys.platform`
选择 `nul` 或 `/dev/null`。

## 验证记录

macOS 构建主机上两个守卫通过。Windows 构建主机上的结果见本单末尾的验证记录。

## 审计方验收记录（2027-01-02）

守卫 `tests/cli/test_cli_fault_window.al` 与 `tests/cli/test_cli_verify_seed.al` 在三平台套件运行的每一轮通过，包括 Windows x64
的四轮。
