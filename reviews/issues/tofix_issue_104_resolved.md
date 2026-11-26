# tofix_issue_104 — 退出期 result 等待 join 永久阻塞

- **根因**（lldb 精确栈 + AL_CO_TRACE 定位，非立项时的猜测）: RunCoroSlice 的收尾路径把 E().currentCoro_ 无条件清空（注释 "Clear coroutine tracking"）。嵌套切片（assist 循环驱动一个 sleep 停车的目标）停车返回后，assist 循环的 MnWaitForResult 读到 self == nullptr 就直接返回，既不注册也不停车。助推循环因此无限自旋，worker 永远出不了切片，MnShutdownWorkers 的 join 永久阻塞。这类程序（result 等待者泄漏未结束 + 主协程立即退出）~50% 挂死。
- **修复**: c4897bb1。RunCoroSlice 在入口保存 currentCoro_（savedSliceCoro），收尾时恢复，对齐 RunCoroUntilDone 的 savedCoro 模式。观察者的 MnWaitForResult 正常注册并停车，信号正确出切片。
- **验证**: wedge（进程挂起不再前进）复现（co 观察者 + 内层 co Sleeper(0.3s) + 主协程立即退出）修复前约 50% 挂死，修复后 20/20 干净退出。守卫 tests/coroutine/test_co_shutdown_result_wedge.al 用 10 轮迭代放大竞态以提高暴露概率。
- **蓝军验收（2026-10-01）**: 原复现 20/20 干净退出。守卫按 3+1 种模式（并行、单 worker、stress、单 worker + stress）运行全部通过。守卫补强两处：新增带断言的第一阶段（10 个观察者的嵌套 result wait 值语义，加完成汇报的逐一断言）；注释去掉 issue 编号引用，符合自包含纪律。
- **状态**: resolved
