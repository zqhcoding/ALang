# Issue #392: [eventloop·中] AddTimer 失败回滚弹错项；WatchFd 重绑失败内核/表不一致；Windows timers 无锁遍历；阻塞队列饱和跳过池探针

- **分类**: 事件循环（注册路径健壮性）
- **风险**: 中（无关协程永久挂起；fd 永久哑；watchdog 误杀健康 VM）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-03 修复；fix 见下）

## 家族清单

1. AddTimer：push 在锁内、epoll_ctl 注册在锁外，失败回滚在锁内 `pop_back()`——并发下弹掉的是**别人**刚 push 的表项，本项内核注册残留/他项被摘：他的一次性定时器到点找不到表项（"one-shot wakeup LOST"）→ 挂起协程永久睡眠。Apple 臂同型（kevent ADD 失败回滚 pop_back）。
2. WatchFd 重绑：Linux 先改表项再 EPOLL_CTL_MOD，失败返回 -1 但表项已持新 callback/ctx（内核仍投旧事件集）；Apple 先删旧 filter，ADD 失败时不恢复 → fd 内核无 watch 但 HasWatcherFd 报 true，永久哑。
3. Windows RunEventLoop 的超时计算无锁遍历 `loop->timers`（worker 线程 AddTimer 并发 push_back → list 撕裂）。
4. BlockingWorkQueue 饱和（>1024）内联执行分支不调 `NotePoolWorkSubmitted`：池探针不布防，主协程内联长阻塞（如 FIFO open）时 quiescent 检查 30s 误杀健康 VM。

## 修复方向

回滚改为按本项指针/迭代器删除（锁内注册整体完成或失败标记自清）；WatchFd 失败恢复旧注册或整体拆除；Windows 臂补锁；内联分支补池探针标注。守卫：并发 Add/Del 压力（含注入注册失败）、重绑失败后事件仍可达、Windows 编译期断言、饱和内联 + 看门狗不误杀。

## 修复记录（2026-12-03）

- `lang/c/vm/event_loop.cc` AddTimer：epoll/kevent 注册失败回滚改为按 timerId 在锁内查找删除（原 pop_back 在并发下弹掉他项，本项内核注册残留、他项一次性唤醒永久丢失）。Linux/Apple 两臂同修；Windows 臂无内核注册路径。
- WatchFd 重绑一致性：进入内核注册前快照旧 events/callback/ctx。Linux MOD 失败回写旧注册；Apple 先删旧 filter 后 ADD 失败时按旧事件集重注册并回写旧表项（恢复失败则保持表项删除的一致态）；新增条目注册失败由 pop_back 改为按 fd 删除。
- Windows RunEventLoop 的定时器扫描（到期判定 + 最近截止计算）整体纳入 timersMutex，消除与 worker 线程 AddTimer/DelTimer 的无锁 std::list 遍历竞态。
- `modules/common/blocking_queue.cc` 饱和（>1024）内联分支补 `NotePoolWorkSubmitted`/`NotePoolWorkFinished` 括号，与排队路径同一配对契约：内联长阻塞（如 FIFO open）期间 hub 的 quiescent 豁免探针在位，watchdog 不误杀。端到端"饱和+看门狗"场景依赖 >1024 深度的自然饱和，未立独立守卫；括号配对与已验证的排队路径逐行同构。
- 守卫：`tests/ut/event_loop/test_event_loop.cc` 新增 2 例（posix 臂）：拒绝注册（常规文件 fd，epoll EPERM）后表保持一致且后续真实 fd 可注册可分发；并发 AddTimer/DelTimer 压力（20 波 × 64 槽，半数取消半数分发，逐槽断言回调恰一次）——锁定回滚按身份删除契约。UT 12/12 过；`--only eventloop,watchdog` 全绿。
