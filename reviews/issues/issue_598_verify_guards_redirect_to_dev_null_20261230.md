# issue_598: 两个 verify 守卫把输出重定向到 /dev/null，在 Windows 上命令无法执行

- **类别**: 测试守卫（tests/cli/test_cli_verify_seed.al、tests/cli/test_cli_fault_window.al）
- **风险**: 低（两个守卫在 Windows 构建主机上判负，断言子进程失败或事件缺失；被测功能在 Windows 上的行为未经这两个
  守卫覆盖）
- **日期**: 2026-12-30
- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-30 开发方在 Windows 构建主机的全量套件中发现并修复，待审计方验收）

## 现象（Windows 构建主机，release 构建，树 49fbff40）

```
The system cannot find the path specified.
[AL3001] tests\cli\test_cli_verify_seed.al:21:12: AssertionError: seed probe failed; rc=1

The system cannot find the path specified.
[AL3001] tests\cli\test_cli_fault_window.al:92:8: AssertionError: fault_injected event missing:
```

## 根因

两个守卫用 `os.system` 与 `os.popen` 执行命令行时写死了 `>/dev/null`、`2>/dev/null`。Windows 的 cmd 找不到
`/dev/null`，整条命令不执行，子进程没有运行。同目录的其他守卫按平台选择空设备（`nul` 或 `/dev/null`）。

## 修复内容

两个守卫按 `sys.platform` 选择空设备。

## 复现测试用例

`tests/cli/test_cli_verify_seed.al`、`tests/cli/test_cli_fault_window.al`（修复前在 Windows 上判负）。

## 验收标准

两个守卫在三个平台上通过。
