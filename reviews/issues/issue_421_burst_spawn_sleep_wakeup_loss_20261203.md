# Issue #421: [coro·高] 循环 burst spawn 4 个 sleep 协程时 1-3 个睡眠唤醒丢失（未归因）

- **分类**: coroutine / time（定时器投递）
- **风险**: 高（确定性可复现的挂死形态：`co function(){ time.sleep(0.15) }` 连续 spawn 4 个，5 秒内仅 1-3 个完成；事件循环 250ms 空闲扫并未如注释承诺恢复丢失的 one-shot）
- **日期**: 2026-12-03
- **状态**: open（2026-12-03，quota 守卫编写中撞见；归因未完成）

## 现象（实测）

最小复现（无配额、无 channel、无信号参与）：

```
done = [0]
hs = []
i = 0
while i < 4 {
    hs.append(co function() { time.sleep(0.15); done[0] = done[0] + 1 })
    i = i + 1
}
# 5s 轮询窗内 done[0] 稳定落在 1..3，且跨运行抖动
```

连续 5 次运行 `done=1,1,1,2,2`；同脚本在 quota 守卫中表现为 `done=2`（4 个里丢 2）。
事件循环在主协程 20ms 轮询睡眠下持续被唤醒（每 20ms 一个定时器），`FireExpiredTimersInLoop`
的"丢失 one-shot 250ms 空闲恢复"并未生效。

## 已排除

- #393 配额改动不参与（复现脚本无 quota 调用）；但归因对照实验未完成——stash 跳过未跟踪文件导致
  "pre-change 构建"实际仍是修改后代码，需以干净树重建后复测。
- 内核投递层正常：AL_EV_DBG 显示 4 个 150ms 定时器（ident 256-259）全部 EV_ADD 且全部 EVFILT_TIMER
  到达，无 "no TimerEntry / wakeup LOST" 日志 → CoroUnblock 均已执行。
- **模式相关性已锁定**：AL_CO_MN=0（单执行器）三次运行恒 4/4；AL_CO_MN=1/2/4 下 done=1..4 随机丢
  （MN=1: 2,1,4；MN=2: 3,4,1；MN=4: 1,1,4）→ 丢失位于 M:N 唤醒交接（READY 协程入队后未被 worker
  驱动），不在定时器注册/投递/分发层。

## 修复方向

1. 归因：干净 HEAD（worktree）重建后复跑最小复现，判定存量/回归（MN 模式数据已可缩小到唤醒交接）。
2. 追踪 EnqueueRunnable → MN worker 取用链路：入队后的 worker 唤醒信号（cv/atomic）在 coordinator
   自身驻留事件循环泵内时的丢失窗。
3. 修复后守卫并入本最小形态（burst spawn × N sleep 全部完成断言，MN 各轮）。
