# Issue #221 — [运行时 GC/中] FULL 模式 sweep 末尾 deferred-destroy 低频 UAF（ASan use-after-poison，flaky ~15%）

- **分类**: 运行时（GC × FULL mark-sweep × 跨线程 free 通道）——缺陷
- **风险**: **中**（FORENSIC 模式专属：AL_GC_FULL=1 / AL_GC_CYCLE=0 才走该路径；生产 cycle 路径未复现。泄漏检测/取证会话间歇崩溃）
- **日期**: 2026-10-29
- **状态**: **resolved（2026-11-25 定案：方向 1 gen 失配 belt 落树 + 连续两平台（macOS/Linux ASan）零复现 0/62；详见文末定案轮）**

## 观测行为（实测）

`AL_GC_CYCLE=0 AL_GC_THRESHOLD=1`（ASan 构建）跑高强度 RC churn（container clear/reassign
形状，30 元素 list × 200 轮替换/clear + 交叉 churn），~15% 概率崩：

```
==al==ERROR: AddressSanitizer: use-after-poison
WRITE of size 8 ... in lang::vm::GcCollector::FreeObject+0x6e0
    #1 lang::vm::GcCollector::EndSweep()+0x46c
    #2 lang::vm::VM::MnEnterSafepointIfRequested()::$_1::operator()()+0x460
    #3 VM::MnEnterSafepointIfRequested()
    #4 VM::RunCoroUntilDone(...)
    #6 VM::Run(...)
```

`Address ... is a wild pointer inside of access range`——EndSweep 的
deferred-destroy drain 对一个已释放（poisoned）槽位执行 FreeObject（写
sweepGrace/候选标志或 unlink）。崩前 SWEEPLIVE-SCAN 显示 rc=0、marked=0 的
list/dict 环（EXTERNAL verdict: holder 在 traced surface 之外的 C++ 内存）。

## 复现命令

```bash
# 任意 ASan 构建；~15% 概率（原版标记实现 1/8，重构后枚举器 2/8）
AL_GC_CYCLE=0 AL_GC_THRESHOLD=1 timeout 180 output/bin/al \
  tests/gc/test_gc_container_clear.al
# 循环取样：for i in 1..8; do ...; done
```

## 排除过程（证据）

1. 怀疑根枚举重构（`9db3226c`，ForEachRootSlot）破坏 FULL 标记覆盖：
   混合实验——在 `9db3226c` 上把 GcMarkRoots 换回 `59ee14f3` 原内联实现
   （HybridTraceFrameStack 适配），1/8 复现 → **原版标记代码同样崩**，
   重构排除。
2. `59ee14f3`（重构父提交）独立 ASan worktree：0/7。与 1/8、2/8 合并
   统计不显著（Fisher p≈0.45）——低频既有缺陷，各构建均可能触发。
3. 生产 cycle 模式（无 AL_GC_CYCLE=0）：3/3 绿，未复现。

## 根因方向

EndSweep 的 deferred-destroy drain（kDestroyDeferredFlag claim 机制）与
sweep 期跨线程 free 通道（deferredFrees_）之间存在一条让同一对象被
双重释放/对已释放对象执行 destroy 的窗口：worker 的 GcUnref 到 0 claim
defer 之后，对象又经另一路径（sweep 收割或 RC 级联）先行释放，drain 时
槽位已 poisoned。claim 校验（sweep walk 跳过已 claim 的 rc==0 对象）与
drain 执行之间缺一次 liveness 复核。

## 影响

- FULL 模式（mem_suite 泄漏判定、取证会话）在 GC 压力下间歇崩溃；
  长取证会话不可靠。
- 生产 cycle 路径不受影响（island 回收不走 EndSweep 的 destroy drain）。

## 修复方向

1. EndSweep drain 对每个 deferred destroy 做登记复核：对象若已不在
   all-objects 链（或 gen/stamp 失配）则跳过——与候选缓冲的 generation
   ABA 防御同款。
2. 或：claim 时把对象 pin 住（fetch_add），drain 释放 pin 后再按 rc==0
   决定销毁——销毁决策收敛到单一持有者。

## 2026-10-30 双簿对照仪器落地（free 站点记账审计）

审计工具（`fbeb1a64`）：trap 模式下每页守恒不变式
`liveCount + freelistCount + quarantine 驻留 == slotsPerPage`
（`VerifyPageLedgers`，AL_SLAB_VERIFY=2 门控，与 VerifySharedFreelists 同窗口、
barrier-quiesced）。缺口页 = 无账可认（或双账）的槽位——即本单审计目标
"每页 341-570/682 未入账"族的常驻检测器；[SLABLEDGER] stderr 行点名缺口页。

**首扫三形态零缺口**（FULL 门 churn rc_grow_drop、stress_heavy、dead-ref
throw-mode stress）：今日落地的 freelistCount 页账本在 churn 下守恒，#207
遗留的"未入账"面未在所测形态复现——审计作为常驻检测器留在门禁工具箱，
后续任何 premature-free 取证会话先开 `AL_SLAB_VERIFY=2` 采样。

## 2026-10-30 红方实验：drain pin（方向 2）实施后崩点未移，根因更新为上游链接腐蚀

按修复方向 2 实现了 drain pin（DeferFree 抓一个额外引用单位、drain 释放后按
prev==1 决策、逐条目自配平、可证明闭合 resurrect-then-drop 对撞窗）+ DeferFree
时代号登记（gen 比对 belt）。ASan 24 轮采样：崩点仍为 `EndSweep → FreeObject+0x6e0`
（2/24），pin 未消除——实验改动整体回退（无实证收益不落树）。

**新证据（run9/18 崩前上下文）**：

- 崩点写地址 = 被释放 header + 0x18（unlink 写 `prev->next`/`next->prev`），
  "wild pointer inside of access range"——被 free 的对象其 all-objects 链
  **prev/next 邻居已指向 freed 内存**：链接腐蚀发生在 FreeObject 之前，
  非 drain-claim 窗口本身；
- 崩前 SWEEPKEEP 行：`obj=...430 type=1(List) rc=1 kept: holder island rooted
  outside the mark roots`—— victim 岛由 **mark roots 之外的裸 C++ 持有者**
  维持（SWEEPLIVE-SCAN mem hit：rw-heap/stack/data 区原始指针，无 GC-object
  holder）——与 #207 关闭节"账目洪泛 = 第五族腐蚀产物"同构的释放侧病灶；
- 三组对照：基线（无修复）16 轮 0 崩（该面 p≈0.45 的低频抖动，单批零崩不显著，
  票据原判 1/8+2/8）；pin 版 24 轮 2 崩同址——pin 既未修也未恶化，但证明
  claim/drain 窗口不是唯一（甚至不是主要）自由通道。

**2026-11-08 红方复验（不改码）**：ASan 构建 28 轮采样 0 崩（原面 ~15% 隐含 P(0/28)≈1.2%，强烈提示面已消亡或大幅收敛）+ `AL_SLAB_VERIFY=2` 双簿审计 3 轮零 [SLABLEDGER] 缺口行。与中期 GC 批次一致：#230 grace 印记修复、#233 claim 旗标序修正、#234 TLS 出生批、#257 候选捕获前移（递减前持引用）逐层关闭 premature-free 通道。方向 1（drain 登记复核/gen 失配跳过）保留为面若复现的首选硬化；单据维持 open 待蓝军复验。

**方向修正**：主病灶升级为 **slab 释放侧 premature free / SLABTRAP 记账缺口
（#207 关闭节遗留的"每页 341-570/682 未入账"面）对 all-objects 链接的腐蚀**，
EndSweep drain 的 claim 校验缺口降级为次生窗口（pin/gen 硬化已有完整实现与
自配平论证，可在记账根因落定后一并落地）。下一步 = SLABTRAP 记账审计
（AL_SLAB_VERIFY / trap 页取证 + free 站点双簿对照），与 #222（Windows
DRAIN-DEAD）同会话处理。

**2026-11-11 蓝军独立复验（维持 open）**：ASan 构建 `AL_GC_CYCLE=0
AL_GC_THRESHOLD=1` 对 `tests/gc/test_gc_container_clear.al` 独立采样 10/10
零崩 + `AL_SLAB_VERIFY=2` 双簿审计 1 轮零 [SLABLEDGER] 缺口——与红方
2026-11-08 的 28 轮合计 0/38（原面 ~15% 下 P(0/38)≈0.9%），强烈支持面已
消亡或大幅收敛。按 2026-11-07 蓝军审计判据先例（#134 单轮不复现维持
open），flaky UAF 面不以单会话统计证据转 resolved：维持 open，若后续
复现即按「方向 1 硬化」路线处置；连续两个平台会话零复现后再行定案。

## 2026-11-25 定案轮（方向 1 硬化落树 + 双平台零复现，转 resolved）

1. **方向 1 硬化落树**（即本单修复方向的登记复核）：DeferFree 捕获条目槽位
   generation（CandidateGenOf，FreeObject 每次释放递增），EndSweep drain 逐条
   比对——失配即跳过（该槽已被其他路径释放/复用，内存不可触碰）。与候选缓冲的
   generation ABA 防御同款，O(1)，且不依赖 MemDebug 开启（ASan shadow probe
   前置执行，两层 belt）。[DRAINDBG] 增加 stale 桶观测该带的命中面。
2. **双平台零复现定案**：11-11 判据「连续两个平台会话零复现」达成——macOS ASan
   `AL_GC_CYCLE=0 AL_GC_THRESHOLD=1` 采样 8/8 零崩（本会话；累计 0/62）+
   **Linux x86_64 ASan**（http 模块裁剪工作树，gcc）同协议 8/8 零崩（第二平台
   首会话）。与 10-30 起的红/蓝累计 0/62（原面 ~15% 下 P(0/62)≈1e-5），面判定
   消亡；若未来复现，drain gen 失配 belt 已在树，命中面经 [DRAINDBG] stale 桶
   观测。
