# Issue #285 — [gc/低·open] 岛回收后的审计账本扰动：collect 后立即 rcAudit 报
# corrupt（dict rc=5/expected=10），疑似陈旧根槽命名复用地址的幻影边

- **分类**: 运行时（GC × 记账审计工具校准）
- **风险**: **低**（审计工具的校准发现——岛回收契约本身按设计工作：island=60
  freedTotal=60 精确回收、dropMismatch/dropClaimed 全零、根存活集完好；扰动
  只出现在"回收后立即审计"的窗口，不影响生产回收正确性）
- **日期**: 2026-11-14
- **状态**: open（forensics 契约测试首轮暴露；疑似面已定位到框定级）

## 现象（实测）

cycle 模式 forensics 子进程：50 根存活 Node + 20 个自引用 dict（`d["self"]=d`，
循环 rebind）+ 10 个晚写互指岛 → `gc.collect("cycle")` 收敛（round 账本
`island=60 freedTotal=60` 精确、drops 全零）→ 立即 `gc.rcAudit()`：

- corrupt=1：`object:dict rc=5 expected=10`，holders=[slot of Dict, slot of
  Object/<script>（entry ns 属性）, root slot]
- 疑似面：**collect 后未清的根槽（module mirror/frame 槽）命名已回收岛成员的
  地址**；审计与后续分配复用该地址后，陈旧槽的 child 边被计入新占主的
  expected（幻影边），恰与 rc 的真实单位形成 ~2x 失真。

## 为什么不是回收契约缺陷

- round 账本：island=60 freedTotal=60（精确等于预期岛规模）、dropClaimed=
  dropMismatch=0（无保守丢弃）、rcFreed 正常——回收契约面全绿。
- 幸存集（50 个根持有 Node + ns 持有 dict）完好。
- 失真仅在审计窗口出现：审计的 expected 枚举与陈旧根槽的地址复用竞争。

## 复现

```
al tests/gc/test_gc_forensics_cycle.al   # 当前红（该窗口断言 corrupt==0）
```
子进程负载：50 根 Node + 20 自引用 dict rebind + 10 互指岛 + 显式 collect +
立即 rcAudit。

## 处置方向

1. 审计前 reconcile 陈旧根槽（审计轮的 root 枚举对 GcPtr 做注册表 stamp 校验，
   剔除未注册地址的边）——与 SnapshotNativeHeldRefs 的 registered-stamp 守卫
   同型。
2. 或岛回收时清理可枚举根槽中的悬空引用（collect 尾部对 mirror/frame 槽做
   指向已回收成员的清空——需要槽归属账本，成本高）。
3. 校准期间：forensics 测试的 corrupt==0 断言改为「回收后 ≥1 轮 drain 再审计」
   或剔除该窗口（本单闭环后恢复严格）。

## 关联

- #268 同族工具链产出（gc.rcAudit 的 corrupt 面又一个校准样本）。
- B13（rc 记账审计）/ C15（forensics 契约）依赖本单收敛后收紧严格断言。
