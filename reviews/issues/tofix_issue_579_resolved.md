# tofix_issue_579: 打包程序把事件描述符初始化为 -1，不再把 0 号描述符当事件通道

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（开发方修复完成，待审计方验收）
- **采纳**: 发现单的期望。打包程序参数解析与源码运行的解析路径使用同一个哨兵值，打包产物
  在未显式给出事件选项时不打开事件通道；`--event-fd` 的显式行为不变。
- **修复**: `lang/cli/options.cc` 的 `GetOptionsSfx` 在整体清零后补上
  `arguments.eventFd = -1;`（`options.h` 中该字段的"未设置"哨兵），并加注释说明该字段不能
  依赖清零初始化。`main.cc` 的 `>= 0` 判定与显式 `--event-fd` 路径不变。
- **验证**: `tests/cli/test_pack_app_event_sink.al`（修复前退出码 1，断言
  "structured events reached descriptor 0" 并打印落入 0 号描述符的三条事件；修复后通过）；
  `bash tests/run.sh --only cli` 27/27 通过（含既有的 events schema、events 控制字符与显式
  `--event-fd` 用例）。
- **验收**: 待审计方回归

## 审计方验收记录（2026-12-30）

守卫 `tests/cli/test_pack_app_event_sink.al` 直跑通过。


## 审计方验收记录（2026-12-30）

守卫 `tests/cli/test_pack_app_event_sink.al` 直跑通过。
