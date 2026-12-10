# Issue #394: [coro·中] 生成器并发 next() 无重入门（重复产出/忙旋）；yield 挂起档 cancel 延迟 2s

- **分类**: coroutine（生成器与取消）
- **风险**: 中（并行消费同一生成器得到重复值；SPEC 承诺取消延迟 ≤1 slice 实测最长 2s）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-10，修复提交 `31b981f4b`，生成器与取消守卫通过）。

## 现象

1. 生成器步进驱动无"正在执行"守卫：并行下败者 CAS 抢占失败后忙旋至 generatorYielded 翻转，而胜者产出前败者可能已把标志清 false（顺序交错）→ 双方拿到同一个值、生成器每对调用只前进一次；无 Python 式 "generator already executing" 错误。
2. `cancel()` 只 force-wake CORO_WAITING；SUSPENDED（yield 挂起档）受 `kYieldParkFreezeMs = 2000` 冻结阀门控，取消注入要等阀门到期（并行模式 worker 无条件重排不受影响）：SPEC §14 承诺取消延迟不超过一个 slice。

## 修复方向

生成器加执行中标志（重入抛错，对齐 Python 语义）；yield 挂起档取消注入旁路冻结阀（或 cancel 主动唤醒）。守卫：并行双消费者断言无重复值（或重入错误）、`c.cancel()` 后 wait 延迟断言 ≤ 数个 slice。
