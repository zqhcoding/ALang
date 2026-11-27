# Issue #96: [协程/中] 单 worker 运行时故障投递位置敏感：正被观察的故障可被判为无人观察（进程致死）

- **分类**: 协程运行时（单 worker legacy 路径 / 故障分类）
- **风险**: **中**（默认并行模式不受影响；单 worker 模式下 `.result`/`waitAll` 观察中的故障可绕过 try/catch 直接杀进程）
- **日期**: 2026-09-28
- **状态**: resolved（2026-09-29 审计方验收通过；残留 #108 已随其修复闭环——2026-09-30 审计方验收，见 `tofix_issue_108_resolved.md`）

## 现象（实测，`AL_CO_MAXPROCS=1`）

故障协程由 `.result`/`waitAll` 观察且 try/catch 就位时，故障仍可能走"无人观察"
致命路径（先渲染抛出点再 `exit`），而不进入观察者的 catch。该行为位置敏感：

- 同一故障段放在测试文件前部 → 稳定可捕获；
- 放在后部（前序有更多协程调度残留）→ 稳定致死；
- `AL_CO_SCHED_STRESS=on`（微切片）改变切片边界 → 触发条件随之变化；
- 最小复现（裸 Boom + 立即 `.result`）三种单 worker 模式各 5/5 通过。需要
  测试文件级的上下文才能触发：多前序协程加微切片的组合。

复现载体（本审计套件文件，`AL_CO_MAXPROCS=1 (+AL_CO_SCHED_STRESS)` 下实测）：
`tests/coroutine/test_audit_wait_combinators.al`（combinator-fault 致死）、
`test_audit_states.al`（state-fault 致死）、`test_audit_mutex_atomic.al`
（owner dies holding the lock 致死）——三处守卫已按并行模式加保护，
注释引用本 issue。

## 根因方向（供开发方参考）

legacy 路径的故障分类发生在 slice 边界（`vm.cc:21094-21098` 一带：
`sliceNoObserver_` 抑制 / "fault rethrows from the slice, unwinds through
RunCoroUntilDone to VM::Run's catch → exit"）。观察中的 `RunCoroUntilDone`
驱动目标切片时，故障的分类似乎取决于该切片是由观察者 pump 运行，还是由
普通调度 pump 运行——后者直接走致命路径，观察者的 try 没有机会介入。并行路径
（`FinishCoro` 记录 + 首次观察消费，`vm.cc:7373-7396` / `ThrowCoroFault`）
无此问题。

## 修复方向

legacy 观察泵内运行的切片，其故障应统一走"重抛给观察者"路径（与并行语义对齐），
仅当切片由非观察调度运行且无人观察时，才升级为致命。

## 复现测试

套件内三处 guard + `/tmp/opencode/probe_obs_fault.al`（最小例，通过），
完整上下文复现即上述三个测试文件本体。
