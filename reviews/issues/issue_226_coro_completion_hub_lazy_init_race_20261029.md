# Issue #226: [模块 time/common] CoroCompletionHub 懒初始化无同步：M:N 并发 time.sleep 竞争 mode_ 与函数指针（Tsan 实证，存在野指针调用风险）

- **分类**: 原生模块（coro 完成中枢 × time.sleep）/ M:N 并发
- **风险**: **高**（不止是干扰信息：T3 可读到 `mode_ == kModeEventLoop` 而函数指针字段处于半写入态。`AddTimer` 会经未初始化的 `addTimerFn_`/`getLoopFn_` 野指针调用；两个以上协程并发 sleep 的 M:N 应用即可命中）
- **日期**: 2026-10-29（审计方 TSan 验收腿发现）
- **状态**: resolved（2026-10-30 审计方验收通过：修复 `d65e28a0` initMutex_ 双检锁 + 指针写先于 mode_；状态行 2026-11-16 审计对齐）
- **关联**: #213（本单验收时新出：#213 所修的探针读与 marked 位两个问题，在 HEAD 九轮判据中零出现；本族是交织批次 `5924e064` 的 coro 完成中枢引入的新问题）；#208 同域（CoroUnblock 通道）

## 观测行为（实测，Ubuntu 主机 Linux TSan 构建，HEAD `06122eb8`，TSAN_OPTIONS=halt_on_error=0）

九轮协议（3 测试 × 3 轮）：

| 测试 | 报告 |
|---|---|
| test_co_mn_chaos | 轮1 = 0；轮2/3 = **3 报告（rc=66）** |
| test_co_park_registry_dedup | 0 / 0 / 0 |
| test_co_wait_chain_native_stack | 0 / 0 / 0 |

全部 3 份报告同属本族，没有 #213 的探针帧报告：

```
SUMMARY: data race coro_completion.cc:86 in CoroCompletionHub::AddTimer
SUMMARY: data race coro_completion.cc:24 in CoroCompletionHub::Initialize
  Read of size 8 ... by T3:
    #0 CoroCompletionHub::AddTimer (coro_completion.cc:86)
    #1 TimeSleep (time_adapter.cc:171)
  Previous write of size 8 ... by T6:
    #0 CoroCompletionHub::Initialize (coro_completion.cc:32/34)
    #1 TimeSleep (time_adapter.cc:167)
```

## 根因（静态实证）

`TimeSleep`（time_adapter.cc:167/171）在任意 worker 线程上无锁调用：

1. `Initialize(api)`（coro_completion.cc:22-40）：裸读 `mode_ != kModeUninitialized`
   即早退，否则写 6 个函数指针字段 + `mode_ = kModeEventLoop`。全部无同步；
2. `IsEventLoopMode()` / `AddTimer`（:86）裸读同一组字段。

`CoroCompletionHub::mode_`（coro_completion.h:61）为裸枚举成员。两个 M:N worker
并发 sleep 时，T6 处于 Initialize 写序列中段、T3 已读到 `kModeEventLoop`
（枚举写在指针之后），T3 因此经半初始化态的函数指针发起调用。

## 修复方向

单次初始化需同步：`std::call_once` / 双检锁（mode_ → atomic enum + acquire/
release 搭配指针字段的发布序），或模块加载期一次性预初始化（Initialize 移出
首次 sleep 竞争窗口）。6 个函数指针字段与 mode_ 的发布序需一并覆盖。

## 复现命令

```
# Ubuntu 主机 Linux TSan 构建（bash build.sh -T），TSAN_OPTIONS="halt_on_error=0"
./output/bin/al tests/coroutine/test_co_mn_chaos.al   # 负载相关，多跑数轮
```
