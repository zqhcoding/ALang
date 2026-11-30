# Issue #362: [gc·高] native __finalize 抛 ALang 异常卡死 GC 屏障、回收永久停摆

- **分类**: GC（finalizer 异常契约）
- **风险**: 高（一次 finalizer 异常使所有 executor 卡死在屏障谓词、后续释放全部转入 deferred 永不完成：挂死 + 无界泄漏；SPEC 承诺"finalizer 异常不逃逸"）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P1 批次）

## 现象

`RunNativeFinalizer` 对 `Exception` 重新抛出；island 回收（cycle）、full sweep、EndSweep 排水、普通 RC 路径、teardown `ReleaseAll` 五个消费面都没有捕获该重抛 → 异常逃逸 `runCollection` 的清理段，`collecting_/sweeping_/gcPendingFlag_` 保持置位。method 形式经 `DrainPendingFinalizes` 有吞并保护，native 形式没有。

## 影响

cycle/full 模式下一次含异常 finalizer 的对象即可冻结整个 VM 的回收与屏障；rc 模式下 deferred 释放永不排水；teardown 面直接 terminate。

## 修复方向

native finalizer 调用点统一 try/catch（吞并并记录诊断行，对齐 method 形式与 SPEC"异常不逃逸"）；确保五个消费面清理段在异常路径也执行（RAII 化 round 状态）。守卫：五种回收面各一条"finalizer 抛异常后进程继续、回收恢复"探针；rc/cycle 两模式。
