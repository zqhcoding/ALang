# Issue #107 — [协程/高·既有] stress 调度下 park-registry 双协程 ping-pong 触发 double-run 守卫

- **分类**: 协程运行时（M:N 调度器 / 所有权 CAS）
- **风险**: **高**（double-run 守卫命中 = 两个 runner 同时持有同一帧的栈，进程 SIGABRT；stress 下确定性复现）
- **日期**: 2026-09-28
- **状态**: resolved（2026-10-01 修复闭环，`tofix_issue_107_resolved.md`；根因=入队路径缺失 parkTeardown/deferredWake 握手，与 #114 同族）

## 复现

`AL_CO_SCHED_STRESS=on timeout 60 output/bin/al tests/coroutine/test_park_registry_dedup.al`
→ 3/3 SIGABRT（不开 stress 时 0/8 失败，必须借助 stress 放大（Amplifier）才能复现）。

## 守卫转储

```
RunCoroSlice: double-run detected hf=0x... id=2 state=2(SUSPENDED) stack=32 depth=2
  lastRunner=0 schedOwned=1 entryThreadPar=1
```

第二 runner 进入时：帧 SUSPENDED、stack 已换出（32 槽 vs depth=2）→ 首个 runner
还持着栈未归还。所有权 CAS（READY/SUSPENDED → RUNNING）理应阻止第二 runner——
绕过路径候选：
1. `E().currentCoro_ == hf && state == CORO_RUNNING` 的同帧嵌套豁免被
   c4897bb1 的 currentCoro_ 恢复语义改变（嵌套切片返回后 currentCoro_ 指向
   观察者而非 null，豁免判定可能误命中/漏命中）；
2. channel 会合交接（send→recv 直接 CoroUnblock）与 worker pop 的竞态窗口。

## 复现测试

`tests/coroutine/test_park_registry_dedup.al`（2M 会合 ping-pong）。
