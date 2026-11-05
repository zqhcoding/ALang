# Issue #256 — [coroutine/高] test_co_channel_select_timeout_uaf 在 HEAD 确定性 quiescent-pump 楔死（standalone 5/5，非概率性）

- **类别**: M:N 调度（select 超时交付 / 阻塞泵 quiescent 判定）
- **风险**: 高（standalone 确定性楔死，套件 5 轮中 3 轮红且判定跨轮不一致——HEAD 门禁被阻塞）
- **日期**: 2026-11-03
- **状态**: tofix（2026-11-05 红方修复落树：根因为 select 注册窗截止期毫秒截断忙旋，
  非丢失唤醒——见 `tofix_issue_256.md`；守卫已转绿待蓝军验收）
- **关联**: 与 #207（stress 轮 1/24 概率性 quiescent-pump 挂起，`Timers: 2 firing: 0`）、
  #111（yieldParked 饿死楔死家族）同签名族；本形态为 **standalone 确定性**，非套件上下文概率性。

## 观测行为（实测）

`tests/coroutine/test_co_channel_select_timeout_uaf.al`（select 超时 UAF 回归守卫，
a38346b7 引入）在 HEAD `ee9342dd` 上 standalone 直跑：30 秒无进展 → watchdog abort，
rc=134（SIGABRT）。两个二进制均复现：

- 原样 HEAD `ee9342dd36d79ab5f0a266a0f3129aa5ccc1e50b`（不含任何未提交改动）: **2/2**；
- HEAD + 张量图运行时门控改动（fcfdb757、68a92bbf 两个本地提交）: **3/3**。
  → 已排除图运行时门控改动引入（原样 HEAD 即红）。

watchdog dump 决定性行（stderr 摘录，dump 文件落系统临时目录按取证纪律不入树）：

```
Reason: quiescent blocking pump: no coroutine progress for 30s and nothing armed on the event loop
Coroutines in readyQueue_: 1
Coroutine #0: 0x103e60010
  State: RUNNING  retryPc: 0  coroNativeContext: 0x0
  Call stack: (empty)
    hf=... id=3 state=WAITING schedOwned=1 queued=1 teardown=0 retryPc=10 selState=0x0 waitAny=0x0 parkedChan=1 nativeCtx=0x0
      frames: <checkout>/tests/coroutine/test_co_channel_select_timeout_uaf.al:0 Flood:10
    （id=2/4/5/6 state=DONE）
```

矛盾点（根因方向的锚）：dump 断言 "nothing armed on the event loop"，但测试主线在
`frames.wait(120000)` 等待——**main 的 120 秒 wait 超时定时器应使泵非 quiescent**。
场景事实：五个协程中四个已 DONE（FrameLoop/TimerLoop/PollLoop/另一 Flood 均结束），
仅 Flood(id=3) 停在 `ch.send` 永久 park（bounded channel 满、接收方全部退出），
main RUNNING 但调用栈为空（#207 单内已定性为合法根壳形态）且滞留 readyQueue。

## 复现路径

```bash
cd <alang checkout>
bash build.sh            # release 默认配置（非 -r）
timeout 120 output/bin/al tests/coroutine/test_co_channel_select_timeout_uaf.al
```

预期：跑完统计行并 PASS（rc=0）。实测：30s watchdog abort（rc=134），standalone
确定性（5/5），与负载无关。套件上下文（`bash tests/run.sh`，5 轮）：主轮、
Single-Worker 轮、Forced-Parallel 轮 FAIL（含 retry 后仍败），Stress 轮 PASS，
GC Stress 轮未及——判定跨轮不一致。

## 影响

- HEAD 全量套件 5 轮制门禁红（1226/1228 → 1227/1228 量级，本单为唯一残留红）；
- standalone 直跑确定性失败，任何依赖该守卫的验收都被阻塞；
- select 超时/湮灭与阻塞泵 quiescent 判定的交付链在热路径上存在真实性风险，
  与 #207 的概率性形态可能同根。

## 根因方向（供 perf 提交方跟进，未定位）

1. **首要嫌疑**: `ee9342dd` perf(vm): native exception transport on the dispatch
   hot path（2026-11-03 落地）。最后记录绿基线为 2026-09-15（`docs/agents/baselines.md`
   821/836，含 15 个当时既有失败，不含本测试）；此后调度/热路径提交均属嫌疑区间。
   本测试无 socket 参与，同日 `f0623aac`（socket watcher）次之。
2. 形态上指向 **wait 超时定时器未武装/丢失**（"nothing armed" 与 120s wait 并存），
   或 select 超时路径在异常传输热路径化后的 armed 记账漂移；readyQueue 滞留
   RUNNING-空栈协程与 #200 定性的合法根壳并存，泵将其视为可推进但实际无指令可派发。
3. 建议切入：对 main 的 `wait(120000)` 定时器武装路径 dump timers 表
   （对照 #207 的 `Timers: 2 firing: 0` 矛盾），验证 select 超时回调与异常传输
   改动的交互。

## 复现命令

见"复现路径"。证据原始日志留存于会话临时目录（不入树），决定性内容已全文摘录如上。

## 红方复核（2026-11-03 下午，修正根因方向）

### ee9342dd 排除（A/B 实测）

前置提交 `f0623aac`（ee9342dd^，全量 release 独立 worktree 构建）standalone
直跑同样 **5/5 rc=134**。与 `docs/design/exception_transport.md` §7.5 的
"改造前 HEAD 即失败" 记录互证——fast-transport 传输层与本楔死无关；
嫌疑区间前移至 2026-10-01（测试引入）以来的调度/信道唤醒链。

### 关停看门狗后的完整形态（决定性）

`AL_VM_WATCHDOG=off timeout 130` 直跑：无挂死无崩溃，流程优雅走完四个
wait，最终 `f2.wait(120000)` **TimeoutError 优雅超时**（rc=1）。各阶段
stats 打点（scratch 副本）：

```
after frames/f1: {events: 4000, timerWakes: 0, timerTos: 53, polls: 874}
```

- busA 全排空（events=4000，f1 完成）；frames/pol 全部 DONE；
- **唯独 f2（busB 发送者）永久 park**——PollLoop 烧满 12000 次预算仅命中
  874 次（其余为 1ms 空转超时）；
- 信道为空 + 发送者 park + 消费者全部空转超时 = **丢失唤醒**：消费 recv
  释放槽位后对 park 发送者的唤醒未送达（或被 select 超时 × 注册状态
  重建的竞态吞没——恰为本守卫测试盯防的 ChannelSelectTimerCb 家族残余）。
  若为"背积压 + 接收者退出"形态，信道应保持非空、poll 命中数应随积压
  增加——实测相反。
- stats 计数为测试内共享 dict 的并行丢失更新，绝对值偏低仅影响读数，
  不影响形状判定。

### 看门狗角色的再定性

30s abort 是静默泵死锁 backstop 的**正确呈现**：main 持 120s 截止期时，
PumpEntry 在武装 deadline 定时器**之前**判定 quiescent（deadline/kick 定时
器按设计不算真唤醒），空转 streak 到 30s 即 abort——将真实缺陷的暴露从
120s 截止期提前到 30s。看门狗是否应把"观察者持未来截止期"计入非静默
（streak 宽限至 min(deadline, ...)），交由 sysmon Owner 定夺；本单根因
仍以丢失唤醒为准。

### 修复方向（供认领方跟进）

1. 首要：信道 send-park 唤醒链在 select 超时重建窗口的丢失唤醒追猎
   （IntrinsicChannelSelect 的 free/alloc 注册窗口 × ChannelSelectTimerCb
   × recv 唤醒投递）；建议 REFREC/唤醒投递计数取证（AL_SLAB_VERIFY=2 页
   账本审计仪可复用）。
2. 次要：sysmon PumpEntry 对"观察者截止期 > watchdog 超时"的宽限语义
   （避免 30s abort 截断合法长等待，属判据校准非缺陷）。
