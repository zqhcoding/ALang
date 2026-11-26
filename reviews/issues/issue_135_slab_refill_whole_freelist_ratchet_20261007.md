# Issue #135 — [VM/GC 分配器] SlabAllocator Refill 整段搬运共享 freelist,M:N 运行时下 slab 页棘轮式增长

- **分类**: VM 内存(分配器饥饿 → 页高水棘轮,被 mem_suite ASan 判定捕获)
- **风险**: **高**(默认 AL_CO_MN=on 下，GC 压力型工作负载的 GC 堆驻留按 ~(N分配线程-1)×每 GC 轮需求永久增长。实测 coro_abandon 16s 内 +246MB。GC 正确性无恙，是纯驻留/吞吐问题)
- **日期**: 2026-10-07
- **状态**: resolved（2026-10-10 蓝军验收通过，refill-churn 守卫 + mem_suite 门禁 PASS。原记录：有界 refill 批次修复，Windows ASan 全套 29/29 验证通过)

## 现象(实测,Windows ASan 构建 + mem_suite ASan verdict-mode)

Windows 上首次以 ASan verdict-mode(`AL_GC_ALLOC_TRACE_MS` + GC 堆字节足迹
`SlabAllocator::ReservedBytes`)跑全套 mem_suite,4 个用例 FAIL_LEAK:

| 用例 | 信号(ALLOC_TRACE 尾段) |
|---|---|
| coro_abandon | 16.1s 内 GC 堆 3.8MB→252MB,线性增长,尾斜率 11477kB/s |
| coro_lifecycle | 448s 中 88% 时段始终 6912kB,末段(5 并发句柄阶段)+6MB 阶跃 |
| string_join | 63s 内 896kB→4224kB,~192kB(3 页)小步爬升 |
| exception_churn | 19s 内 576kB→2112kB,离散步进 |

非 ASan(macOS release)全套同代码为绿，RSS 判定在 macOS 上未暴露该问题。
Windows ASan 判定用的是 GC 堆字节足迹，直接暴露。

## 定位(AL_GC_STATS / [GCPAGES] 探针)

`AL_GC_THRESHOLD=5000 AL_GC_STATS=1` 直跑 coro_abandon,每个 GC 轮采样:

- **live 对象数始终很小**(22~264,frame=6~66,list=1~13)。GC 收集完全正常,
  被抛弃协程的 HeapFrame/List/字符串每轮都在被回收。
- **[GCPAGES] b96(96B 桶:List 88B/Dict 72B/短字符串)单调棘轮**:
  每轮 +20~25 页(682 槽/页),全程 6→3656 页(228MB),永不回落。
  其余桶(b768 内部缓冲等)到达高水后即稳。
- 同一用例加 `AL_CO_MN=0`(legacy 单执行器)对照:**b96=11 页恒定,
  slabPages=24 恒定**。同一份分配/释放序列,页数差 330 倍。

 ⇒ GC 无泄漏,是 slab 分配器在多线程分配 + 单线程清扫形态下**永不复用已释放槽位**。

## 根因

`SlabAllocator::Refill`(gc.h)在私有 cache 耗尽时把**整段共享 freelist**
(splice 到本线程 cache 并将 `b.freelist` 置空)。默认 M:N 运行时
(`AL_CO_MN` 默认 on)下 GC 统一经 safepoint(安全点)屏障:分配线程只发请求,
 清扫在屏障执行器上完成(`VM::HandleGcThreshold`,vm.cc)。于是:

1. 屏障清扫每轮 free ~5000 个 96B 槽(固定阈值)→ 清扫线程私有 cache 保
   留 128,余量进共享 freelist。
2. 多个 worker 并发分配。第一个耗尽私有 cache 的 worker Refill 时把共享
   freelist **整段**搬进自己的 cache。
3. 其余 worker 随后 Refill 时共享 freelist 必为空 → **永久 carve 新页**。
4. 第一名 worker 的 cache 每轮恰好耗尽(它搬走的量 ≈ 全局每轮需求),
   下轮继续整段搬走 ⇒ 其余 worker 每轮 carve 一次,棘轮斜率
   ≈ (N分配线程-1) × 每轮需求,与 live 集无关。

b64(小字符串)不棘轮:字符串由 RC(引用计数)即时释放,free 与 alloc 同线程,
私有 cache 直接复用,不经过共享 freelist。coro_lifecycle 末段阶跃
(5 并发协程句柄阶段才多 worker 同时分配)、string_join 的小步爬升、
exception_churn 的离散步进,都是同一机制在低并发/低需求下的温和形态。

## 修复

`Refill` 有界批次化(新增 `kRefillBatch = 64`):cache 空 Refill 只从共享
freelist 摘取至多 64 槽,余量留在共享 freelist 供其他分配线程。新页 carve
后整页入本线程 cache 的行为不变(新页本就是本线程按需申请的)。共享
freelist 分摊到并发分配者之间,棘轮斜率归零。refill 锁开销从每轮 1 次
变为每 ≤64 次分配 1 次(仅 cache 空时),远离热路径。

## 验证(Windows ASan)

- coro_abandon 直跑探针:修复后 [GCPAGES] 各桶高水后恒定(b96=11),
  slabPages=24,与 AL_CO_MN=0 对照一致;
- mem_suite 全套 29/29 PASS(4 个原 FAIL_LEAK 全部转绿);
- Release 全量构建 + 全套测试回归通过(修复也随增量构建编译验证)。

## 复现

```bat
:: Windows ASan 构建(build.ps1 -A)。默认 M:N 运行时:
set AL_GC_THRESHOLD=5000&& set AL_GC_STATS=1&& set ASAN_OPTIONS=quarantine_size_mb=32&& output\bin\al.exe tests\gc\mem_suite\src\mem_coro_abandon.al 2>err.txt
:: 观察 err.txt 中 [GCPAGES] b96 每 GC 轮 +20~25 页棘轮、live 恒小;
:: 追加 set AL_CO_MN=0&& 同跑即恒定(对照)。
:: 套件级:tests\gc\mem_suite\run.ps1(ASan 构建下自动 verdict-mode=asan)。
```
