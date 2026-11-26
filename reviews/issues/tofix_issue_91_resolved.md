# tofix_issue_91 — 主协程阻塞守卫死代码 + 无 all-asleep 死锁检测

- **根因**: 四处 "would block the main coroutine" 守卫以 self == nullptr 判定，而主协程本身就是 HeapFrame（mainCoro_），四条守卫全部是死代码。channel/recv/select 无唤醒者时静默永久停车
- **修复**: mutex.lock 按 SPEC 13.13.1 改为 self == mainCoro_ 判定，主协程争用即 RuntimeError
- **死锁检测尝试后撤回**: 全停死锁检测（停车点检查 + 泵静止 fatal 保底处理）实现后，压力验证暴露出无法根治的假阳性。唤醒者可能处在无锁扫描看不见的调度间隙：staged spawn、worker pop 窗口、post-slice 重入队。即使把判定收窄到"self 是唯一存活协程"，仍偶发误报。假阳性会杀死本来正确的程序，危害大于挂死本身，因此撤回检测，把挂死诊断交给既有 watchdog（stale-timer/heartbeat），残留窗口清单已写入报告
- **SPEC**: §13.3 检测条目同步移除
- **验证**: test_main_mutex_guard.al（主协程争用守卫；排队等待者不受失败尝试影响；双运行时全部通过）；test_fault_class_dualmode/test_waitgroup/test_wait_timeout_and_precancel 长稳循环无假阳性
- **验收**: 待蓝军回归
