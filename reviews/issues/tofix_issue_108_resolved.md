# tofix_issue_108 — 单 worker + stress 下 waitAll 双故障逃逸（故障分类标记泄漏）

- **根因**: RunCoroUntilDone 各驱动点（通用嵌套泵 / 并行 assist 循环 / 生成器驱动 / worker 顶层切片）对
  `E().observerDriveTarget_` 与 `E().sliceNoObserver_` 两个故障分类标记用**裸赋值序列**保存/恢复。观察驱动切片的
  故障从 RunCoroSlice **重抛**（observer-driven 路径）时，C++ 栈展开跳过调用点的恢复语句，陈旧 drive 标记泄漏到
  环境调度状态。SlabAllocator 之后将该帧地址复用给另一协程：其泵轮询切片故障被误判为"观察驱动"直接重抛，
  栈上无观察者 → 进程致死。本单的组合（coro-obs 前置 + waitAll 双故障 + stress 微切片 + 单 worker）正是让
  "泄漏 → 地址复用 → 误分类"链在 1 秒内命中的形状；泄漏在每次经嵌套泵观察故障时都会发生（macOS 平态只是
  时序上未兑现）。同一泄漏也解释了 #110 的 Windows 形态（见 tofix_issue_110）。
- **修复**: 新增 `SliceFaultClassifyGuard`（vm.cc），四个驱动点全部改为 RAII 保存/恢复（异常路径同样恢复两个标记）；
  删除仅被生成器驱动点使用的 `MnWorkerTopLevel()`（其"恢复"原本读取的是已被改写的标志，属隐性 no-op，由
  guard 的真恢复取代）。连带落地诊断基建（均 AL_CO_TRACE 门控，零常开成本）：fault-class 分类决策、
  dispatch-catch 处理器搜索（HANDLED/UNHANDLED/stale-skip）、rud-nested/roundrobin 泵结构、run-catch 顶层捕获、
  worker-loop 进入与 GetTidStr 线程标识。
- **验证**（macOS arm64 release，59e4a74a）:
  - 复现命令 `AL_CO_MAXPROCS=1 AL_CO_SCHED_STRESS=on output/bin/al tests/coroutine/test_fault_class_dualmode.al`
    修复前 5/5 致死（渲染原始 boom 后 exit 1）→ 修复后 10/10 PASS；并行/单 worker/stress 三模式 3/3 全过。
  - `tests/coroutine/test_audit_*.al` 11 个守卫在 单 worker+stress 组合下全绿。
  - 全量套件（tests/run.sh，含 stress 轮 + SPEC + cache + bytecode-dump + ut）：主套件 1053/1053、stress 轮
    1039/1039、SPEC 379/379 ×2、ut 203/203，0 失败；`tests/gc/mem_suite` 29/29。
  - Windows 实机（D:\repo\alang-tmp2，MSVC）：同一组合 10/10 PASS，三模式全过。
- **状态**: resolved（2026-09-30 蓝军验收通过；#110 同根因一并闭环）

## 蓝军验收（2026-09-30，macOS arm64 release，c25c3d10）

- probe96_combo（单 worker+stress）修复前 0/3 致死 → 修复后 3/3 可捕获；`test_co_fault_class_dualmode.al`
  三模式全过；11 个审计守卫该组合全绿。Windows 实机同组合 10/10（2026-09-29 实测）。
- 全量套件 3 轮（主 1055 + 单 worker 1041 + stress 209 × 3）全绿。#110 同根因一并闭环。
- **状态: resolved**
