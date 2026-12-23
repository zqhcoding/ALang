# issue 557：结构化事件的手工 JSON 明细未转义路径，Windows 下产生非法 JSON

- 日期: 2026-12-23
- 状态: tofix（2026-12-23 开发方修复已落库，等待审计方验收）
- 分类: vm / cli / 结构化事件
- 风险: 中（Windows 上 `al run --json` 信封与事件通道输出非法 JSON，路径值被 `\r`/`\a`/`\t` 转义破坏；宿主解析失败）

## 观察到的行为

Windows 主机（Win11，MSVC）运行
`al.exe run --json --permission tests\cli\run_json_child.al`，事件信封可解析，
但 `native_call_resident` 事件的 `file` 字段（顶层与 details 两处）携带未转义的
反斜杠路径：`"file":"<checkout>\tests\cli\run_json_child.al"`。JSON 中
`\r` `\a` `\t` 是合法转义，解码后路径被破坏（回车/响铃/制表符），严格解析器得到的
路径与真实路径不一致；其余事件（capability_denied、uncaught_exception）的
`file` 字段为双反斜杠（正确转义），同一信封内两种形态并存。

macOS（POSIX 路径无反斜杠）下同样的事件输出完全合法，因此该缺陷只在 Windows
路径形态下暴露。

## 影响

事件通道的契约是"宿主可稳定解析"（SPEC §20.12 结构化事件）：Windows 宿主解析
`native_call_resident` 事件得到损坏的源文件路径，修复角色无法按源位置定位；
pty.spawn 的 process_spawn 事件 exe/argv 同理（Windows exe 路径含反斜杠，
POSIX 含引号/反斜杠的路径同样破坏 JSON）。

## 根因

两处手工拼接的事件明细直接内嵌原始字符串：

1. `lang/c/vm/capability.cc`：`native_call_resident` 的 details 拼接
   `mod`/`fn`/`GetCurrentFileName()` 未经转义（同文件 capability_denied 路径有
   局部 escape 闭包，此处遗漏）。
2. `modules/pty/pty_adapter_win.cc` 与 `modules/pty/pty_adapter.cc`：
   `process_spawn` 明细的 `exe` 字段未转义（POSIX 的 argv 数组已有转义，
   exe 遗漏；Windows 侧 exe/argv 均未转义）。

## 复现测试用例

`tests/cli/test_cli_events_schema.al` 新增守卫：deny 步骤对
`native_call_resident` 与 `capability_denied` 逐行 `json.parse`，断言 `file`
字段等于 `fs.realpath(child)` 的真实路径（Windows 反斜杠分隔符必须原样往返）。
修复前该断言在 Windows 上失败（路径被转义破坏），修复后通过；POSIX 上行为不变。
