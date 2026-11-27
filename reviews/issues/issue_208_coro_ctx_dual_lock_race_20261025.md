#208 — [scheduler/高] coroNativeContext 对的双锁不配对竞态（Linux TSan 实证）：CoroUnblock 的 unwrap 在 parkedCorosMutex_ 下 delete，teardown staged-wake 重放在 earlyWakeMutex_ 下解引用同一 entry

- **类别**：M:N 调度器（等待槽所有权 × 双互斥锁纪律）
- **风险**：**高**（use-after-free 读窗：worker 侧对已 delete 的 `CoroNativeContextEntry`
  解引用取 `->ctx`，读到悬垂指针后与 staged wake 配对——最坏取错唤醒上下文或
  踩 freed 内存；TSan 2 警告实证，Linux x86_64 首捕）
- **日期**：2026-10-25
- **状态**: resolved（2026-10-27 审计方验收通过：Linux TSan ×9 报告零命中；状态行 2026-11-16 审计对齐）

## 观测行为（实测，Linux x86_64 TSan 全量插桩，HEAD 712e937a 代码面）

`AL_GC_THRESHOLD=1000 output/bin/al tests/coroutine/test_co_mn_chaos.al`（TSan 构建）：
测试逻辑 PASS（counters/faults 断言全过），TSan 报 **2 条同形 data race**，
rc=66（TSan 默认告警退出码）。竞态双端：

**写端**（main 线程，持 M0=parkedCorosMutex_）——timer 到期回调 → ApiCoroUnblock →
`VM::CoroUnblock`（lang/c/vm/core/coro/park.cc:186-193）：

```cpp
std::lock_guard<std::mutex> parkLock(parkedCorosMutex_);   // M0
if (hf->coroNativeContextWrapped.load() && hf->coroNativeContext.load() != nullptr) {
  auto *entry = static_cast<CoroNativeContextEntry *>(hf->coroNativeContext.load());
  delete entry;                                  // ← park.cc:192（写/释放端）
  hf->coroNativeContextWrapped.store(false, std::memory_order_relaxed);
}
hf->coroNativeContext.store(io_context, std::memory_order_relaxed);
```

**读端**（worker T7/T12，持 M1=earlyWakeMutex_）——切片尾 teardown 的 staged-wake
重放（lang/c/vm/core/coro/slice.cc:1600-1608）：

```cpp
std::lock_guard<std::mutex> lk(earlyWakeMutex_);           // M1（≠ M0！）
void *pendingCtx = hf->coroNativeContext.load();
if (pendingCtx != nullptr && hf->coroNativeContextWrapped.load()) {
  pendingCtx = static_cast<CoroNativeContextEntry *>(pendingCtx)->ctx;  // ← slice.cc:1608 解引用
}
```

同一对字段（`coroNativeContext`/`coroNativeContextWrapped`）与 entry 生命周期被
**两把不同的互斥锁**护卫；CoroUnblock 的注释明言契约「WakeCorosParkedOn reads
(wrapped, coroNativeContext / entry->ctx) pairs **under the same lock**」——重放
读者违反了该契约。

## 时间线定位（为何 macOS TSan 矩阵未见）

- tofix_137 的 macOS TSan 矩阵（2026-10-16，`ad1d86bc` 批次）跑 mn_chaos 0 race——
  当时 slice.cc 的 staged-wake 重放读者尚不存在或未达此形态（`a024375a` 2026-10-20
  停车展开、`7a38e9fa` 2026-10-24 deferredWake 均晚于该矩阵）。
- Linux 16 核时序使 timer 回调（main）与 worker 切片尾 teardown 的窗口重叠，
  这一竞态首次暴露。

## 危害推演

worker 解引用已释放的 entry：读出无效的 `->ctx`，结果是与 `earlyWakes_` 中该 hf 的暂存
wake 错配（取错上下文唤醒），或者成为一次纯 UAF 读（数据依赖后续解引用时可升级为 SEGV）。
`ad1d86bc` 对等待槽的原子化只覆盖了字段读取不被撕裂这一点，**生命周期仍依赖
parkedCorosMutex_ 的独占**，而重放读者绕开了这把锁。

## 修复方向（开发方参考）

- 重放读者改在 `earlyWakeMutex_` 内只做**快照**（读 wrapped/裸指针标记），对
  entry 的 `->ctx` 解引用移入 `parkedCorosMutex_` 临界区（锁序：earlyWake →
  parkedCoros 与既有「parkedCoros 为叶锁」约定相容）；
- 或 CoroUnblock 的 unwrap/delete 改在 `earlyWakeMutex_` 下执行（统一到读者锁）；
- 修复判据：Linux TSan 全量插桩 mn_chaos ×3 + park_registry_dedup ×3 +
  wait_chain ×3 全 0 race；test_co_mn_chaos rc=0。

## SPEC 引用

- `A_LANG_SPECIFICATION.md` §21.6（所有权/生命周期三条消化路径——entry 的
  delete 端与读端必须同一把锁或等效串行化）、§13.3（停车/唤醒协议）

## 源码证据

- `lang/c/vm/core/coro/park.cc:186-193`（M0 写/释放端 + 契约注释）
- `lang/c/vm/core/coro/slice.cc:1600-1608`（M1 读/解引用端）

## 复现

```bash
# Linux x86_64，TSan 全量插桩构建（见 docs/agents/tsan.md 或 build.sh -T）：
AL_GC_THRESHOLD=1000 output/bin/al tests/coroutine/test_co_mn_chaos.al
# TSAN_OPTIONS 默认 exitcode=66 → rc=66 + 2 warnings
```

## 关联

- #137（本单为其 Linux TSan 验收矩阵的副产物；#137 自身的矩阵项——n=1×8 /
  churn×3 / safepoint_pool UT 五探针——全部 0 race，其验收不受本单阻塞）
- #200/#207（deferredWake/停车展开同域；修复时宜与 #207 的轮询定时器面一并排查）
