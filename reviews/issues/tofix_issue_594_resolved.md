# tofix_issue_594 — Windows 上可执行名称规则接受带 .exe 的可执行文件（#594）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-30 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_594_windows_run_rule_exe_extension_20261230.md`

## 修复内容

`lang/c/vm/capability.cc` 新增 `ExecutableNameMatches`：裸名称规则与 basename 精确相等即匹配；Windows 上再按不区分
大小写比较规则名与规则名加 `.exe`。`CheckSpawn` 的允许规则与拒绝规则两处比较都改用它。SPEC 中英文
`--allow-run=<路径|名称>` 条目写入该规则。

## 守卫

`tests/os/test_os_group_reclaim.al`、`tests/safety/test_safety_spawn_shell_gate.al`。

## 验证记录

Windows 构建主机上的结果见本单末尾的验证记录；macOS 构建通过，`tests/cli`、`tests/os`、`tests/safety` 聚焦回归通过。

## 审计方验收记录（2027-01-02）

Windows x64 构建主机修复前后对照：把 `lang/c/vm/capability.cc` 与 `modules/common/process_options.h` 换回基线提交 `8bbf8df53` 的
版本并增量构建后，`tests/os/test_os_group_reclaim.al`、`tests/safety/test_safety_spawn_shell_gate.al`、
`tests/os/test_os_child_platform_env.al` 都以退出码 1 判负；换回当前版本重建后三个守卫通过，工作树保持干净。代码审读确认
`CanonicalizePath` 在 Windows 上折叠大小写，带 `.exe` 的可执行名称规则没有留下绕过路径。
