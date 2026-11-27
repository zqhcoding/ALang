# tofix_issue_323: kqueue one-shot 定时器「取消-投递竞争」误报 lost-wakeup 的修复

- **根因**:kqueue one-shot EVFILT_TIMER 触发时自行删除 filter 并把事件入队,`DelTimer`
  的前置 `EV_DELETE` 此后只能得到 ENOENT,无法撤回已经入队的事件。条目从 `timers` 摘除之后,
  泵线程在同一个 kevent 批里后扫到该事件,就命中「无条目」分支,被统一打成
  `one-shot wakeup LOST (timer bookkeeping bug)`。两个消费点无法区分两种无条目:
  预期的孤儿(等待方已经由会合或超时分支唤醒,实测消息数量全部相等,没有真实丢失)与
  真正的记账损坏(double remove 或者注册丢失)。高频 `channelSelect` 超时拆除下
  前者占绝对多数(8 秒窗口 1,054–1,762 行/次,每次尝试都命中)。
- **修复**(全部改在 `lang/c/vm/event_loop.cc`,改动限制在 `__APPLE__` 路径,Linux/Windows
  行为完全不变):
  1. `EventLoop` 增 `std::unordered_set<uintptr_t> expectedOrphans`(由 `timersMutex`
     保护)。
  2. `DelTimer` APPLE 分支捕获 `EV_DELETE` 结果:条目命中 `timers` 摘除且结果
     `-1/ENOENT` 时,说明恰好有一个孤儿事件会被消费点误报,于是记录该 ident。
     `firing` 的取消分支不记录,因为它的事件已被 drain 消耗;非 ENOENT 的错误也不记录,
     让消费点继续大声报 ERROR。
  3. `FireExpiredTimersInLoop` 的 deadline 保底分支同样在 `EV_DELETE` 得到 ENOENT 时记录。
     原注释声称先删除可以挡住事件,这种说法对已经入队的事件不成立,一并补注说明。
  4. 两个消费点(`RunEventLoop` 主批分支、`FireExpiredTimersInLoop` 零超时探针)在
     同一个临界段里消费记录:命中记录就移除记录并把日志降级为 debug;未命中就保留原来的
     ERROR。fail-fast 的语义不弱化,double-remove 的形态仍然可以检出。
  5. 配对安全性:`nextTimerId` 单调递增且不重复使用,记录与事件按 1:1 消耗。防御上限
     `kExpectedOrphanCap = 4096`,超过上限就停止记录,消费点回到大声报 ERROR。
- **守卫同批加固**:`test_co_kqueue_timer_orphan_churn.al` 在窗口收尾时,sender 最后
  发出的数据还留在 FIFO 缓冲里,原来的 `recv == sent` 严格断言因此存在边界误判
  (一次实测有 3 个值残留,触发 AssertionError)。改为等待全部协程结束之后 drain 缓冲,
  断言写成 `recv + leftover == sent`,数量核对保持严格且确定;守卫判据(零 `has no
  TimerEntry` 行)不变。
- **验证**:
  - 守卫用例转为通过:`tests/coroutine/test_co_kqueue_timer_orphan.al` rc=0,跑 3 次
    (修复前同一负载 3/3 全部失败,1,054–1,762 行/8s);
  - 分类路径的直接证据:`AL_LOG_LEVEL=debug` 直接运行 fixture,出现
    `was a cancelled one-shot - orphan event dropped` 的 debug 命中,同时 ERROR 数量为零
    (debug 输出的开销使同批竞争变少,这是日志开销带来的效果,不是竞争消失);
  - 聚焦门禁:`bash tests/run.sh --only coroutine,eventloop` rc=0 全部通过(含新守卫,
    8s;按维护者指示把范围限定在协程与事件循环相关类目,全量回归留到审计方验收轮);
  - clang-format 门禁:cpptools 的 LLVM clang-format `--dry-run -Werror` 干净。
  - 下游 Tide --web 的复验暂时缺:8417 端口被已有实例占用(FA shell 端口硬编码,没有
    覆盖的通道),机制层面的验证以本仓守卫为准。
- **验收**:等待审计方回归。`issue_323_*.md` 的状态行已同步为 tofix。
