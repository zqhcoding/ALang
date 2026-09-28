# tofix_issue_96 — 单 worker 泵驱动切片的故障位置敏感致死

- **根因**: RunCoroSlice 的故障分类不知道当前切片是否由观察者的嵌套泵驱动——主泵轮询切片的故障一律 rethrow 穿透 RunCoroUntilDone 到 VM::Run 的 catch → 进程死亡，观察者的 try/catch 无机会介入
- **修复**: 新增 E().observerDriveTarget_（观察驱动标记，四个驱动点 save/restore：单 worker 驱动环 / 并行 assist / 生成器驱动 / 嵌套安全）；观察驱动中的故障照旧 rethrow 给观察者；泵轮询切片的故障包含进句柄 + FinishCoro 同款 unobserved 记账（无人观察 → 退出期 deferred fatal，与并行契约一致）
- **验证**: tests/coroutine/test_fault_pump_containment.al（停车窗口期泵驱动故障 → 后观察可捕获，双运行时 ×5）；test_audit_{states,wait_combinators,mutex_atomic} 的并行模式守卫在单 worker 下也转绿
- **验收**: 待蓝军回归
