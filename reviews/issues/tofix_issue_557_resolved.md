# tofix_issue_557 — 结构化事件手工 JSON 明细的路径转义（#557）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-23 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_557_event_json_unescaped_paths_20261223.md`

## 根因

见发现单。手工拼接事件明细的调用点把运行期字符串直接内嵌进 JSON。Windows 路径的反斜杠分隔符
因此以 `\r`、`\a`、`\t` 的形态进入事件行，宿主解析出的源位置与真实路径不一致。

## 修复内容

- `lang/c/vm/capability.cc`：`native_call_resident` 明细的 module、function、file 三个字段转义后
  输出。
- `modules/pty/pty_adapter.cc` 与 `modules/pty/pty_adapter_win.cc`：`process_spawn` 明细的 exe
  字段转义。
- `lang/c/vm/core/intrinsics.cc`（`exit_forced` 的 file）、`lang/c/vm/core/io/stdio.cc`
  （`budget_exceeded` 的 file）、`lang/c/vm/module_api.cc`（`policy_narrowed` 的 capability 与
  resource、`signal_protected` 的 resource）同样补上转义。
- 守卫夹具随之修正两处 Windows 专属的契约断裂：signal 步骤改用各平台均为受保护且可等待的
  `SIGINT`；stderr 丢弃与输出丢弃按平台选择重定向写法。
  `tests/cli/test_cli_policy_digest.al` 与 `tests/cli/test_cli_run_json_events.al` 的同类重定向
  一并修正。

## 守卫

`tests/cli/test_cli_events_schema.al`。deny 步骤对 `native_call_resident` 与 `capability_denied`
逐行 `json.parse`，断言 `file` 字段等于 `fs.realpath(child)`；budget、forced、signal 步骤的事件
同样经过解析。

## 验证记录

- 修复前：Windows 上守卫断言失败（发现单记录的现象）。
- 修复后：Windows 主机守卫通过，macOS 持续通过（发现单记录）。
- 2026-12-24 复核（macOS arm64，release 构建）：守卫通过。复核发现这批转义只覆盖双引号、
  反斜杠和换行符，制表符、回车等控制字符仍然原样输出，该缺口在 #569 中修复。

## 审计方验收记录（2026-12-30）

守卫 `tests/cli/test_cli_events_schema.al` 直跑通过；含 emoji、U+2028、U+2029、U+FEFF、DEL、引号与反斜杠的路径探针得到的 12 条事件行全部可被 `json.parse` 解析。
