# tofix_issue_91 — 主协程阻塞守卫死代码 + 无 all-asleep 死锁检测

- **根因**: 四处 "would block the main coroutine" 守卫以 self == nullptr 判定，而主协程本就是 HeapFrame（mainCoro_）→ 全部死代码；channel/recv/select 无唤醒者时静默永久停车
- **修复**: (1) mutex.lock 按 SPEC 13.13.1 改为 self == mainCoro_ 判定，主协程争用即 RuntimeError；(2) 全停死锁检测两级实现——停车点保守检查（CheckAllAsleepDeadlock：无其他可运行/执行中协程、无原生 ctx 在途停车、无 staged 唤醒、事件循环空闲 → 停车点可捕获 RuntimeError）；主泵阻塞点兜底（AllCorosAsleepAtPump：完全静止且无观察者 deadline → fatal error + exit(1)，Go 等价物）；mnRunningCoros_ 计数（RunCoroSlice RAII 守卫）支撑跨线程执行中判定
- **SPEC**: §13.3 新增"全停死锁检测（两级）"条目
- **验证**: tests/coroutine/test_all_asleep_deadlock.al（recv/send/wg/select 停车点可捕获 + 合法双模式停车不误报，双运行时 ×6）；test_main_mutex_guard.al（主协程争用守卫 + 排队等待者不受失败尝试影响）；互停 fatal 兜底实测
- **验收**: 待蓝军回归
