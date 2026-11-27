#200 — [scheduler/stress] RunCoroSlice double-run guard 在 stress 轮随机命中（park+wake 会合竞态）

- **类别**：M:N 调度器 / 协程栈所有权
- **风险**：中（stress 轮约 1/4 概率出现 FATAL abort；普通轮未复现；两种收集器模式下均可
  复现，与 GC 翻转无关）
- **日期**：2026-10-24
- **状态**: resolved（2026-10-27 审计方验收通过：修复 `7a38e9fa` 把 READY 化整体后移到归栈
  swap 完成之后。状态行于 2026-11-16 审计对齐）

## 观测行为（实测）

`tests/coroutine/test_co_park_registry_dedup.al` 在 stress 条件
（`AL_CO_SCHED_STRESS=on AL_MARK_VERIFY=1`）下随机命中
`RunCoroSlice: double-run detected`（slice.cc:148 LOG_F → SIGABRT）：

- cycle 默认：3 次复跑 1 次 FATAL；FULL（`AL_GC_FULL=1`）：4 次复跑 1 次 FATAL。
  两种模式表现相同，与收集器翻转无关。stress 轮此前跑 FULL，翻转后跑 cycle，
  两侧都命中，说明这是既有竞态。
- FATAL 打印值自相矛盾，这是竞态的直接证据：guard 条件
  `stackDepth > 0 && stack.size() < stackDepth` 在检查时刻观测到
  `stack=0 depth=2`（命中），而 LOG_F 构造消息时同一字段已被并行 teardown
  线程改写为 `stack=32`（1513 行的 park 归栈 swap 已完成）。检查与打印之间，
  栈被另一条 runner 侧路径换入。
- AL_CO_TRACE 捕获的末尾序列（hf=0x10a9bfc10 id=2，Pinger，channel(0) 会合）：

```
worker-run hf=... id=2 state=0
ch-send-handoff sender=... id=2 -> receiver=... id=3
slice-end hf=... id=2 state=1 depth=2 tid=16bdc7000
worker-run hf=... id=2 state=0        ← 本次 run 内 guard 命中
```

  会合 handoff（§13.12 直接交接）完成发送方等待后，下一个 worker-run 的
  claim（READY→RUNNING）成功，但 `hf->stack` 为空。也就是说存在一个窗口：
  帧处于 READY/可被 claim 状态，但它的栈尚未归还 `hf->stack`。

## 影响

stress 轮（套件第 3 轮）随机 FAIL 并伴随进程 abort。主轮与单 worker 轮未复现。
不影响生产默认配置的普通运行（非 stress 调度）。但 double-run 属于所有权
破坏类问题，若窗口扩大（例如未来 handoff 路径变更），可升级为栈损坏。

## 根因方向

pop 侧 hygiene（sched 锁内检查 RUNNING/WAITING/parkTeardown）与 slice 内
claim（READY→RUNNING CAS）之间，帧可以处于"READY 且 hf->stack 已被换出"
的窗口。重点怀疑集中在以下几处：

1. `ch-send-handoff`（channel 会合直接交接）完成发送方等待的路径。交接
   唤醒/重派发与 1513 行 park 归栈 swap 的先后顺序，没有形成单一所有权屏障；
2. slice 结束路径中若存在绕过 1513 swap 的异常或快速路径，会把帧留成
   "SUSPENDED/READY + 空栈"；
3. 修复候选方向：把"栈已归还 `hf->stack`"并入 READY 化的前置条件（例如
   parkTeardown 的对称位在 resume 侧由 swap-in 完成者清除）；或让 pop/claim
   路径对 `stack.empty() && stackDepth > 0` 的帧一律丢弃并重新排队，处理
   方式与其 parkTeardown drop 一致。

## 复现命令

```bash
# 平台：macOS arm64（Linux 同型）；二进制取 <checkout>/output/bin/al
cd <checkout>
for i in 1 2 3 4; do
  AL_GC_FULL=1 AL_CO_SCHED_STRESS=on AL_MARK_VERIFY=1 timeout 120 \
    output/bin/al tests/coroutine/test_co_park_registry_dedup.al
done   # ~1/4 概率 FATAL double-run
# 带 trace 抓末尾序列：
AL_CO_TRACE=1 AL_CO_SCHED_STRESS=on AL_MARK_VERIFY=1 \
  timeout 120 output/bin/al tests/coroutine/test_co_park_registry_dedup.al
```

## 证据

- FATAL 行（cycle 默认）：`double-run detected hf=0x10687fc10 id=2 state=1
  stack=0 depth=2 lastRunner=0 schedOwned=1 tid=0x16d17f000`
- FATAL 行（FULL）：`double-run detected hf=0x1024ff910 id=3 state=1
  stack=32 depth=2 ...`（打印值已被并行 teardown 改写，见"观测行为"）
- 崩溃转储属于运行时产物，不入库；决定性行已内联如上。

## 2026-10-24 终态：根因确认与修复

**根因（AL_CO_TRACE + 栈尺寸埋点定位）**：唤醒者的 `WAITING->READY` CAS
（CoroUnblock）可以落在停车线程 teardown 的归栈 swap 之前。READY 化的
acquire 边只对齐唤醒者自己的 release，不发布栈向量的写。此时任何
持陈旧队列条目的 runner，其 claim（READY->RUNNING）都能胜出，并对一个
`hf->stack` 已被换出（且正被归栈方并发改写）的帧进入 slice。double-run
guard 的检查读到 stack=0、打印读到 32，正是这次数据竞争的痕迹
（`stack` 是普通 vector，非原子）。

中间尝试的 claim 侧退避栅栏（claim 胜出后见 `stack.empty() && depth>0`
即退回 SUSPENDED）被否决：back-off 的 ForceState 会覆盖正在 slice 中的
真实所有者（栈本就在其 executor 中为空），随后触发重复 claim 自旋，
并以 SEGV 结束。对照实验：加栅栏 6/6 SEGV，撤掉栅栏 6/6 double-run abort。

**修复（所有权语义修正，不是退避）**：READY 化整体后移到归栈完成之后。
- CoroUnblock 见 `parkTeardown` 未清时不再做 READY CAS：在同一
  parkedCorosMutex_ 纪律下发布唤醒上下文，置 `deferredWake`，双重检查后
  交由 teardown flush 处理，flush 在 swap-back 之后运行；
- flush 消费 `deferredWake` 时执行 `WAITING->READY` CAS 再入队。迟到落入
  inline 路径的 waker 输掉该 CAS，重复推送由 EnqueueRunnable 的队列去重
  吸收。

恢复的不变量：READY/SUSPENDED 时栈必定已归位 hf->stack。double-run 从
根源上被阻断，slice.cc 的 guard 保留作最后防线。放大验证：AL_CO_TRACE 下
6/6 通过（每轮约 10 万次 deferral 实际生效）；无 trace 的 stress 形态 6/6；
FULL stress 3/3；coroutine+eventloop+gc 聚焦套件 4 轮全部通过；完整套件
4 轮 0 失败（1177+1154+260+40）。commit：`fix(coro): defer the wake
READY-flip until the teardown swaps the stack back`。状态：resolved。
