# tofix_issue_227 — 完成态协程 HeapFrame 泄漏（RC 单位滞留）

- **状态**: tofix（红方诊断落树，修复待落）
- **登记日期**: 2026-10-29
- **关联**: issue `issue_227_coro_frame_leak_20261029.md`；诊断设施随本批落树（vm.cc FRAMELEAK teardown holder census、AL_CO_TRACE finish rcBefore/rcAfter、enqueue rc）

## 现象（全部可复验）

`co` spawn + `.result` + 丢弃 handle 的 churn，每迭代净滞留 ~1 个 HeapFrame
（cycle/FULL 双模式同现；`f51f19ed` 起既有）：

| 负载 | 实测 frame 轨迹 |
|---|---|
| 200 迭代 | 200/200 帧泄漏（FRAMELEAK teardown census） |
| 20k 迭代 | 1668 → 15000 |
| 30k 迭代（mem_suite coro_lifecycle） | 23 → 31306，list/dict/str 全平坦 |

## 已落树的诊断设施（本 tofix 的工具面）

| 设施 | 位置 | 用途 |
|---|---|---|
| `AL_FRAME_LEAK_SCAN=1` | vm.cc ~VM teardown | 对首个泄漏 DONE 帧跑 dead-object holder census：队列成员检查（8 个注册表逐一）+ 全堆 GC 槽位遍历 + slab/堆原始指针扫描 |
| `AL_CO_TRACE` finish rcBefore/rcAfter | scheduler.cc FinishCoro | 帧完成时刻的残余单位数（实测 rcBefore=8 / rcAfter=7） |
| enqueue rc | scheduler.cc EnqueueRunnable | 入队时刻单位数 |
| `AL_REFNODE_TRACE=HeapFrame` | 既有 | 单帧 ref/unref 全轨迹（RA 链 + 槽地址） |

## 排除记录（判据）

- `AL_GC_CENSUS=0`（无 census）同速率 → 非根锚 census；
- `f51f19ed` / `59ee14f3` worktree 同速率 → 非本次 census/根枚举重构；
- `AL_JIT_TICK=0` 不变 → 非 JIT trace 寄存器；
- round 频率无关（threshold 1/100/5e8 的 rcAfter 分布相同）→ 非候选 pin 滞留
  （BufferCandidate 已有 flag test-and-set 去重，pin:flag 不变式精确）。

## 根因方向（待逐站点审计）

REFNODE 轨迹显示 spawn→finish 间出现 5-6 个无配对 U 的 Slot 拷贝
（SlotCopySlow/SlotAssignSlow 站点，槽地址 ASan 堆/线程栈混合）。候选：

1. SpawnCoroFromStack 的 root.vars 模块全局快照（含上一协程 handle）×
   并行运行时懒同步（SyncModuleRootFromAttrs）交错成跨帧保留链；
2. `.result` 观察路径 park/nested-drive 交错窗的少释放；
3. rud-nested 同步泵的堆槽拷贝。

FRAMELEAK census 实测泄漏帧持有者：入口 ns `c` 全局槽（合法）+ 2 个 malloc
Slot 数组（var-index 3 形状）+ 1 个 slab 槽；8 个调度器注册表均 0。

## 修复判据

`AL_FRAME_LEAK_SCAN=1` 的 leaked done frames total 归零（20k 迭代负载）；
mem_suite coro_lifecycle/coro_abandon/stress_heavy 的 frame 轨迹平坦。
