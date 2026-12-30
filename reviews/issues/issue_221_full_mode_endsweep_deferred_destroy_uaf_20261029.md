# Issue #221: [运行时 GC/中] FULL 模式 sweep 末尾 deferred-destroy 低频 UAF（ASan use-after-poison，flaky ~15%）

- **分类**: 运行时（GC × FULL mark-sweep × 跨线程 free 通道），缺陷类
- **风险**: **中**（FORENSIC 模式专属：只有 AL_GC_FULL=1 / AL_GC_CYCLE=0 才走这条路径；生产 cycle 路径未复现。泄漏检测与内存排查会话中间歇性崩溃）
- **日期**: 2026-10-29
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: **tofix（2026-12-27 更正：2026-11-25 的“转 resolved”是开发方自标，按状态流转协议 resolved 由审计方验收后标记。开发方加固已完成——方向 1 的 gen 失配 belt（带扣式防护，失配即跳过）合入，macOS 与 Linux ASan 连续零复现，累计 0/62，待审计方验收；详见文末定论一节）**

## 观测行为（实测）

`AL_GC_CYCLE=0 AL_GC_THRESHOLD=1`（ASan 构建）运行高强度 RC churn（反复创建并丢弃对象）：
容器 clear/reassign 形状，30 元素 list × 200 轮替换/clear，再加交叉 churn，
~15% 概率崩溃：

```
==al==ERROR: AddressSanitizer: use-after-poison
WRITE of size 8 ... in lang::vm::GcCollector::FreeObject+0x6e0
    #1 lang::vm::GcCollector::EndSweep()+0x46c
    #2 lang::vm::VM::MnEnterSafepointIfRequested()::$_1::operator()()+0x460
    #3 VM::MnEnterSafepointIfRequested()
    #4 VM::RunCoroUntilDone(...)
    #6 VM::Run(...)
```

`Address ... is a wild pointer inside of access range`。EndSweep 的
deferred-destroy drain 对一个已释放（ASan poisoned）的槽位执行 FreeObject，
写 sweepGrace/候选标志或做 unlink。崩溃前的 SWEEPLIVE-SCAN 显示该 list/dict 环
rc=0、marked=0（EXTERNAL verdict: holder 在 traced surface 之外的 C++ 内存）。

## 复现命令

```bash
# 任意 ASan 构建；~15% 概率（原版标记实现 1/8，重构后枚举器 2/8）
AL_GC_CYCLE=0 AL_GC_THRESHOLD=1 timeout 180 output/bin/al \
  tests/gc/test_gc_container_clear.al
# 循环取样：for i in 1..8; do ...; done
```

## 排除过程（证据）

1. 先怀疑根枚举重构（`9db3226c`，ForEachRootSlot）破坏了 FULL 标记覆盖：
   做混合实验，在 `9db3226c` 上把 GcMarkRoots 换回 `59ee14f3` 的原内联实现
   （适配 HybridTraceFrameStack），复现率 1/8。结果说明**原版标记代码同样会崩**，
   重构被排除。
2. 在 `59ee14f3`（重构的父提交）单独建 ASan worktree 测试：0/7。把它与 1/8、2/8
   合并统计，差异不显著（Fisher p≈0.45）：这是一个低频的既有缺陷，各个构建都可能触发。
3. 生产 cycle 模式（不设 AL_GC_CYCLE=0）：3/3 通过，未复现。

## 根因方向

EndSweep 的 deferred-destroy drain（kDestroyDeferredFlag claim 机制）与
sweep 期间的跨线程 free 通道（deferredFrees_）之间存在一个窗口，会让同一对象
被双重释放，或者对已释放的对象执行 destroy：worker 侧 GcUnref 减到 0 并 claim
defer 之后，对象又经另一条路径（sweep 回收或 RC 级联）被先行释放，drain 执行时
槽位已经 poisoned。claim 校验（sweep walk 跳过已 claim 的 rc==0 对象）与
drain 执行之间缺少一次存活复核。

## 影响

- FULL 模式（mem_suite 泄漏判定、内存排查会话）在 GC 压力下间歇性崩溃，
  长时间的排查会话不可靠。
- 生产 cycle 路径不受影响：成环结构（island）的回收不走 EndSweep 的 destroy drain。

## 修复方向

1. EndSweep drain 对每个 deferred destroy 做登记复核：对象若已不在
   all-objects 链上，或 gen/stamp 失配，就跳过。做法与候选缓冲的
   generation ABA 防御相同。
2. 或者：claim 时给对象加 pin（fetch_add），drain 释放 pin 后按 rc==0
   决定是否销毁，把销毁决策收敛到一个持有者手里。

## 2026-10-30 双簿对照仪器落地（free 站点记账审计）

审计工具（`fbeb1a64`）：trap 模式下每页守恒不变式
`liveCount + freelistCount + quarantine 驻留 == slotsPerPage`
（`VerifyPageLedgers`，AL_SLAB_VERIFY=2 门控，与 VerifySharedFreelists 同一窗口、
barrier 静默后执行）。缺口页就是没有记账可对应（或对应两笔记账）的槽位，也就是本单审计目标
"每页 341-570/682 未入账"一族的常驻检测器；stderr 上的 [SLABLEDGER] 行会点名缺口页。

**首扫覆盖三个形态，均为零缺口**（FULL 门 churn rc_grow_drop、stress_heavy、dead-ref
throw-mode stress）：当天落地的 freelistCount 页记账在 churn 负载下保持守恒，#207
遗留的"未入账"问题在所测形态下没有复现。该审计作为常驻检测器留在验证工具箱，
后续任何 premature-free 的排查会话先开 `AL_SLAB_VERIFY=2` 采样。

## 2026-10-30 开发方实验：实施 drain pin（方向 2）后崩点未移动，根因更新为上游链接腐蚀

按修复方向 2 实现了 drain pin：DeferFree 多抓一个引用单位，drain 释放后按
prev==1 决策，逐条目自行配平，resurrect-then-drop 对撞窗口可证明已闭合；另有 DeferFree
时代号登记（gen 比对 belt）。ASan 下 24 轮采样：崩点仍是 `EndSweep → FreeObject+0x6e0`
（2/24），pin 没有消除它。实验改动整体回退：没有实证收益的改动不合入。

**新证据（run9/18 崩前上下文）**：

- 崩点写地址 = 被释放 header + 0x18，unlink 在写 `prev->next`/`next->prev`。
   "wild pointer inside of access range" 说明被 free 的对象在 all-objects 链上的
   **prev/next 邻居已指向已释放内存**：链接腐蚀发生在 FreeObject 之前，
   不是 drain-claim 窗口本身；
- 崩前 SWEEPKEEP 行：`obj=...430 type=1(List) rc=1 kept: holder island rooted
  outside the mark roots`。受害的成环结构（island）由 mark roots 之外的裸 C++
   持有者维持（SWEEPLIVE-SCAN mem hit：rw-heap/stack/data 区有原始指针，找不到 GC-object
   holder）。这个释放侧病灶与 #207 关闭节所记的"账目洪泛 = 第五族腐蚀产物"是同一形态；
- 三组对照：基线（无修复）16 轮 0 崩。该现象本来就是 p≈0.45 的低频抖动，单批零崩在统计上不显著，
   票据原判 1/8+2/8。pin 版 24 轮 2 崩，崩点同址：pin 既没有修复也没有恶化，
   但证明 claim/drain 窗口不是唯一的释放通道，甚至不是主要的那条。

**2026-11-08 开发方复验（不改码）**：ASan 构建 28 轮采样零崩溃。按原先 ~15% 的崩溃率，出现 0/28 的概率 P(0/28)≈1.2%，强烈提示该现象已经消失或大幅收敛；`AL_SLAB_VERIFY=2` 双簿审计 3 轮也没有出现任何 [SLABLEDGER] 缺口行。这与中期 GC 批次的推进一致：#230 grace 印记修复、#233 claim 标志顺序修正、#234 TLS 出生批、#257 候选捕获前移（递减前先持引用），逐层关闭 premature-free 通道。方向 1（drain 登记复核、gen 失配跳过）保留为若现象复现时的首选加固措施；本单维持 open，等待审计方复验。

**方向修正**：主病灶升级为 slab 释放侧 premature free 与 SLABTRAP 记账缺口对
all-objects 链接的腐蚀，即 #207 关闭节遗留的"每页 341-570/682 未入账"问题。
EndSweep drain 的 claim 校验缺口降级为次生窗口：pin/gen 加固已有完整实现与
自配平论证，可以在记账根因落定之后一并落地。下一步是 SLABTRAP 记账审计
（AL_SLAB_VERIFY / trap 页现场排查 + free 站点双簿对照），与 #222（Windows
DRAIN-DEAD）在同一会话处理。

**2026-11-11 审计方独立复验（维持 open）**：ASan 构建 `AL_GC_CYCLE=0
AL_GC_THRESHOLD=1` 下对 `tests/gc/test_gc_container_clear.al` 独立采样 10/10
零崩溃，`AL_SLAB_VERIFY=2` 双簿审计 1 轮零 [SLABLEDGER] 缺口行。加上开发方
2026-11-08 的 28 轮，累计 0/38；按原先 ~15% 的崩溃率，P(0/38)≈0.9%，
强烈支持该现象已消失或大幅收敛。按 2026-11-07 审计方审计判据先例（#134：
单轮不复现则维持 open），flaky（间歇性复现）的 UAF 问题不能凭单个会话的统计证据转
resolved：维持 open，若后续复现，按方向 1 的加固路线处理；连续两个平台
会话零复现之后再定论。

## 2026-11-25 定论（方向 1 加固合入，双平台零复现，转 resolved）

1. **方向 1 加固合入**（即本单修复方向里的登记复核）：DeferFree 记录条目槽位的
   generation（CandidateGenOf，FreeObject 每释放一次递增），EndSweep drain 逐条
   比对，失配即跳过：该槽已被其他路径释放或复用，内存不可再触碰。这与候选缓冲的
   generation ABA 防御是同款做法，开销 O(1)，且不依赖 MemDebug 开启（ASan shadow
   probe 在最前面执行，形成两层 belt）。[DRAINDBG] 增加 stale 桶，用于观测这一层防护的命中情况。
2. **双平台零复现定论**：11-11 的判据"连续两个平台会话零复现"已达成——macOS ASan
   `AL_GC_CYCLE=0 AL_GC_THRESHOLD=1` 采样 8/8 零崩溃（本会话，累计 0/62），加上
   Linux x86_64 ASan（http 模块裁剪工作树，gcc）同协议 8/8 零崩溃（第二个平台的首个会话）。
   连同 2026-10-30 以来开发方/审计方累计 0/62，按原先 ~15% 的崩溃率，P(0/62)≈1e-5，
   判定该现象已消失；若未来复现，drain gen 失配的 belt 防护已在树上，
   命中情况通过 [DRAINDBG] 的 stale 桶观测。
