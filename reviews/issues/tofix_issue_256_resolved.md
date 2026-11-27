# tofix_issue_256: select 注册窗的截止期截断导致忙旋（1ms 超时的 select 从不 park，发送者被卡死）

- **状态**: tofix（2026-11-05 修复已提交，等待审计方验收）
- **登记日期**: 2026-11-05
- **关联**: `issue_256_select_timeout_uaf_quiescent_pump_wedge_20261103.md`；守卫
  `tests/coroutine/test_co_channel_select_timeout_uaf.al`

## 根因（定位证据链，与工单初判不同）

工单给出的根因方向是「信道 send-park 丢失唤醒」和「select 超时注册重建竞态」。
用 COROTRACE 做现场排查（release 构建，5/5 复现）之后推翻了这个方向：不存在丢失唤醒。
唤醒协议（handoff 标 consumed 后 CoroUnblock、早到的唤醒进 staging、Dekker 撕卸握手）
全程工作正常，trace 中 f2 的每次 park 都有配对的 unblock。真实的根因是
`IntrinsicChannelSelect` 在 park 之前的注册窗口把截止期按毫秒截断：

```cpp
const auto remainingMs =
  std::chrono::duration_cast<std::chrono::milliseconds>(deadline - steady_clock::now()).count();
if (remainingMs <= 0) { teardownState(); return returnPair(-1, Void()); }  // 即时超时
```

`duration_cast<milliseconds>` 向零截断。1ms 的截止期在扫描和注册完成之后，剩余时间
始终是 0.x ms（trace 实测 `remainUs=999`），截断成 0，`<= 0` 因此误判为「已过期」，
于是拆除状态并立即返回超时。定时器从未武装，协程从未 park。
排查用的 trace 计数：PollLoop 的 12000 次迭代里有 9992 次走这条路径
（`sel-regwin-expiry resumed=0 remainUs=999`），sel-park 计数为 0。

后果链（测试场景）：1ms 超时的 select 循环以每次 ~3µs 的速度忙旋，消耗完 12000 次
预算（全程 57ms）。消费者因此提前全部退场，f2 的 Flood 还有积压，信道写满之后
f2 park 在 sendWaiters 上，而此时已经没有任何接收者，泵进入 quiescent 状态，
30s 之后 watchdog abort（rc=134）。在快机器上，1ms 超时的截断是 100% 确定性的，
与 standalone 5/5 复现吻合。在有负载或者慢机器上，时序抖动会让部分运行躲过这个问题，
这就是套件跨轮判定不一致的来源。

对旧观测的重新解读：工单里「PollLoop 仅命中 874 次（其余空转超时）」中的 874，
是 f2 在消费者退场之前实际送达的值数，不是空转计数。stats["polls"] 只统计
r[0]==0 的命中（单 case 时命中 idx=0）。

## 修复

`lang/c/vm/core/sync/channel.cc`（IntrinsicChannelSelect 注册窗）：

1. 过期判定改为精确比较剩余时间（`remaining <= zero`），不再经过毫秒截断；
2. 定时器的毫秒数向上取整（`(remainUs + 999) / 1000`，最小为 1）。定时器不得早于
   截止期触发；resume 路径本来就会精确复检 `now >= deadline`，即使多触发一拍，
   也会在返回超时时收敛，不会忙旋。

`lang/c/vm/core/coro/drive.cc`（MultiTargetWorkerWait，waitAny/waitAll 属于同一族）：
同样的「截断之后用 `<= 0` 判过期」会在剩余 0.x ms 时提前 ~0.5ms 抛 TimeoutError，
这里也改成精确的剩余时间判定，并且用 ceil 取整（WaitAnyTimerCb 唤醒后，resume 会精确
复检 deadline，因此 ceil 是安全的）。lock.cc 的 wg wait 是有意保留相反的取舍，
注释写明了理由：宁可出现不足 1ms 的提前超时，也不能在没有定时器的情况下挂死。
这一处不改动。

排查用的辅助改动：`performRecv` 的 sendWaiter handoff 增加 `ch-sel-handoff` 的
COROTRACE 行（与既有的 `ch-send-handoff`、`ch-buffer-refill` 对称），
其余排查用的 trace 已撤除。

## 验证

- 守卫直接运行：`tests/coroutine/test_co_channel_select_timeout_uaf.al` 的 rc 由 139
  变为 0，standalone 下 5/5 通过。stats 自洽：events=4000、timerTos=800、
  polls=2000，与 PollLoop 的命中数一致，f2 的全部 2000 条发送都送达。
- 聚焦套件：coroutine 174/174，跑 4 轮（Cache、Load、Single-Worker、Forced-Parallel、
  Stress 全部按轮次跑完，跨轮不一致消除）；gc+pty 75/75，跑 2 轮（1ms tick 的泵改为
  真正 park 之后没有预算回归）。
- SPEC 抽查：14_coroutine/12_channel 的三个用例与 13_sync_structured 的三个用例全部 rc=0。
- 测试文件头注里的 expected-red 段改写成了修复历史；`.alc` 已清理。

## 遗留

- sysmon PumpEntry 针对「观察者持未来截止期」的宽限语义（工单的次要项）维持 open，
  交给 sysmon Owner 定夺。本次修复之后，正常路径不会再触发 30s abort。
- #207（stress 下概率性 quiescent-pump）与 #111 一族和本形态是同一个签名，
  建议审计方复验时关注本次修复是否把它们一并解决。
