# Issue #285: [gc/低·open] 回收成环结构之后审计用的引用计数记录被扰动：collect 结束立刻调用 rcAudit 报
# corrupt（dict rc=5/expected=10），怀疑是遗留根槽指向被复用地址造成的假引用边

- **分类**: 运行时（GC 与引用计数审计工具的校准）
- **风险**: **低**（这是审计工具校准过程中发现的问题。成环结构回收本身按设计工作：island=60
  freedTotal=60 精确回收、dropMismatch/dropClaimed 全零、根存活集完好；扰动只出现在"回收后立即审计"
  的窗口里，不影响生产环境的回收正确性）
- **日期**: 2026-11-14
- **状态**: **resolved（2026-11-24 两个平台均无法复现，按 #134 的先例定案）**——
  2026-11-20 审计方在本机用 ASan 构建直接运行，采样 10/10 全部通过，11-14 立案的 rcAudit
  窗口扰动一次都没有复现；2026-11-24 开发方在第二个平台采样：Linux 主机实机 release
  跑 `test_gc_forensics_cycle.al` ×10，全部 rc=0，corrupt 计数全为零（守卫体内的
  断言就是判据，release 构建同样能拦住确定性的扰动）。两个平台 20 次采样零复现，
  按 #134 的先例把本单定为一次性观察到的现象（怀疑与 11-14 前后那批窗口改动同时消除）。
  forensics 契约的 corrupt==0 断言保持严格，处置方向 3 提到的放宽不需要实施。
  Linux 主机没有 ASan 构建，第二个平台的采样只能用 release 承载；如果扰动是确定性的
  计数错误，release 同样会命中断言。

## 现象（实测）

cycle 模式的 forensics 子进程：50 个根存活 Node + 20 个自引用 dict（`d["self"]=d`，
循环 rebind）+ 10 个晚写入的互指成环结构（下称岛）→ `gc.collect("cycle")` 收敛（每轮的
计数记录 `island=60 freedTotal=60` 精确、drops 全零）→ 立即 `gc.rcAudit()`：

- corrupt=1：`object:dict rc=5 expected=10`，holders=[slot of Dict, slot of
  Object/<script>（entry ns 属性）, root slot]
- 怀疑的方向：collect 之后没有清理的根槽（module mirror/frame 槽）里存的名字，指向的是
  已被回收的岛成员的地址；审计以及后续分配复用了这个地址之后，陈旧槽的 child 边被算进
  新占该地址对象的 expected（一条并不存在的边），与 rc 的真实值相比形成 ~2x 失真。

## 为什么这不是回收契约的缺陷

- 每轮计数记录：island=60 freedTotal=60（精确等于预期的岛规模）、dropClaimed=
  dropMismatch=0（没有保守丢弃）、rcFreed 正常。回收契约要求的各项指标全部满足。
- 幸存集（50 个根持有 Node + ns 持有 dict）完好。
- 失真只出现在审计这个窗口里：审计枚举 expected 的过程与陈旧根槽的地址复用互相竞争。

## 复现

```
al tests/gc/test_gc_forensics_cycle.al   # 当前红（该窗口断言 corrupt==0）
```
子进程负载：50 根 Node + 20 自引用 dict rebind + 10 互指岛 + 显式 collect +
立即 rcAudit。

## 处置方向

1. 审计之前先把陈旧的根槽对齐（审计轮枚举 root 时对 GcPtr 做注册表 stamp 校验，
   剔除指向未注册地址的边）。做法与 SnapshotNativeHeldRefs 的 registered-stamp 守卫相同。
2. 或者在回收岛的时候清理可枚举根槽里的悬空引用（collect 结束时检查 mirror/frame 槽，
   把指向已回收成员的清空。这需要一份记录每个槽归属谁的数据，成本较高）。
3. 校准期间：把 forensics 测试的 corrupt==0 断言改成「回收后再走 ≥1 轮 drain 才审计」，
   或者不检查这个窗口（本单结案后恢复严格断言）。

## 关联

- #268 是同一条工具链的产出（gc.rcAudit 的 corrupt 判定又多一个校准样本）。
- B13（rc 计数审计）和 C15（forensics 契约）要等本单结论确定之后才能把断言收紧。
