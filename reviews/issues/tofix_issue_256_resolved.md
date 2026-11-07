# tofix_issue_256 — select 注册窗截止期截断忙旋（1ms 超时 select 永不 park 楔死发送者）

- **状态**: tofix（2026-11-05 修复落树，待蓝军验收）
- **登记日期**: 2026-11-05
- **关联**: `issue_256_select_timeout_uaf_quiescent_pump_wedge_20261103.md`；守卫
  `tests/coroutine/test_co_channel_select_timeout_uaf.al`

## 根因（定位证据链，与工单初判不同）

工单根因方向为「信道 send-park 丢失唤醒 × select 超时注册重建竞态」。COROTRACE
取证（本机 release，5/5 复现）推翻该方向——**不存在丢失唤醒**：唤醒协议（handoff
标 consumed + CoroUnblock、早到唤醒 staging、Dekker 撕卸握手）全程工作正常，
trace 中 f2 的每次 park 都有配对 unblock。真实根因是 `IntrinsicChannelSelect`
park 前注册窗的**截止期毫秒截断**：

```cpp
const auto remainingMs =
  std::chrono::duration_cast<std::chrono::milliseconds>(deadline - steady_clock::now()).count();
if (remainingMs <= 0) { teardownState(); return returnPair(-1, Void()); }  // 即时超时
```

`duration_cast<milliseconds>` 向零截断：1ms 截止期在扫描+注册完成后剩余恒为
0.x ms（trace 实测 `remainUs=999`）→ 截成 0 → `<= 0` 误判「已过期」→ 拆态即时
返回超时，**定时器从未武装、协程从未 park**。取证 trace 计数：PollLoop 12000
次迭代中 9992 次走此路径（`sel-regwin-expiry resumed=0 remainUs=999`），
sel-park 计数为 **0**。

后果链（测试场景）：1ms 超时 select 循环以 ~3µs/次忙旋烧完 12000 次预算（全程
57ms）→ 消费者提前全部退场 → f2 的 Flood 尚有积压 → 信道满、f2 park 在
sendWaiters 上、再无任何接收者 → 泵 quiescent → 30s watchdog abort（rc=134）。
快机器上 1ms 超时的截断为 **100% 确定性**，与 standalone 5/5 复现吻合；负载/
慢机器上时序抖动使部分运行幸存，即套件跨轮判定不一致的来源。

旧观测的重新解读：工单「PollLoop 仅命中 874 次（其余空转超时）」中的 874 =
f2 在消费者退场前实际送达的值数（stats["polls"] 计 r[0]==0 的命中——单 case
命中 idx=0），非空转计数。

## 修复

`lang/c/vm/core/sync/channel.cc`（IntrinsicChannelSelect 注册窗）：

1. 过期判定改**精确剩余比较**（`remaining <= zero`），不再经毫秒截断；
2. 定时器毫秒数**向上取整**（`(remainUs + 999) / 1000`，min 1）：定时器不得
   早于截止期触发；resume 路径本就精确复检 `now >= deadline`，过冲一拍后在
   超时返回收敛，无忙旋。

`lang/c/vm/core/coro/drive.cc`（MultiTargetWorkerWait，waitAny/waitAll 同族）：
同样的「截断后 `<= 0` 判过期」会在剩余 0.x ms 时提前 ~0.5ms 抛 TimeoutError；
改为精确剩余判定 + ceil 取整（WaitAnyTimerCb 唤醒后 resume 精确复检 deadline，
ceil 安全）。lock.cc 的 wg wait 为**有意**的相反取舍（注释明确：宁可口 <1ms
超时也不无定时器挂死），不改动。

取证辅助：`performRecv` 的 sendWaiter handoff 增加 `ch-sel-handoff` COROTRACE
行（与既有 `ch-send-handoff` / `ch-buffer-refill` 对称），其余取证 trace 已撤。

## 验证

- 守卫直跑：`tests/coroutine/test_co_channel_select_timeout_uaf.al` rc=139→**0**，
  standalone **5/5**；stats 自洽（events=4000、timerTos=800、polls=2000 =
  PollLoop 命中数 = f2 全部 2000 条发送送达）。
- 聚焦套件：coroutine **174/174 × 4 轮**（Cache/Load/Single-Worker/Forced-
  Parallel/Stress 全轮制，跨轮不一致消除）；gc+pty **75/75 × 2 轮**（1ms tick
  泵改真 park 后无预算回归）。
- SPEC 抽查：14_coroutine/12_channel 三件 + 13_sync_structured 三件全 rc=0。
- 测试头注 expected-red 段改写为修复历史；`.alc` 已清。

## 遗留

- sysmon PumpEntry 对「观察者持未来截止期」的宽限语义（工单次要项）维持 open，
  交 sysmon Owner 定夺——本修复后正常路径不再触发 30s abort。
- #207（stress 概率性 quiescent-pump）/ #111 家族与本形态同签名，建议蓝军
  复验时关注本修复是否一并收敛。
