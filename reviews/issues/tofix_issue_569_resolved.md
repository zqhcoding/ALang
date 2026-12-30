# tofix_issue_569 — 结构化事件内嵌字符串的完整 JSON 转义（#569）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-24 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_569_events_control_chars_unescaped_20261224.md`

## 根因

见发现单。手工拼装 JSON 明细的各调用点各带一份局部转义闭包，只转义双引号、反斜杠和换行符，
制表符、回车和其它控制字符原样进入事件行。VM 内完整的转义实现位于匿名命名空间，其它编译
单元无法复用，原生模块的包含路径也不包含 VM 的公共头文件目录。

## 修复内容

- 新增 `lang/common/json_escape.h`，提供 `lang::JsonEscape` 与 `lang::JsonString`。
  `runtime_support.cc` 改用它并删除匿名命名空间中的副本；`capability.cc` 的三处、
  `intrinsics.cc`、`stdio.cc`、`module_api.cc` 的局部转义全部替换为该实现。
- 新增 `modules/common/json_escape.h`，提供 `ModuleJsonEscape` 与 `ModuleJsonString`。
  `os_adapter.cc` 的 `OsProcJsonEscape` 与 `OsProcJsonArray`、pty 两个适配器的转义闭包改为
  调用它。
- 转义规则统一为：双引号与反斜杠加反斜杠，换行、回车、制表符用短转义，其余控制字符写成
  `\u00XX`。

## 守卫

`tests/cli/test_cli_events_control_chars.al`（夹具 `tests/cli/events_control_chars_child.al`）。
守卫对事件通道的每一行执行 `json.parse`，并断言含控制字符的被拒绝路径、revoke 资源名和 shell
命令行在事件中原样往返。

## 验证记录（macOS arm64，release 构建，2026-12-24）

- 修复前：守卫退出码 1，`JSONDecodeError: parse: raw control byte inside a string at
  position 288`。
- 修复后：守卫连续三次退出码 0。`--only cli,safety,os,pty --fresh` 三种模式轮各 116/116。
- Linux（修复后的 tip 全量轮）：守卫在三个模式轮全部通过；`8bb8bb90c` 终态轮七个模式轮全部无失败。
- Windows（`8bb8bb90c` 全量轮）：守卫在三个模式轮全部通过。

## 审计方验收记录（2026-12-30）

守卫 `tests/cli/test_cli_events_control_chars.al` 直跑通过；同 #557 的探针全部事件行可解析。
