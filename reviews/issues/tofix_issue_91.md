# tofix_issue_91 — 主协程阻塞守卫死代码 + 无 all-asleep 死锁检测

- **根因**: 四处 "would block the main coroutine" 守卫以 self == nullptr 判定，而主协程本就是 HeapFrame（mainCoro_）→ 全部死代码；channel/recv/select 无唤醒者时静默永久停车
- **修复**: mutex.lock 按 SPEC 13.13.1 改为 self == mainCoro_ 判定，主协程争用即 RuntimeError
- **死锁检测尝试后撤回**: 全停死锁检测（停车点检查 + 泵静止 fatal 兜底）实现后经压力验证存在无法根治的假阳性——唤醒者可能处于任何无锁扫描不可见的调度间隙（staged spawn、worker pop 窗口、post-slice 重入队），即使收敛到"self 唯一存活协程"判定仍偶发误报，假阳性会杀死正确程序，危害大于挂死本身。撤回检测，保留挂死诊断给既有 watchdog（stale-timer/heartbeat），已在报告中记录残留窗口清单
- **SPEC**: §13.3 检测条目同步移除
- **验证**: test_main_mutex_guard.al（主协程争用守卫 + 排队等待者不受失败尝试影响，双运行时全绿）；test_fault_class_dualmode/test_waitgroup/test_wait_timeout_and_precancel 长稳循环无假阳性
- **验收**: 待蓝军回归
