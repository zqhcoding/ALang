# Issue #362: [gc·高] native __finalize 抛 ALang 异常卡死 GC 屏障、回收永久停摆

- **分类**: GC（finalizer 异常契约）
- **风险**: 高（一次 finalizer 异常使所有 executor 卡死在屏障谓词、后续释放全部转入 deferred 永不完成：挂死 + 无界泄漏；SPEC 承诺"finalizer 异常不逃逸"）
- **状态**: resolved（2026-11-30，本提交）：`RunNativeFinalizer` 对 `Exception` 改为吞并并输出诊断行（对齐 method 形式与 SPEC"异常不逃逸"），五个消费面（island 回收、full sweep、EndSweep 排水、RC 路径、teardown）共用该派发点，一处修复全覆盖；runCollection 轮体追加 try/catch 防御——异常逃逸时 EndSweep 并复位 collecting_/gcRequested_/gcPendingFlag_/quorumReached_ 后再传播（defense in depth）。
- **证据**: A/B——修复前守卫在 `holder.obj = void` 处收到逃逸的 `RuntimeError: finalizer exploded`（脚本被 GC 内部路径的异常中止，违反 SPEC）；修复后 tests/native_module/test_native_finalize_throw.al 过：rc 路径与显式 full 轮两条腿各产出一条 `[FATAL] native finalizer failed: finalizer exploded` 诊断，脚本继续、后续 collect 正常、循环求值正确。焦点回归 --only native_module,gc 七轮全 PASS。
- **日期**: 2026-11-30

## 现象

`RunNativeFinalizer` 对 `Exception` 重新抛出；island 回收（cycle）、full sweep、EndSweep 排水、普通 RC 路径、teardown `ReleaseAll` 五个消费面都没有捕获该重抛 → 异常逃逸 `runCollection` 的清理段，`collecting_/sweeping_/gcPendingFlag_` 保持置位。method 形式经 `DrainPendingFinalizes` 有吞并保护，native 形式没有。

## 影响

cycle/full 模式下一次含异常 finalizer 的对象即可冻结整个 VM 的回收与屏障；rc 模式下 deferred 释放永不排水；teardown 面直接 terminate。

## 修复方向

native finalizer 调用点统一 try/catch（吞并并记录诊断行，对齐 method 形式与 SPEC"异常不逃逸"）；确保五个消费面清理段在异常路径也执行（RAII 化 round 状态）。守卫：五种回收面各一条"finalizer 抛异常后进程继续、回收恢复"探针；rc/cycle 两模式。
