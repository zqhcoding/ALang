# Issue #323 — [vm/eventloop·macOS·低-中] kqueue one-shot 定时器「取消与投递同批竞争」被误报为 ERROR "one-shot wakeup LOST (timer bookkeeping bug)"

- **分类**: vm 事件循环 / macOS kqueue 分支诊断记账（`lang/c/vm/event_loop.cc`），
  协程 `channelSelect` 超时定时器拆除握手下游
- **风险**: **低-中** —— 无功能损失（实测消息账目平衡、无楔死），但高频 select 路径
  持续刷出 ERROR：下游 Tide `--web` 实测 ~2 行/700ms 常驻噪声；本仓复现 8 秒窗口
  1,054–1,762 行（每次尝试均命中，ident 从 328 起即出现）。同签名噪声会稀释并误导
  真正记账缺陷的排查（fail-fast 面失去可信度）。
- **日期**: 2026-11-25（Tide 下游 `--web` 告警移交，本仓独立复现定性）
- **状态**: **resolved**（2026-11-25 蓝军回归验收通过：守卫直跑 3/3 rc=0，
  coroutine+eventloop 聚焦门禁 179/179 × 4 轮零失败；expectedOrphans 分类记账
  与 debug 降级复核成立，`tofix_issue_323_resolved.md`）

## 现象（实测）

程序正常运行、所有消息账目精确平衡（每个通道 recv 总数 == send 总数）的前提下，
事件循环主批处理路径反复打印：

```
2026-11-25 16:31:34.354 P28885 ... ERROR [event_loop.cc:991 RunEventLoop]
EVFILT_TIMER ident=1202932 has no TimerEntry: one-shot wakeup LOST (timer bookkeeping bug)
```

本仓复现分布（20s 预演载荷）：4,056 条命中 **全部** 来自 `event_loop.cc:991`
（RunEventLoop 主收割点）；`:735`（`FireExpiredTimersInLoop` 零超时探针）0 命中。
ident 散布 328 → 138,197（≈138k 定时器 churn），首发于启动后 <1s。

**竞争时序**（定性证据）：

1. worker 线程上 park 的 `channelSelect` 携带 1ms one-shot deadline 定时器；
2. peer send 经会合完成唤醒 select，与 deadline 触发几乎同时落入**同一 kevent 批**
   （唤醒的 pipe 写与 timer 事件先后入队）；
3. 泵线程先处理唤醒侧事件 → select 协程在 worker 恢复 → select 收尾路径对该定时器
   调 `DelTimer`，条目从 `timers` 摘除；
4. 泵随后扫到批内已入队的 one-shot timer 事件：kqueue one-shot 触发即自删 filter，
   `DelTimer` 先行 `EV_DELETE` 只能拿 ENOENT、**无法撤回已入队事件** → 事件成为孤儿
   → 命中 :991 的 "wakeup LOST" 分支。

被取消 select 的唤醒已由会合/超时路径送达（实测 recv==sent 全平），因此该 ERROR
的定性（"wakeup LOST (timer bookkeeping bug)"）与事实相反：**这是合法的取消-投递
竞争被误分类**，不是记账损坏。

## 复现测试用例

- `tests/coroutine/test_co_kqueue_timer_orphan.al` —— 守卫（父进程，`os.popen`
  子进程合并 stderr），断言负载输出零 `has no TimerEntry`；立案时**预期失败（红）**
  （rc=1，报 "EVFILT_TIMER orphan events misreported as lost wakeups: N lines"，
  N=1,054–1,762），红方修复落树后转绿，蓝军验收为正式判定。
- `tests/coroutine/test_co_kqueue_timer_orphan_churn.al` —— 子负载 fixture：
  3 个 poller 协程 `channelSelect([[ch,"recv"]], 1)` × 5 个 1ms 节拍 sender，
  8 秒窗口；自身账目断言 recv==sent 恒绿（证明无真实丢失）。
- 平台门:非 Darwin SKIP；`AL_CO_MAXPROCS=1` SKIP（竞争需跨线程拆除×泵线程收割）。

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
  ident=单调 `nextTimerId`；one-shot 投递即内核自删 filter。
- `lang/c/vm/event_loop.cc:1685-1691`（DelTimer APPLE）：前置 `EV_DELETE` 的返回值/
  errno 被忽略——已触发时仅 ENOENT，无法撤回已入队事件；随后 :1725-1731 从 `timers`
  摘除条目（或 :1732-1740 命中 `firing` 标 cancelled，该臂事件已消耗、无孤儿）。
- `lang/c/vm/event_loop.cc:966-1005`：主批收割点；:991 即误报 ERROR。注释
  （:987-989）把「队列中无条目事件」归因于 early DelTimer / double remove，两种
  情形未区分。
- `lang/c/vm/event_loop.cc:711-751`（FireExpiredTimersInLoop）：:735 同签名站点
  （实测 0 命中）；:741-751 deadline 兜底路径自删 filter 后同样可能留下已入队事件
  （:738-740 注释已知此形态，但 EV_DELETE 挡不住先入队），修复需一并覆盖。
- `lang/c/vm/core/sync/channel.cc:48-59`（select 停车态与拆除握手注释——"event loop
  thread vs worker thread" 竞争面为本单时序的上游设计依据）、:223/:893/:1197
  （worker 线程上的 `LangEventLoopDelTimer` 调用点）。
- 观测佐证：立案前的同形态 20s 预演载荷逐通道对账全平等（如 a 路 recv 51,466 ==
  send 25,738 + 25,728）；落盘 fixture 直跑 58,532 == 58,532。

## SPEC 引用

SPEC §14.12（channel 与 channelSelect）：「带 timeout 时按真实剩余时间挂一个定时器」
「（会合参与）完成方直接交接并唤醒 select，无轮询」——定时器只是 deadline 兜底，
select 完成后的拆除是预期终态；对已触发 one-shot 的迟到事件报 "wakeup LOST
bookkeeping bug" 与行为契约矛盾（唤醒未丢失，实测消息全数交付）。诊断日志级别本身
SPEC 未定义（spec-ambiguous），以行为契约与 fail-fast 诊断的可信性为判定标准。

## 根因方向与修复建议（红方已按此方向实现，见 tofix_issue_323.md）

收割点无法区分两种「无条目」：

1. **预期孤儿**：条目曾在 `timers` 且被 `DelTimer` 摘除，同时 `EV_DELETE` 得 ENOENT
   （one-shot 已触发、事件已入队）——唤醒必已由会合/超时臂送达，事件冗余；
2. **真记账缺陷**：无任何对应取消记录的无条目事件（double remove / 注册失踪）。

最小分类方案：

- `EventLoop` 增加 `std::unordered_set<uintptr_t> expectedOrphans`（`timersMutex`
  保护）；
- `DelTimer` APPLE 分支：捕获 `kevent(EV_DELETE)` 返回值与 errno；「从 `timers`
  命中摘除」∧「返回 -1 且 errno==ENOENT」⇒ 记录该 ident（`firing` 取消臂与未命中
  double-remove 不记录——后者维持 ERROR 合法）；
- `FireExpiredTimersInLoop` deadline 兜底（:744-745）在 EV_DELETE 得 ENOENT 时同样记录；
- 两个收割点（:991、:735）：命中记录 ⇒ 消费记录并降级 debug；未命中 ⇒ 保留 ERROR
  （fail-fast 语义不弱化）；
- `nextTimerId` 单调不复用，记录与事件一对一消耗、不无界增长；防御性上限（如 4096，
  超限仍走 ERROR）可选。

**验收标准**：红守卫转绿（rc=0）；coroutine/eventloop 聚焦套件与全量套件全绿；
下游 Tide `--web` 复跑该签名 ERROR 归零且功能无扰动；Linux/Windows 平台行为零变化
（改动限于 `__APPLE__` 分支与共享结构体的 macOS 路径）。
