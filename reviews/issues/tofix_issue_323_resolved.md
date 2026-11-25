# tofix_issue_323 — kqueue one-shot 定时器「取消-投递竞争」误报 lost-wakeup 的修复

- **根因**:kqueue one-shot EVFILT_TIMER 触发时自删 filter 并入队事件,`DelTimer`
  的前置 `EV_DELETE` 此后只能拿 ENOENT、无法撤回已入队事件;条目从 `timers` 摘除后,
  泵线程在同一 kevent 批里后扫到该事件即命中「无条目」分支,被统一打成
  `one-shot wakeup LOST (timer bookkeeping bug)`。收割点无法区分两种无条目:
  **预期孤儿**(等待方已由会合/超时臂唤醒——实测消息账目全平等,无真实丢失)与
  **真记账损坏**(double remove / 注册失踪)。高频 `channelSelect` 超时拆除下前者
  占绝对多数(8 秒窗口 1,054–1,762 行/次,每试必中)。
- **修复**(全部落 `lang/c/vm/event_loop.cc`,改动限 `__APPLE__` 路径,Linux/Windows
  行为零变化):
  1. `EventLoop` 增 `std::unordered_set<uintptr_t> expectedOrphans`(随 `timersMutex`
     保护)。
  2. `DelTimer` APPLE 分支捕获 `EV_DELETE` 结果:条目命中 `timers` 摘除且结果
     `-1/ENOENT` ⇒ 恰有一个孤儿事件欠账给收割点,记录 ident(`firing` 取消臂不记——
     其事件已被 drain 消耗;非 ENOENT 错误不记——收割维持 loud)。
  3. `FireExpiredTimersInLoop` deadline 兜底臂同样在 `EV_DELETE` 得 ENOENT 时记录
     (原注释声称先删挡住的形态对已入队事件不成立,一并补注)。
  4. 两个收割点(`RunEventLoop` 主批分支、`FireExpiredTimersInLoop` 零超时探针)在
     同一临界段消费记录:命中 ⇒ 移除记录 + 降级 debug;未命中 ⇒ 保留原 ERROR
     (fail-fast 语义不弱化,double-remove 形态仍可检出)。
  5. 配对安全性:`nextTimerId` 单调不复用,记录与事件 1:1 消耗;防御上限
     `kExpectedOrphanCap = 4096`,超限停止记录(收割回到 loud ERROR)。
- **守卫同批加固**:`test_co_kqueue_timer_orphan_churn.al` 窗口收尾时 sender 的末段
  发送会滞留 FIFO 缓冲,原 `recv == sent` 严格断言存在边界误判(一次实测 3 值残留
  触发 AssertionError)——改为等待全部协程结束后 drain 缓冲,断言
  `recv + leftover == sent`,账目见证保持严格且确定;守卫判据(零 `has no
  TimerEntry` 行)不变。
- **验证**:
  - 红守卫转绿:`tests/coroutine/test_co_kqueue_timer_orphan.al` rc=0 ×3(修复前
    同一负载 3/3 必红,1,054–1,762 行/8s);
  - 分类路径可见证据:`AL_LOG_LEVEL=debug` 直跑 fixture,出现
    `was a cancelled one-shot - orphan event dropped` debug 命中且 ERROR 归零
    (debug 记录压力使同批竞争变稀,属日志开销效应,非竞争消失);
  - 聚焦门禁:`bash tests/run.sh --only coroutine,eventloop` rc=0 全绿(含新守卫,
    8s;协程/事件环相关类目按维护者指示收口,全量回归留待蓝军验收轮);
  - clang-format 门禁:cpptools LLVM clang-format `--dry-run -Werror` 干净。
  - 下游 Tide --web 复验暂缺:8417 端口被既有实例占用(FA shell 端口硬编码,无覆盖
    通道),机制层验证以本仓守卫为准。
- **验收**:待蓝军回归(`issue_323_*.md` 状态行已同步 tofix)。
