# O-1 — DeferSweepFinalize 原生复活分支漏清 kWeakDyingFlag

- **类别**: 观察项（`reviews/audit_report_20261219.md` §7 O-1），#515 修复家族的代码对称面
- **日期**: 2026-12-20
- **状态**: tofix（开发方修复，待审计方验收）

## 根因（代码对称性成立）

`DeferSweepFinalize` 的原生分支（attrs 持 `__finalize` 为 SlotNativeFunc 的对象——
宿主/嵌入注册的原生析构器）：`RunNativeFinalizer` 复活对象（rc > 0）时清除死伙伴槽并
取消销毁，但**不清** `kWeakDyingFlag`——该旗标在销毁被 claim-defer 时置位
（`GcUnrefImpl` 的延迟销毁路径）。旗标滞留使复活对象之后的新弱引用 upgrade 全部拒绝。
同族另两条复活路径均已清旗：`FinalizeOrDefer` 内联腿（gc_destroy.cc 复活分支）与
finalize 队列排空腿（`DrainPendingFinalizes` 的复活分支）。本分支是唯一漏清点。

## 修复

`gc_destroy.cc` `DeferSweepFinalize` 原生复活分支补
`sweepGrace.fetch_and(~kWeakDyingFlag)`（与内联腿/排空腿同语义：旧弱引用保持已清除，
新弱引用正常 upgrade）。

## 守卫

`tests/gc/test_gc_native_finalize_revive_weak.al`（新增，绿色回归钉）：ALang 可见契约
——方法形 `__finalize` 复活对象后，新弱引用 upgrade 正常落地、旧弱引用保持已清除、
复活对象属性完好。**钉不区分修复前后**：原生分支的 `SlotNativeFunc` 形态只能由宿主/
嵌入注册（ALang 面无法构造触发该分支的对象），方法形路径走 finalize 队列（已在 #515
批次清旗）。修复为代码对称性修正（审计方 O-1 的原始定性），ALang 面契约由绿色钉
回归保护；宿主面的直接验证需宿主探针会话。

## 验证记录（macOS arm64，release 构建，2026-12-20）

- 守卫 PASS（修复前后同绿，原因见上）；gc 类目聚焦套件 `--fresh` 六轮除
  `test_gc_walk_churn_retention.al`（#529 open 红守卫）外全绿。

## 平台维度（2026-12-20，Windows 实机轮）

Windows 主机（MSVC x64，bundle b3）守卫直跑：`test_gc_native_finalize_revive_weak.al`
PASS；#442 的复活契约守卫（relaxed 断言）同轮 PASS。
