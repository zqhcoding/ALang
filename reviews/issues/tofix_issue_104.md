# tofix_issue_104 — 退出期 result 等待 join 永久阻塞

- **根因**（lldb 精确栈 + AL_CO_TRACE 定位，非立项时的猜测）: RunCoroSlice 的收尾路径把 E().currentCoro_ 无条件清空（"Clear coroutine tracking"）。嵌套切片（assist 循环驱动一个 sleep 停车的目标）停车返回后，assist 循环的 MnWaitForResult 读到 self == nullptr 直接 return——不注册不停车——助推循环无限自旋，worker 永远出不了切片，MnShutdownWorkers 的 join 永久阻塞（泄漏 result 等待者 + 主协程立即退出的程序 ~50% 挂死）
- **修复**: c4897bb1——RunCoroSlice 入口保存 currentCoro_（savedSliceCoro）、收尾恢复（对齐 RunCoroUntilDone 的 savedCoro 模式）。观察者的 MnWaitForResult 正常注册 + 停车，信号正确出切片
- **验证**: wedge 复现（co 观察者 + 内层 co Sleeper(0.3s) + 主协程立即退出）修复前 ~50% 挂死，修复后 20/20 干净退出；守卫 tests/coroutine/test_shutdown_result_wedge.al（10 轮迭代放大竞态暴露）
- **验收**: 待蓝军回归
