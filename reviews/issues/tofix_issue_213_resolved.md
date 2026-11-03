# tofix_issue_213 — GC 引用操作与 slab 死引用金丝雀的数据竞争家族（TSan 判据）

- **状态**: tofix（红方修复落树待验收）
- **登记日期**: 2026-10-27
- **关联**: #207（EndSweep 排水 UAP 家族，三面已闭环）；#208（本单登记前已验收，其帧面在本单 TSan 矩阵零出现）

## TSan 基线对照（单据要求的修复前置）

Linux x86_64 9800X3D，TSan 构建（gcc，`TSAN_OPTIONS=halt_on_error=0`），
基线 090146ee（蓝军上轮验收基线）三测试 ×1 轮：

| 测试 | 090146ee 实测 | 蓝军 HEAD 9a275a52 轮均值 |
|---|---|---|
| test_co_mn_chaos.al | 15 | 10-15 |
| test_co_park_registry_dedup.al | 10 | 9 |
| test_co_wait_chain_native_stack.al | 2 | 3 |

**边界定案：整族为既有缺陷**——基线计数与蓝军 HEAD 轮均值同量级同族，
非红方 19 笔引入。

帧面聚类（基线日志全量 27 份报告归并）：

1. **DeadRefCanaryHitFast 探针**（gc.h:689 直读 + 作为对侧出现在 fetch_or 报告
   中）：27 份中 22 份。探针线程无同步读已释放/再分配槽位的金丝雀字与计数。
2. **CoroUnblock delete × RunCoroSlice 读**（park.cc:192 × slice.cc 基线行）：
   2 份——即 #208 已修面在旧基线上的呈现，HEAD 判据零出现（蓝军 9 轮已证）。
3. **GcHeader marked 位**：本基线矩阵未出现（蓝军日志报有，负载相关稀有面）；
   静态审计确认 `bool marked` 裸读写跨线程（屏障线程写 × 注册线程 GcNew 写/读）。

## 修复

1. **探针注记**（lang/common/tsan_annotate.h 新增 + gc.h 应用）：金丝雀探针的
   无同步读是**设计即有损**的诊断（与 free-site ring 同契约——可漏报、可将存活
   槽位误判为死并触发受控 bust，但从不用于引用记账运算），对两次探针读加
   `__tsan_read_ignore` 注记；无 TSan 构建零开销。
2. **marked 位原子化**：`GcHeader::marked` bool → `std::atomic<bool>`（relaxed，
   布局 1 字节不变——金丝雀戳的 padding 字节偏移契约不受影响），13 个访问站点
   全部换 load/store。
3. **BufferCandidate fetch_or**：静态复核无需独立修复——其报告对侧均为探针读
   （同一槽位内存的另一个并发访问者），探针注记后该族随之消失；候选缓冲 push
   与轮次消费的锁域（candidateMutex_）本身对称。

## 验证判据（已执行，2026-10-28）

- Linux TSan HEAD 构建（树 = 注记修复提交 d1207ea1，x86_64 9800X3D，
  `TSAN_OPTIONS=halt_on_error=0`）×3 测试 ×3 轮 = 9 轮全绿：
  mn_chaos / park_registry_dedup / wait_chain_native_stack 全部 rc=0 且
  **0 份 race 报告**（基线同判据 15/10/2，蓝军 HEAD 轮均值 10-15/9/3）。
- 注记实现曾用 `__tsan_read_ignore`（gcc libtsan 未导出该符号，链接失败），
  改为 libtsan/compiler-rt 双端导出的 `AnnotateIgnoreReadsBegin/End` 作用域
  抑制（tsan_annotate.h 语义不变）。
- 本地全量套件门禁 + benchmark 随批次门禁记录。

## 边界

- 基线对照的 mn_chaos/dedup 首轮曾因 worktree 缺 output/lib 模块布局报
  "module 'time' not found"（非判据失败），补齐 build/modules 产物后复跑计数
  如上表。
