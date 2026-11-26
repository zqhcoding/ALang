# tofix_issue_227 — 完成态协程 HeapFrame 泄漏（残留 RC 引用单位未释放）

- **状态**: resolved（2026-10-29 修复落树 `28654ba4`，验收达标）
- **登记日期**: 2026-10-29
- **关联**: issue `issue_227_coro_frame_leak_20261029.md`；诊断设施随本批落树（vm.cc FRAMELEAK teardown holder census、AL_CO_TRACE finish rcBefore/rcAfter、enqueue rc）

## 定案（REFNODE 逐站点审计结论）

泄漏单位 = spawn 入队分支的第二个队列引用：`SpawnCoroFromStack`（栈帧
 spawn 路径）先取调度器所有权 `GcRef`、后入队，但未置 `queuePinned`——
入队按 "未持有" 契约再叠加一个单位；FinishCoro 只消费 pinned 代币，该单位
永无释放点，完成态 HeapFrame 每 spawn 净余 1 个。`SpawnFunctionCoro`
（函数路径）契约早已正确，对照成立。

## 修复

`28654ba4`（lang/c/vm/core/coro/spawn.cc）：取所有权路径补 `queuePinned`
标记，入队分支不再重复加单位。

## 现象（全部可复验）

`co` spawn + `.result` + 丢弃 handle 的 churn（反复创建并丢弃对象），每迭代净残留
~1 个未回收的 HeapFrame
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
- round 频率无关（threshold 1/100/5e8 的 rcAfter 分布相同）→ 非候选 pin 未释放
  （BufferCandidate 已有 flag test-and-set 去重，pin:flag 不变式精确）。

## 审计轨迹（定案前的候选，留档）

REFNODE 轨迹显示 spawn→finish 间出现 5-6 个无配对 U 的 Slot 拷贝
（SlotCopySlow/SlotAssignSlow 站点，槽地址 ASan 堆/线程栈混合）。候选：

1. SpawnCoroFromStack 的 root.vars 模块全局快照（含上一协程 handle）×
   并行运行时懒同步（SyncModuleRootFromAttrs）交错成跨帧保留链；
2. `.result` 观察路径 park/nested-drive 交错之处少释放；
3. rud-nested 同步泵的堆槽拷贝。

FRAMELEAK census 实测泄漏帧持有者：入口 ns `c` 全局槽（合法）+ 2 个 malloc
Slot 数组（var-index 3 形状）+ 1 个 slab 槽；8 个调度器注册表均 0。
逐站点审计否决上述三条，定案为入队分支的 queuePinned 缺失（见文首）。

## 修复判据（已达标）

- `AL_FRAME_LEAK_SCAN=1` 的 leaked done frames total 归零（20k 迭代负载）；
- 30k 迭代 frame 轨迹平坦（并存 handle 设计值）；
- mem_suite coro_lifecycle/coro_abandon/stress_heavy frame 轨迹平坦，
  cycle 门 monitor 判定 PASS（轮末 live 包络有界）。
