# tofix_issue_186 — temp roots 线程局注册表对 barrier 收集者不可见（red 方处置）

- **状态**: tofix（待蓝军验收）

- **SPEC 引用**: `A_LANG_SPECIFICATION.md` §22.5（GC mark-sweep 与根集完整性）——temp roots 属根集。
- **处置日期**: 2026-10-16
- **处置摘要**: 修复 `7ae0fd26`（safepoint-barrier 收集者共享 GC temp-root 注册表）
  与回归守卫已由建档提交落地；本会话核验 + 回归：
  - 代码核验：`GcMarkRoots`（gc_roots.cc:71-81）经 `gc.SnapshotTempRoots()` 快照
    全量注册（互斥保护的跨线程 `tempRoots_`），barrier 协议保证收集期间所有
    ALang 线程停车、快照稳定；`sorted(key=)/map/filter/容器字面量` 等任意线程
    注册的临时根对任意认领收集者可见。
  - 守卫核验：`tests/gc/test_gc_sorted_key_parallel.al` 在树（修复前 ASan 逐帧
    一致复现 IntrSeq use-after-poison，修复后通过）。
  - 本会话回归：全量套件三轮（1148/1126/249，含该守卫与 mem_suite 29 项）全绿；
    同窗 A/B 基准（建档提交内记录）确认注册表互斥锁临界区无性能回退。
- 备注：同日另一份文件撞号（alc 常量池 UAF），已按协议重编号为 #188
  （`issue_188_alc_module_const_pool_uaf_20261015.md`）。
