# tofix_issue_213: GC 引用操作与 slab 死引用金丝雀的数据竞争一组缺陷（TSan 判据）

- **状态**: tofix（开发方修复已提交进仓库，待验收）
- **登记日期**: 2026-10-27
- **关联**: #207（EndSweep 排水 UAP 一组缺陷，三个方面已全部完成）；#208（本单登记前已验收，其涉及的现象在本单 TSan 矩阵中零出现）

## TSan 基线对照（单据要求的修复前置）

Linux x86_64 9800X3D，TSan 构建（gcc，`TSAN_OPTIONS=halt_on_error=0`），
基线 090146ee（审计方上轮验收基线）三测试 ×1 轮：

| 测试 | 090146ee 实测 | 审计方 HEAD 9a275a52 轮均值 |
|---|---|---|
| test_co_mn_chaos.al | 15 | 10-15 |
| test_co_park_registry_dedup.al | 10 | 9 |
| test_co_wait_chain_native_stack.al | 2 | 3 |

边界结论：整族都是既有缺陷。基线计数与审计方 HEAD 轮均值同量级、同一族，
不是开发方 19 笔提交引入的。

按栈帧聚类（基线日志全量 27 份报告归并）：

1. **DeadRefCanaryHitFast 探针**（gc.h:689 直读，以及作为另一方出现在 fetch_or 报告
   中）：27 份中占 22 份。探针线程不加同步地读已释放/再分配槽位的金丝雀字与计数。
2. **CoroUnblock delete × RunCoroSlice 读**（park.cc:192 × slice.cc 基线行）：
   2 份。这就是 #208 已修复部分在旧基线上的表现；该现象在 HEAD 判据下零出现（审计方 9 轮已证）。
3. **GcHeader marked 位**：本基线矩阵未出现（审计方日志报有，属于随负载变化的稀有现象）；
   静态审计确认 `bool marked` 在无同步的情况下被多个线程读写（屏障线程写 × 注册线程 GcNew 写/读）。

## 修复

1. **探针注记**（lang/common/tsan_annotate.h 新增 + gc.h 应用）：金丝雀探针的
   无同步读是一种设计上就允许失真的诊断（与 free-site ring 同一契约：可以漏报，
   可以把存活槽位误判为死并触发受控 bust，但从不参与引用计数运算）。对两次探针读
   加 `__tsan_read_ignore` 注记；无 TSan 构建零开销。
2. **marked 位原子化**：`GcHeader::marked` 由 bool 改为 `std::atomic<bool>`（relaxed，
   布局仍为 1 字节，不影响金丝雀戳的 padding 字节偏移契约），13 个访问站点
   全部改为 load/store。
3. **BufferCandidate fetch_or**：静态复核确认不需要独立修复。其报告中的另一方都是
   探针读（同一槽位内存的另一个并发访问者），探针加注记后这一族报告随之消失；
   候选缓冲 push 与轮次消费的锁域（candidateMutex_）本身对称。

## 验证判据（已执行，2026-10-28）

- Linux TSan HEAD 构建（树 = 注记修复提交 d1207ea1，x86_64 9800X3D，
  `TSAN_OPTIONS=halt_on_error=0`）×3 测试 ×3 轮 = 9 轮全绿：
  mn_chaos / park_registry_dedup / wait_chain_native_stack 全部 rc=0，且
  race 报告为 0 份（基线同判据 15/10/2，审计方 HEAD 轮均值 10-15/9/3）。
- 注记实现最初用 `__tsan_read_ignore`（gcc libtsan 未导出该符号，链接失败），
  改为 libtsan/compiler-rt 双端都导出的 `AnnotateIgnoreReadsBegin/End` 作用域
  抑制（tsan_annotate.h 语义不变）。
- 本地全量套件验证与 benchmark 结果见对应批次的验证记录。

## 边界

- 基线对照的 mn_chaos/dedup 首轮曾因 worktree 缺 output/lib 模块布局报
  "module 'time' not found"（非判据失败），补齐 build/modules 产物后复跑计数
  如上表。
