# Issue #517: [GC/高] cycle 模式下容器批量滞留——Object 包装层与原始容器数据的延迟释放链互相锁死

- **分类**: GC（延迟释放管线与试探删除的协作；Object 包装层 + 原始容器数据双对象布局）。
- **风险**: 高。cycle 模式（诊断模式）下按批次创建的容器-闭包环可整批滞留到进程结束（实测一批
  2000 个环 10/10 采样全部存活），且滞留不随后续回收轮次自愈；rc 模式不受影响（环按设计不回收）。
- **日期**: 2026-12-18
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-20 开发方修复完成，待审计方验收；取证会话已收口：滞留分支为
  EndSweep 排空对陈旧 freed 集的指针误跳且无重试路径，修复记录见
  `reviews/issues/tofix_issue_517.md`）

## 现象（2026-12-18，macOS arm64 Release，AL_GC_MODE=cycle AL_GC_THRESHOLD=5000）

#493 的批量探针（批次内 `kept` 列表持有 2000 个"列表持有闭包、闭包捕获列表"的环，`kept` 置 void 后
搅动 + 10 轮 churn，每批对 10 个环留弱引用采样）实测：

- 第 0 批：10/10 采样全部回收（健康）。
- 第 1 批：10/10 采样全部**存活**，至进程结束不回收。
- 同形状单环（无批次）实测必回收；#493 复现脚本的"第二批"多数回收（残留 5～712，跨运行波动
  5～6642）——滞留与批次内时序/管线交错相关。

对滞留批的环做 `gc.retainers` 反查（两步协议），持有者集合（排除检查函数自身的合法引用后）：

1. `upvalue: list@... (via closure upvalue)`——环自身的闭包捕获单位（环边，正确）；
2. `heap: list@... len=2000 rcNow=0 grace=0x2147484160`——**记账列表的原始 List 节点：rc=0、
   kDestroyDeferredFlag(0x80000000) + kWeakDyingFlag(0x200) 置位、2000 个元素槽未释放**。

即：记账列表的 Object 包装层（`kept = []` 创建的 Object + listData 双对象）销毁时，其原始 List
子节点的释放经 `DeferDataChildRelease` 进入待释放队列；该队列在下一轮 `CycleRoundHead 的
`DrainPendingDataReleases` 中 `GcUnrefNoCandidate(L1)` 把 L1 的 rc 释放到 0；此释放发生在屏障轮的
sweep 窗口内（native backtrace 实证：`GcUnrefImpl ← DrainPendingDataReleases ← CycleRoundHead ←
CycleRound ← MnEnterSafepointIfRequested`），于是 L1 的销毁级联按 `kDestroyDeferredFlag` 协议转入
`EndSweep` 的延迟销毁队列（`[493DEFER]`：`rc=0` 入队）。**该延迟销毁随后被 EndSweep 的 drain 跳过**
（`[DRAINDBG] freed=5373 swept=1 sweptSetSize=4000`：一个条目按"对象已加入本轮 swept 集"跳过——
sweptSet 即本轮试探删除刚回收的 4000 成员孤岛，而 L1 的延迟条目与其发生票据混淆），L1 从此以
rc=0 + 延迟销毁标记的形式滞留在堆上，其 2000 个元素槽的引用单位**永不释放**。

L1 的元素单位是真实引用：试探删除对每个环的判定（`[493VERDICT]` 全量打印）为
`rcSnap=2 internalIn=1 → mathDead=1`——环数学**正确**地把环识别为死岛；环仍然存活是因为记账列表
的滞留单位是真实外部持有（环的持有者 L1 未销毁），判定保守方向正确。而 L1 自身 rc=0、未被根命名
（模块变量持有的是 Object 包装层，包装层已销毁）、被延迟销毁标记挡在候选与孤岛集合之外
（种子循环 rc<=0 跳过；`kDestroyDeferredFlag` 使孤岛内含它时整岛保守丢弃），形成：

- L1 永不销毁 → 2000 个元素单位永不释放 → 环的 rc 永远多出真实外部边 → 环永不回收；
- 环不回收 → 触发环回收的候选压力持续存在，但不改变 L1 的状态 → 无自愈路径。

## 复现命令

```bash
cat > /tmp/x493d.al <<'EOF'
import gc
import time
function MakeClosureCycle() {
    box = [0]
    box.append(function() { return len(box) })
    return box
}
function Churn(n) {
    k = 0
    while k < n { t = {"a": k}; k += 1 }
    time.sleep(0.02)
}
batch = 0
found = void
while batch < 6 && found == void {
    kept = []
    ws = []
    i = 0
    while i < 2000 {
        b = MakeClosureCycle()
        kept.append(b)
        if i % 200 == 0 { ws.append(weakref(b)) }
        i += 1
    }
    b = void
    Churn(20000)
    kept = void
    r10 = 0
    while r10 < 10 { Churn(20000); r10 += 1 }
    j = 0
    while j < len(ws) {
        o = ws[j].get()
        if o != void { <: "batch " + str(batch) + " alive\n"; if found == void { found = o } }
        j += 1
    }
    batch += 1
}
EOF
AL_GC_MODE=cycle AL_GC_THRESHOLD=5000 output/bin/al /tmp/x493d.al
```

滞留为时序相关（健康批与滞留批交错）；本会话连续多次运行均复现"第 0 批健康、第 1 批滞留"。

## 根因方向

三处协作缺陷，需一并收口：

1. **延迟销毁条目与孤岛 swept 集的票据混淆**：`EndSweep` 的 drain 按 `sweptSet`（`sweepBuffer_`，
   本轮孤岛成员）跳过条目，但 `sweepBuffer_` 在孤岛被保守丢弃（unsafe）或本轮无孤岛的轮次里保留
   上一轮内容；一个 rc=0 的延迟销毁对象若地址与陈旧 swept 集成员重合（或本轮孤岛包含其包装层
   家族），其销毁被永久跳过且无重试路径。修复方向：drain 跳过 swept 成员时同步清理其延迟条目与
   标记，或延迟条目在 swept 跳过后重排队列。
2. **Object 包装层 + 原始容器数据双对象布局对试探删除不可见**：census 命名根持有的 Object 包装层，
   但其 listData/dictData/setData 数据子节点的持有边不进 rc 数学（`ResetDataChildGrace` 注释明言
   数据子节点带独立的 pending-pin 票据）；数据子节点作为"只被已销毁包装层的票据持有"的 rc=0 节点，
   种子循环与孤岛集合都收不进去。修复方向：试探删除的候选/种子准入与 census 覆盖面把包装层的
   数据子节点纳入（数据子节点的 pending 票据单位参与 rc 快照），或包装层销毁时同步释放数据子节点
   （取消 DeferDataChildRelease 的延后窗口）。
3. **rc=0 + kDestroyDeferredFlag 的节点无看护**：这类节点不在任何回收面里（种子 rc<=0 跳过、
   birth-pin 过滤、swept 跳过），一旦 drain 漏处理即永久滞留。修复方向：轮末对 rc=0 + 延迟销毁
   标记仍滞留的节点做一次兜底重排或计数告警（AL_GC_STATS 可观测）。

## 影响

- cycle 模式的泄漏判断不可复现：同形状批次的滞留比例随批次时序波动（0、5、6642、整批）。
- SPEC 17.2.3 "显式 collect 在任意模式下均可回收环"对滞留批不成立（滞留批对显式 collect 同样
  免疫——L1 的滞留单位不是环，collect 无法回收）。
- 滞留面随批次规模线性增长（记账列表的元素槽 + 全部环成员）。

## 关联

- #493（cycle 模式对容器-闭包环的定性）已按本单结论收口：试探删除的闭包边规则
  （callable 唯一持有 + upvalue 唯一持有时计内部边）实测正确，健康交错下整批回收；残留归属本单。
- #483（full 模式闭包环）修复面不受本单影响（full 模式无 DeferDataChildRelease 的该交错路径，
  守卫持续绿）。
