# Issue #235 — [vm/jit] JIT 编译的主协程计算循环使 GC barrier 饥饿：轮次合并到循环退出，循环期内 GC 请求延迟无界

- **分类**: 运行时（JIT × GC safepoint barrier 交互）——设计缺陷
- **风险**: **中**（分配 churn 的 JIT 循环期间：GC 请求挂起、candidate 缓冲/newborn 注册/延迟释放无界累积（实测单轮 deferred=625KB）；轮次在循环退出后才合并执行。非崩溃面，长循环存在内存爬升与 GC 延迟尖峰）
- **日期**: 2026-10-31
- **状态**: **open**

## 观测行为（实测，macOS arm64，Release，AL_GC_STATS=1）

- 纯计算主协程循环（char_at 形态，260M 次下标）在 JIT 默认开启下**全程 0 个 GC 轮**；
  `--jit=disable` 后同样 0 轮（见下——解释器路径也未按预期产生轮次，说明主泵的到达
  频率本身受切片预算驱动，需要进一步定位）。
- 属性写环形态守护（tests/gc/test_gc_attr_cycle_reclaim.al）的子进程轮次在 0/1/2 间
  波动——同一负载的轮次数量随 JIT 编录时机变化，`[SLABLIVE] deferred=625264`
  （625KB 延迟释放积压到循环退出才 drain）。
- 已确认的机制：RunCoroSlice 的切片 deadline 检查位于**解释分发循环内**（64 指令
  cadence）；JIT 编译 trace 整体绕过该循环，back-edge tick（`AL_JIT_TICK`）默认关闭
  ——trace 执行期间主线程没有 safepoint 到达点，quorum 等 main，轮次无法启动。

## 影响

1. 循环期内所有 GC 请求（阈值/候选/newborn 触发）合并挂起，堆记账结构无界增长；
2. 挂起的 `gcRequested_` 使后续 `HandleGcThreshold` 全部早退，轮次推迟到循环退出，
   单轮 mark/prune 成本随之放大（实测单轮 mark=73ms/78k 条目）；
3. `gcRequested_` 挂起期间 9 个空闲 worker 被谓词唤醒后驻留 barrier
   （`gcCv_.wait_for` 250ms 重试循环）——纯浪费的唤醒-睡眠循环。

## 根因方向

1. JIT trace 缺少可配置的 safepoint 到达点（back-edge tick 默认关闭是为性能，但
   "挂起请求时必须到达"的语义缺失）——方向：`gcPendingFlag_` 置位时由 sysmon 或
   信号通道通知 trace 退出（现有 async-preempt 通道可复用），或 back-edge tick
   改为读一个每轮重置的惰性标志；
2. 解释路径下主泵的到达频率与切片预算的交互需要复核（--jit=disable 的 0 轮待定位：
   可能是 HandleGcThreshold 的 floor 与 lastGcCompletedMs_ 的更新时机问题）。

## 复现命令

```
AL_GC_STATS=1 output/bin/al benchmark/string/char_at.al 2>&1 >/dev/null | grep -c GCROUND
# 期望：churn 期间有轮次；实测 0（全部合并到循环退出/脚本结束）
```
