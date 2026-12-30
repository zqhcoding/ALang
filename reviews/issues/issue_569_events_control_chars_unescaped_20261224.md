# 569 — [事件/中] 结构化事件内嵌字符串中的控制字符未转义，事件行不是合法 JSON

- **分类**: 结构化事件（能力门事件、进程事件的手工拼装 JSON 明细）
- **风险**: 中（被拒绝的资源名、shell 命令行等运行期字符串含制表符、回车或其它控制字符时，
  事件通道输出非法 JSON；回车还会把事件行截断。宿主无法稳定解析事件流）
- **日期**: 2026-12-24
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-24 修复已落库，等待审计方验收）

## 现象（实测，macOS arm64，release 构建，修复前的树）

三类触发，均以 `--event-fd=1` 输出事件行，再交给严格 JSON 解析器（Python `json.loads`）
逐行解析：

1. `--permission --event-fd=1` 下读取带控制字符的路径（未授予 fs 能力，读取被拒绝）：
   `capability_denied` 事件的 `resource` 字段原样携带控制字符。
   - 路径含制表符：`Invalid control character at: line 1 column 289`
   - 路径含回车：`Unterminated string starting at: line 1 column 236`（事件行在回车处被截断）
   - 路径含 U+0001：`Invalid control character at: line 1 column 289`
2. `--event-fd=1` 下执行 `os.system("echo a<TAB>b")`：`process_spawn` 事件的 `details.argv`
   原样携带制表符，`Invalid control character at: line 1 column 367`。
3. `--permission --allow-fs-write=... --event-fd=1` 下执行
   `capability.revoke("fs.write", "tab\there")`：`policy_narrowed` 事件的 `resource` 字段同上。

ALang 自带的 `json.parse` 同样拒绝这些行：`JSONDecodeError: parse: raw control byte inside a
string at position 288`。

## 影响

事件通道的契约是宿主可稳定解析（SPEC §20.12 结构化事件）。JSON 字符串不允许出现原样的控制
字符（U+0000 到 U+001F）。路径或 shell 命令行里出现制表符、回车并不罕见；宿主按行严格解析时
丢失该事件，回车形态下后续行全部错位。

## 根因

手工拼装 JSON 明细的调用点各带一份局部转义闭包，只处理双引号、反斜杠和换行符，其余控制字符
原样输出。VM 内已有一份完整的转义实现（`lang/c/vm/runtime_support.cc` 的 `JsonEscape`，处理
双引号、反斜杠、四个短转义和其它控制字符），但位于匿名命名空间，其它编译单元无法复用。缺陷
位点（修复前的行号）：

- `lang/c/vm/capability.cc`：`VM::AuditCapability`（`capability_audit`，闭包约 661 行）、
  `VM::EnforceCapability`（`capability_denied` 与 `process_spawn_denied`，约 706 行）、
  `native_call_resident`（约 853 行）
- `lang/c/vm/core/intrinsics.cc`：`exit_forced`（约 3467 行）
- `lang/c/vm/core/io/stdio.cc`：`budget_exceeded`（约 1390 行）
- `lang/c/vm/module_api.cc`：`EventJsonEscape`（约 51 行，`policy_narrowed` 与
  `signal_protected`）
- `modules/os/os_adapter.cc`：`OsProcJsonEscape` 与 `OsProcJsonArray`（约 1702 到 1738 行）
- `modules/pty/pty_adapter.cc`：`escape` 与 `jsonArray` 闭包（约 678 到 705 行）；
  `modules/pty/pty_adapter_win.cc`：`escape` 闭包（约 493 行）

## 修复

每个编译树保留一份完整的转义实现，全部手工拼装位点改为调用它：

- 新增 `lang/common/json_escape.h`（`lang::JsonEscape` / `lang::JsonString`）。
  `runtime_support.cc` 改用该头文件并删除匿名命名空间里的副本；`capability.cc`、
  `intrinsics.cc`、`stdio.cc`、`module_api.cc` 的六处局部闭包和静态函数全部替换。
- 新增 `modules/common/json_escape.h`（`ModuleJsonEscape` / `ModuleJsonString`，原生模块的
  包含路径不含 `lang/common`）。`os_adapter.cc` 的两个静态函数与 pty 两个适配器的闭包改为
  调用它。

转义规则：双引号与反斜杠加反斜杠，换行、回车、制表符用 JSON 的短转义，其余控制字符写成
`\u00XX`。

## 复现测试用例

`tests/cli/test_cli_events_control_chars.al`，夹具 `tests/cli/events_control_chars_child.al`。
守卫以 `--permission --allow-run --event-fd=1` 运行夹具，对输出中的每一个事件行执行
`json.parse`，并断言被拒绝的三个路径、三个 revoke 资源名和 shell 命令行都原样往返
（各出现一次），事件类型不出现清单之外的类型。

- 修复前：退出码 1，`JSONDecodeError: parse: raw control byte inside a string at position 288`。
- 修复后：退出码 0，输出 `PASS cli events control chars`。

## 复现命令

```
cd <checkout>
output/bin/al tests/cli/test_cli_events_control_chars.al
```

## 验证

macOS arm64（release 构建，2026-12-24）：同一守卫文本在修复前的代码上判负（退出码 1），在修复后
的代码上连续三次通过。`bash tests/run.sh --only cli,safety,os,pty --fresh` 三种模式轮各 116/116。
Linux 与 Windows 以修复后的验证轮为准。
