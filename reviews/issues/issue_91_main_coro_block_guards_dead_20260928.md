# Issue #91 — [协程/高] "would block the main coroutine" 守卫全部失效：主协程争锁等场景静默永久死锁

- **分类**: 协程运行时（M:N 并行运行时 / 调度守卫）
- **风险**: **高**（SPEC 明文要求的 RuntimeError 不抛；用户代码永久挂死且无诊断输出）
- **日期**: 2026-09-28
- **状态**: resolved（2026-09-29 蓝军验收通过，证据见 stage75_coro_report.md §9）

## 现象与根因

四处"主协程阻塞保护"守卫全部以 `self == nullptr` 为触发条件，但当前架构下
**主协程本身就是一个 HeapFrame**（`mainCoro_`，vm.cc:6767-6778 "main code runs as a
HeapFrame (coroutine) via RunCoroUntilDone"），`E().currentCoro_` 在任何 ALang 代码
执行点都非空——四条守卫是死代码：

| 守卫 | 位置 | 预期（SPEC/实现意图） | 实际 |
|---|---|---|---|
| mutex lock 争用 | `vm.cc:4620-4623` | **SPEC 13.13.1 明文**：主协程调用且会阻塞 → RuntimeError | 主协程永久停车（实测 60s+ 不退出） |
| channel send 缓冲满 | `vm.cc:4041-4044` | RuntimeError | 永久停车（有接收者时属合法双模式，无接收者时死锁） |
| channel recv 空 | `vm.cc:4187-4190` | RuntimeError | 同上 |
| channelSelect 无就绪 | `vm.cc:4490-4493` | RuntimeError | 同上 |

复现（mutex，实测挂死）：

```al
mm2 = mutex()
mm2.lock()
b = co Blocker(mm2)      # 子协程停车等锁
time.sleep(0.02)
mm2.lock()               # 主协程争用 → 应抛 RuntimeError，实际永久死锁
```

复现（channel，实测挂死）：`channel(0)` 无任何其他协程时主协程 `recv()`。

## 影响分析

- mutex 场景是**无条件 SPEC 违反**（13.13.1 括号语义明确）。
- channel/select 场景的"主协程等待"本身是 §13.7 双模式合法语义（有唤醒者时必须允许）；
  缺的是**无唤醒者时的死锁检测**（Go 的 `fatal error: all goroutines are asleep - deadlock!`）。
  当前默认 watchdog 也不覆盖全睡死锁（实测挂死进程无任何输出）。
- 修复方向（供红队参考）：mutex 按 SPEC 改为 `self == mainCoro_` 判定；channel/select
  家族实现 all-asleep 死锁检测（调度器无就绪协程 && 无 pending I/O && 全部 WAITING → fatal），
  或至少接入 watchdog 心跳。

## 复现测试

`tests/coroutine/test_audit_mutex_atomic.al`（合规侧守卫已落盘，主协程争用段因挂死不可入套件）；
探针 `/tmp/opencode/probe_deadlock_recv.al`（channel 版，4s 不退出）。
