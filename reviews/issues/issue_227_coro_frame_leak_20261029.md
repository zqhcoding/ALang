# Issue #227: [运行时 GC/高] 完成态协程 HeapFrame 泄漏（RC 单位未回收驻留，cycle/FULL 双模式）

- **分类**: 运行时（GC × 协程生命周期 × 引用平衡）——缺陷
- **风险**: **高**（coro churn（反复创建并丢弃协程）形态下每迭代泄漏 ~1 个 HeapFrame；长驻 M:N 应用 RSS 线性增长；FULL 模式下标记保留同样增长，且随 live 集膨胀每轮标记成本二次化——coro_lifecycle 在 FULL 下从 29s 恶化到 >280s）
- **日期**: 2026-10-29
- **状态**: resolved（2026-11-07 审计方验收通过：spawn 入队 queuePinned 修复后 mem_suite coro_lifecycle/coro_abandon/stress_heavy 帧轨迹平坦（本轮 29/29 PASS））


## 观测行为（实测）

`co` spawn + `.result` + 丢弃 handle 的 churn（200/20k/30k 迭代，AL_CO_MN=1）：

- `[GCSTATS] frame=N` 随迭代单调线性增长（其余类型 list/dict/str 平坦）；
  20k 迭代 1668→15000；30k 迭代 23→31306。
- AL_REFNODE_TRACE=HeapFrame 轨迹（单帧）：finish-coro 时 rcBefore=8，finish 的
  queue-pin unref 后 rcAfter=7；轨迹终止于 rc≈2-3，此后再无 unref——帧永久存活。
- AL_FRAME_LEAK_SCAN=1（teardown holder census，本次会话新增的诊断，见 vm.cc）：
  泄漏 DONE 帧的持有者 = 入口 ns attrs 的 `c` 全局槽（合法）+ 2 个 malloc 堆上的
  Slot 数组（var-index 3 形状）+ 1 个 slab 槽；不在任何调度器队列
  （readyQueue_/globalQueue_/localQueues_/inFlightDrives_/externalSubmit/pendingWakes/
  nativeParked 均 0）。
- 前 ~4 帧干净、其后恒定 +N 残余——warm-up 界（interning/池填充）后的确定性路径。

## 排除记录

- AL_GC_CENSUS=0（无根锚 census）同速率泄漏；
- `f51f19ed` / `59ee14f3` worktree 复现（census/根枚举重构之前）；
- AL_JIT_TICK=0 不变（非 JIT trace 寄存器）；
- round 频率无关（AL_GC_THRESHOLD=1/100/5e8 的 rcAfter 分布相同——非候选 pin 未回收驻留；
  BufferCandidate 本身有 flag test-and-set 去重）。

## 根因方向

spawn→finish 之间出现 5-6 个从未释放的 Slot 拷贝单位（REFNODE 轨迹：
SlotCopySlow/SlotAssignSlow 站点，槽地址为 ASan 堆/栈混合）。候选方向：

1. `SpawnCoroFromStack` 的 root.vars 模块全局快照（每个协程帧拷贝 main 的
   全局槽，含上一个协程 handle）——与并行运行时的懒同步
   （SyncModuleRootFromAttrs）交错时形成跨帧保留链；
2. `.result` 观察路径（MnWaitForResult/ReleaseResultPin）在 park/nested-drive
   交错窗口的某条路径少释放；
3. rud-nested 同步泵的 slot 拷贝（REFNODE 中 0x619.../0x61c... 堆槽多次
   R 无配对 U）。

## 复现命令

```bash
printf 'function W(k) {\n  a = []\n  for i : range(10) { a.append(i) }\n  return a.len + k\n}\ni = 0\nwhile i < 20000 {\n  c = co W(i)\n  r = c.result\n  i = i + 1\n}\n' > /tmp/coroleak.al
AL_CO_MN=1 AL_CO_MAXPROCS=1 AL_GC_THRESHOLD=5000 AL_GC_STATS=1 timeout 120 \
  output/bin/al /tmp/coroleak.al 2>&1 | grep -o "frame=[0-9]*"   # 单调增长
# 诊断：AL_CO_TRACE=1（finish rcBefore/rcAfter）+ AL_REFNODE_TRACE=HeapFrame
#      （单帧 ref/unref 轨迹）+ AL_FRAME_LEAK_SCAN=1（teardown holder census）
```

## 修复方向

沿 REFNODE 的未配对 R 站点逐个审计（每个泄漏单位一个 Slot 拷贝点）；
AL_FRAME_LEAK_SCAN 已能定位活帧的全部 slab/堆持有者，可直接验证修复。

## 定论与修复（2026-10-29）

REFNODE 轨迹收敛后逐站点审计定位：`SpawnCoroFromStack`（spawn 栈帧路径）
先取调度器所有权的 `GcRef`、再入队，但**未置 `queuePinned`**——入队分支按
"未持有" 契约又叠加第二个队列引用单位。每 spawn 净余 1 个永无释放点的队列
单位（FinishCoro 只消费 pinned 代币），完成态 HeapFrame 随 churn 线性累积；
`SpawnFunctionCoro`（函数路径）早已正确建立同一契约。

修复：`28654ba4`（spawn.cc，取所有权路径补 `queuePinned` 标记）。

验收：

- 30k 迭代负载 frame 轨迹平坦（并存 handle 设计值 ~147）；
- AL_FRAME_LEAK_SCAN=1 teardown 泄漏帧计数归零；
- mem_suite cycle 门 monitor 判定 coro_lifecycle / coro_abandon /
  stress_heavy 全 PASS（轮末 live 包络有界，frame 不再爬升）。
