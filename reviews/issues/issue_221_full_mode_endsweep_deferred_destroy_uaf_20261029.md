# Issue #221 — [运行时 GC/中] FULL 模式 sweep 末尾 deferred-destroy 低频 UAF（ASan use-after-poison，flaky ~15%）

- **分类**: 运行时（GC × FULL mark-sweep × 跨线程 free 通道）——缺陷
- **风险**: **中**（FORENSIC 模式专属：AL_GC_FULL=1 / AL_GC_CYCLE=0 才走该路径；生产 cycle 路径未复现。泄漏检测/取证会话间歇崩溃）
- **日期**: 2026-10-29
- **状态**: open（非当前车道引入——原版 GcMarkRoots 内联实现同树复现；根枚举重构被混合实验排除）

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
