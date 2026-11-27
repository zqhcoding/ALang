# Issue #323: [vm/eventloop·macOS·低-中] kqueue one-shot 定时器「取消与投递同批竞争」被误报为 ERROR "one-shot wakeup LOST (timer bookkeeping bug)"

- **分类**: vm 事件循环 / macOS kqueue 分支的诊断日志记账（`lang/c/vm/event_loop.cc`），
  位于协程 `channelSelect` 超时定时器拆除握手的下游
- **风险**: 低-中。没有功能损失：实测消息数量平衡，也没有线程卡死（wedge）。但高频
  select 路径会持续输出 ERROR：下游 Tide `--web` 实测 ~2 行/700ms 一直不停；
  本仓复现的 8 秒窗口有 1,054–1,762 行，每次尝试都命中，ident 从 328 起就会出现。
  同样签名的干扰信息会稀释真正的定时器记账缺陷，也会误导排查，让 fail-fast
  的诊断失去可信度。
- **日期**: 2026-11-25（Tide 下游 `--web` 告警移交，本仓独立复现定性）
- **状态**: resolved（2026-11-25 审计方回归验收通过：守卫直跑 3/3 rc=0，
  coroutine+eventloop 聚焦门禁 179/179 × 4 轮零失败；expectedOrphans 分类记账
  与 debug 降级复核成立，`tofix_issue_323_resolved.md`）

## 现象（实测）

程序正常运行，所有消息的数量精确平衡（每个通道的 recv 总数 == send 总数），
事件循环的主批处理路径仍然反复打印：

```
2026-11-25 16:31:34.354 P28885 ... ERROR [event_loop.cc:991 RunEventLoop]
EVFILT_TIMER ident=1202932 has no TimerEntry: one-shot wakeup LOST (timer bookkeeping bug)
```

本仓复现分布（20s 预演载荷）：4,056 条命中全部来自 `event_loop.cc:991`
（RunEventLoop 的主批处理点）；`:735`（`FireExpiredTimersInLoop` 零超时探针）0 命中。
ident 散布 328 → 138,197（≈138k 定时器 churn，即反复创建并销毁定时器），首发于启动后 <1s。

竞争时序（定性证据）：

1. worker 线程上 park 的 `channelSelect` 携带一个 1ms 的 one-shot deadline 定时器；
2. peer 的 send 通过会合完成唤醒 select，与 deadline 触发几乎同时落入同一个 kevent 批
   （唤醒的 pipe 写与 timer 事件先后入队）；
3. 泵线程先处理唤醒侧的事件，select 协程在 worker 上恢复，select 的收尾路径对该定时器
   调用 `DelTimer`，条目从 `timers` 摘除；
4. 泵随后扫到批内已经入队的 one-shot timer 事件。kqueue 的 one-shot 在触发时自行删除
   filter，`DelTimer` 先行的 `EV_DELETE` 只能得到 ENOENT，无法撤回已经入队的事件，
   于是该事件成为孤儿，命中 :991 的 "wakeup LOST" 分支。

被取消的 select 的唤醒已经由会合或超时路径送达（实测 recv==sent 全部相等），所以该
ERROR 的定性（"wakeup LOST (timer bookkeeping bug)"）与事实相反：这是一次合法的
取消与投递竞争被错误分类，不是定时器记账损坏。

## 复现测试用例

- `tests/coroutine/test_co_kqueue_timer_orphan.al` 是守卫（父进程，用 `os.popen`
  启动子进程并合并 stderr），断言负载输出里 `has no TimerEntry` 为零。立案时
  预期失败（rc=1，报 "EVFILT_TIMER orphan events misreported as lost wakeups: N lines"，
  N=1,054–1,762）。开发方修复进入主干后该守卫转为通过，审计方验收是正式判定。
- `tests/coroutine/test_co_kqueue_timer_orphan_churn.al` 是子负载 fixture：
  3 个 poller 协程用 `channelSelect([[ch,"recv"]], 1)`，配 5 个 1ms 节拍的 sender，
  运行 8 秒窗口。它自身的消息数量断言 recv==sent 始终通过，证明没有真实丢失。
- 平台门：非 Darwin 时 SKIP；`AL_CO_MAXPROCS=1` 时 SKIP（竞争需要跨线程的拆除
  与泵线程的批量消费同时发生）。

## 复现命令

```bash
cd <checkout>
output/bin/al tests/coroutine/test_co_kqueue_timer_orphan.al            # rc=1（红守卫）
output/bin/al tests/coroutine/test_co_kqueue_timer_orphan_churn.al 2>&1 \
  | grep -c "has no TimerEntry"                                          # 1000+ / 8s
# 下游形态：Tide 仓 main.al --web 启动后 stderr ~2 行/700ms 同签名。
```

## 源码证据

- `lang/c/vm/event_loop.cc:1634-1656`（AddTimer APPLE）：`EV_ADD|EV_ONESHOT`，
  ident 取自单调递增的 `nextTimerId`；one-shot 投递之后内核自行删除 filter。
- `lang/c/vm/event_loop.cc:1685-1691`（DelTimer APPLE）：前置 `EV_DELETE` 的返回值和
  errno 被忽略。定时器已触发时只会得到 ENOENT，无法撤回已经入队的事件。
  随后 :1725-1731 从 `timers` 摘除条目，或者 :1732-1740 命中 `firing` 并把条目标为
  cancelled，后一种情况的事件已被消耗，不会产生孤儿。
- `lang/c/vm/event_loop.cc:966-1005`：主批处理的消费点，:991 就是误报 ERROR 的位置。
  注释（:987-989）把「队列中有事件但 timers 里没有条目」归因于 early DelTimer
  或 double remove，没有区分这两种情形。
- `lang/c/vm/event_loop.cc:711-751`（FireExpiredTimersInLoop）：:735 是同样签名的站点
  （实测 0 命中）；:741-751 的 deadline 保底路径在自行删除 filter 之后同样可能留下
  已经入队的事件（:738-740 的注释已经知道这种形态，但 EV_DELETE 挡不住先入队的情况），
  修复需要一并覆盖。
- `lang/c/vm/core/sync/channel.cc:48-59`（select 停车状态与拆除握手的注释，其中
  "event loop thread vs worker thread" 的竞争描述是本单时序的上游设计依据），
  以及 :223/:893/:1197（worker 线程上的 `LangEventLoopDelTimer` 调用点）。
- 观测佐证：立案前同形态的 20s 预演载荷，逐通道核对消息数量全部相等（例如 a 路
  recv 51,466 == send 25,738 + 25,728）；仓库里的 fixture 直接运行也是 58,532 == 58,532。

## SPEC 引用

SPEC §14.12（channel 与 channelSelect）：「带 timeout 时按真实剩余时间挂一个定时器」，
「（会合参与）完成方直接交接并唤醒 select，无轮询」。定时器只是 deadline 的保底手段，
select 完成之后拆除定时器是预期的最终状态。对已经触发的 one-shot 的迟到事件报
"wakeup LOST bookkeeping bug" 与行为契约矛盾：唤醒并没有丢失，实测消息全部交付。
诊断日志的级别本身 SPEC 没有定义（spec-ambiguous），判定标准取行为契约与
fail-fast 诊断的可信性。

## 根因方向与修复建议（开发方已按此方向实现，见 tofix_issue_323.md）

两个消费点都无法区分「有事件但没有条目」的两种来源：

1. 预期的孤儿：条目原本在 `timers` 里，被 `DelTimer` 摘除，同时 `EV_DELETE` 得到 ENOENT
   （one-shot 已触发，事件已入队）。这种情况下唤醒必定已经由会合或超时分支送达，
   事件是多余的；
2. 真正的定时器记账缺陷：没有任何对应的取消记录，却出现了没有条目对应的事件
   （double remove 或者注册丢失）。

最小分类方案：

- `EventLoop` 增加 `std::unordered_set<uintptr_t> expectedOrphans`（由 `timersMutex`
  保护）；
- `DelTimer` 的 APPLE 分支：捕获 `kevent(EV_DELETE)` 的返回值和 errno。当「在 `timers`
  中命中并摘除」并且「返回 -1 且 errno==ENOENT」时，记录该 ident。`firing` 的取消分支
  和未命中的 double-remove 不记录，后者继续报 ERROR 是合理的；
- `FireExpiredTimersInLoop` 的 deadline 保底路径（:744-745）在 EV_DELETE 得到 ENOENT
  时同样记录；
- 两个消费点（:991、:735）：如果 ident 命中记录，就消费掉这条记录并把日志降级为 debug；
  未命中就保留 ERROR，fail-fast 的语义不弱化；
- `nextTimerId` 单调递增且不重复使用，记录与事件一对一消耗，因此不会无界增长。
  防御性上限（例如 4096，超过上限仍然报 ERROR）可作为可选加固。

验收标准：守卫用例转为通过（rc=0）；coroutine 与 eventloop 聚焦套件以及全量套件全部
通过；下游 Tide `--web` 复跑后该签名的 ERROR 数量为零，功能不受影响；Linux 与 Windows
平台行为完全不变（改动只限于 `__APPLE__` 分支和共享结构体里的 macOS 路径）。
