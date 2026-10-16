# 186 — [vm/gc] temp roots 线程局注册表对 barrier 收集者不可见：sorted(key=...) 结果列表被跨线程回收（use-after-poison）

- **问题编号**: 186
- **问题分类**: VM GC（临时根可见性）× M:N safepoint barrier（收集者线程与注册线程解耦）
- **风险等级**: 高（任意"临时根 + 用户回调"路径——sorted(key)/map/filter/any/all、容器字面量构造——在并行模式下都可能被收集者扫掉持有者脚下的对象；下游 FA 随机崩溃即此形态）
- **日期**: 2026-10-15
- **状态**: tofix（2026-10-16 red 方核验归档：修复 `7ae0fd26` + 守卫
  `tests/gc/test_gc_sorted_key_parallel.al` 均在树；本会话全量套件三轮
  1148/1126/249 全绿含本守卫。详见 `tofix_issue_186.md`，待蓝军验收）
- **发现路径**: 下游 FA（FreeAccess）会话崩溃，ASan 日志由下游留存（原始文件不入树），本工单内联提炼决定性证据

## 现象（实测证据）

1. 下游 FA 会话 ASan 中止（日志在下游 checkout，签名如下）：

   ```
   ERROR: AddressSanitizer: use-after-poison ... READ of size 8 ... thread T0
   #0 std::vector<lang::vm::Slot, lang::vm::SlabAlloc<lang::vm::Slot>>::size() const (stl_vector.h:990)
   #1 lang::vm::VM::IntrSeq(...) lang/c/vm/core/intrinsics.cc:2409
   #2 lang::vm::VM::InstCallIntrin(long) intrinsics.cc:445
   #3 lang::vm::VM::RunCoroSlice(...) ... #4 RunCoroUntilDone ... #6 VM::Run ... #7 main
   Address ... is a wild pointer inside of access range of size 8.
   ```

   读的是 `sorted()` 带 key 路径里 `sortedData->elements`（新建 List 的成员向量对象头，
   位于 GC slab 槽内）；slab 槽已被 mem-debug 层毒化 = List 已被 sweep 回收，而
   `IntrSeq` 的 C++ 局部指针仍在使用它。

2. 树内复现（`tests/gc/test_gc_sorted_key_parallel.al`，churn 协程持续制造 GC 请求 +
   `AL_GC_THRESHOLD=1`）：修复前代码 ASan 构建直接命中**逐帧一致**的同一栈
   （`IntrSeq:2409` ← `InstCallIntrin:445` ← `RunCoroSlice`），稳定复现；修复后 4/4
   通过（默认单轮 ×3 + `AL_CO_SCHED_STRESS=on` ×1）。

## 根因方向

三个事实叠加：

1. `HandleGcThreshold` 在有调度器时从不就地收集，只置 `gcRequested_`；真正的收集
   只发生在 safepoint barrier，由**最后到齐的 executor**（或 quorum handoff 认领者）执行。
2. `CallFunctionAndReturn` 嵌套执行循环的 cadence gate（eval.cc:274）会让 executor
   线程在原生回调**中途**到达 barrier 并停车（`sorted(key=f)` 的 f 就走这条路径）。
3. 临时根注册表 `t_tempRoots` 是 **thread_local**（gc.h），`GcMarkRoots` 只读收集者
   自己线程的列表。

于是：T0 在 `sorted()` 循环里把 `sortedObj`（连带 `sortedData`）注册进 T0 的 temp
roots，随后在 key 回调中于 cadence gate 停车；某 worker 最后到齐成为收集者，它看不到
T0 的注册——`sortedObj`/`sortedData` 判不可达被 sweep，T0 苏醒后继续读
`sortedData->elements` 即 use-after-poison。池线程回调里构造容器字面量同样暴露于此
窗口（池线程必须到 barrier，其 temp roots 对 executor 收集者同样不可见）。

修复：注册表改为**跨线程共享**（互斥锁保护 `tempRoots_`），`GcMarkRoots` 通过
`SnapshotTempRoots()` 快照全量注册——barrier 协议保证收集期间所有 ALang 线程已停车，
快照稳定；任意 executor 认领收集都能看到其它线程的临时根。

## 验证

- 回归用例 `tests/gc/test_gc_sorted_key_parallel.al`（修复前必崩、修复后通过）。
- 全量套件（release，含 C++ UT / mem suite / SPEC / 三轮调度模式）：1147+1125+249 全过。
- 同窗口 A/B 基准（stash 修复重建对比，6 个容器/GC 热行 ×2）：修复侧 4 行更快
  （-9%~-21%）、其余行差值 ±10% 在该机噪声带内，无回退（注册表互斥锁临界区极小、
  单线程基准下无竞争）。

## 复现命令

```bash
cd <alang-checkout>
# 树内复现（修复前 ASan 构建；AL_GC_THRESHOLD=1 来自 .env）：
output/bin/al tests/gc/test_gc_sorted_key_parallel.al
# → use-after-poison @ IntrSeq intrinsics.cc:2409（与下游 FA 日志同栈）

# 下游原始形态（FA 会话负载）：日志留存于下游 checkout 的 error.log，不入树。
```
