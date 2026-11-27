#257 — [gc/并发·高] M:N worker 侧 cycle 候选筛查（CanBeCycleMember）与对象释放路径并发竞争，本批候选快速路径将窗口放大至近确定性

## 分类

- 类别：运行时 GC × M:N 并发（数据竞争 / UAF（释放后使用）前驱）
- 风险：**高**（screen-read 先于 pin-claim 的 TOCTOU（检查与使用之间的竞争窗口）。第二份报告已是 Slab Free × 并发原子写的 UAF 级形态。M:N 帧拆除 + 模块变量镜像覆写的组合负载可命中）
- 日期：2026-11-03
- **状态**: resolved（2026-11-07 审计方验收通过：守卫 test_co_channel_select_object_handoff.al 全绿，TSan ×8 零报告在案，候选捕获前移复核确认 flag⇒pin 不变量成立）


## 发现途径

本轮审计方验收审计（HEAD `12abaf13`，135 笔批次）按 TSan 协议对 coroutine 类目做全量扫描（macOS arm64 TSan，配方见 `docs/agents/tsan.md`）。套件 runner 不回收测试 stderr，直跑失败用例后捕获到真实竞争报告（套件日志中 ThreadSanitizer 计数为 0 是假象）。

## 观测行为（实测）

`tests/coroutine/test_co_channel_select_object_handoff.al`（TSan 构建，`TSAN_OPTIONS=halt_on_error=0`）：

- 新批 HEAD：**4/4 rc=139**（SIGSEGV），每轮 2-3 份 WARNING: ThreadSanitizer。
- 基线 `aba7f2a9`（本批之前，worktree TSan 构建 A/B 对照）：**2/8 rc=139**，其余 rc=0 零报告。

竞争形态一（candidacy screen × 释放）：

```
Write of size 8 by main thread (mutexes: write M0):
  GcCollector::UnrefChildSlots ← GcUnrefImpl ← GcUnref ← Slot::SlotDestroySlow
  ← Slot::SlotAssignSlow ← VM::MirrorMainModuleVar ← RunCoroSlice（main）

Previous read of size 8 by thread T13（MnWorkerTrampoline）:
  CanBeCycleMember ← GcCollector::BufferCandidate ← GcUnrefImpl ← GcUnref
  ← Slot::SlotDestroySlow ← vector<Slot>::~vector ← Frame::~Frame ← RunCoroSlice（worker）

T13 由 main 经 SpawnMnWorkers ← MnPromote ← SpawnCoroFromStack ← InstCo 创建
M0 = VM::LockGlobalVars（SyncModuleAttr 持有）
```

竞争形态二（UAF 级）：

```
Write of size 8 by main thread (M0):
  SlabAllocator::Free ← GcCollector::FreeObject ← GcUnrefImpl ← … ← MirrorMainModuleVar
Previous atomic write of size 4 by thread T10（__cxx_atomic_fetch_add，同址）
```

- T13 侧：worker 帧拆除对子对象 `GcUnref`，在 `BufferCandidate` 内调用 `CanBeCycleMember` 无锁读
  GcHeader 字段（候选资格筛查）。
- 主线程侧：模块变量镜像覆写对同一子对象 `GcUnref → FreeObject → Slab::Free`。
- 筛查读发生在 pin-claim 之前，对象可在 screen 与 claim 之间被并发释放/复用
  （#206/#213/#233 家族同型 TOCTOU，`447210d1` 关闭的是 claim 之后的 race，未覆盖 screen 读本身）。

## 根因方向

- 本批 perf 提交 `a2d19f0e`（无环 churn（反复创建并丢弃对象）的容器跳过 cycle 候选）与 `fa0a2b8f`（int-attr 实例经单调位跳过候选）把 `CanBeCycleMember` 谓词引入 worker 侧候选缓冲路径：筛查读本身是新暴露面。基线同样可偶发（2/8），说明潜在并发缺口先于本批，但窗口被本批放大 4 倍以上（2/8 → 4/4）。
- 修复方向：① worker 侧 `BufferCandidate` 的筛查读改为基于已持有引用/代际校验的安全读（读前 pin，或读后 claim 时二次校验 gen+身份）；② 或把筛查延迟到 collector 持锁阶段（回到主线程集中缓冲，牺牲部分并行度）；③ 与 #233 的 entryCount 交叉校验保守回退态统一审视。

## 影响

- M:N 形态下，帧拆除（协程退出/取消）与模块变量写并发的应用可触发野读/野写。生产形态下 rc=139 可预期出现。
- 候选记账被污染后，可级联 #233 式 visited rc 负值，或造成成环结构（岛）误判。

## 复现命令

```bash
# TSan 构建（macOS arm64 配方 docs/agents/tsan.md；Linux 用 build.sh -T 即可）
cd tests/coroutine
TSAN_OPTIONS=halt_on_error=0 timeout 300 <al>/output/bin/al test_co_channel_select_object_handoff.al
# 新批 HEAD：4/4 rc=139 + 2-3 份报告（CanBeCycleMember × UnrefChildSlots / SlabAllocator::Free）
# 基线 aba7f2a9：2/8 rc=139（窗口存在但窄）
```

## 证据文件

- `/tmp/hb_new_1.log`（HEAD 报告全文，本单已摘录决定性帧）、`/tmp/hb_base_*.log`（基线 A/B 对照八跑）。均为机器临时文件，不入树。
