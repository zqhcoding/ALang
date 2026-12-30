# tofix_issue_594 — Windows 上可执行名称规则接受带 .exe 的可执行文件（#594）

- **状态**: tofix（2026-12-30 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_594_windows_run_rule_exe_extension_20261230.md`

## 修复内容

`lang/c/vm/capability.cc` 新增 `ExecutableNameMatches`：裸名称规则与 basename 精确相等即匹配；Windows 上再按不区分
大小写比较规则名与规则名加 `.exe`。`CheckSpawn` 的允许规则与拒绝规则两处比较都改用它。SPEC 中英文
`--allow-run=<路径|名称>` 条目写入该规则。

## 守卫

`tests/os/test_os_group_reclaim.al`、`tests/safety/test_safety_spawn_shell_gate.al`。

## 验证记录

Windows 构建主机上的结果见本单末尾的验证记录；macOS 构建通过，`tests/cli`、`tests/os`、`tests/safety` 聚焦回归通过。
