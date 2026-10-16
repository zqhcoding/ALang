# 189 — [vm/coroutine] stress × 强制 GC 下 park 换栈与再派发竞窗：空栈帧被派发（frame invariant bust，8/8 确定性）

- **问题编号**: 189
- **问题分类**: 协程运行时（M:N park 保存 × 唤醒派发竞窗）
- **风险等级**: 高（确定性触发；frame invariant guard 拦截后受控 abort——无静默损坏，但同窗口的释放形态即 #171 族的跨帧槽写）
- **日期**: 2026-10-16
- **状态**: open（红方当轮收敛到该窗口，未修复；复现与取证配方已具备确定性）

## 现象（实测）

`AL_CO_SCHED_STRESS=on AL_GC_THRESHOLD=1 output/bin/al tests/coroutine/test_co_mn_chaos.al`：
**8/8 SIGABRT**（frame invariant guard 拦截，rc=139）；stress 单独（无 GC 阈值）同崩。
关键取证（转储 FRAMESWAP 段）：

```
[FRAMESWAP] site=frame-code frameDepth_=1 frameStack_.size()=32 frameStack_.capacity()=32
[FRAMESWAP] coro hf=0x10976fc10 id=2 state=1 hf->stackDepth=1 hf->stack.size()=0
[CRASH] vm frame: coro=2 ... code type=4 idx=0 pc=0 stack=1/32
```

**hf->stack.size()==0 而 hf->stackDepth==1、state==RUNNING**：协程的操作数栈已被
park 路径换出（E().frameStack_.swap 保存到 coroSavedStack_），但该帧随后被 worker
再派发——派发以空栈启动切片，FrameCodeSane 捕获（模块基帧 code/pc 与 instsBase
不一致）。

## 根因方向

CoroBlock 的 park 保存（parkTeardown 置位 → swap → 撤销）与 CoroUnblock 的
WAITING→READY 认领 + deferredWake/enqueue（Dekker 握手）之间仍有窗口：唤醒在
"保存已开始、尚未完成"的间隙认领成功，worker 以被搬空的帧启动切片。#111 修复的
release 阀门与 #107/#114 的入队握手同域；stress 微切片 + AL_GC_THRESHOLD=1 的
高频屏障把窗口放大到确定性。

**注意**：该缺陷在 native-retained flag 修复（当轮提交）之前即存在（pre-flag 的
下游 39b19bec ASan 二进制同崩）——非 flag 改动引入；flag 修复改变了 sweep 量从
而改变时序，使其显形。

## 复现命令

```bash
cd <alang-checkout>
AL_CO_SCHED_STRESS=on AL_GC_THRESHOLD=1 timeout 60 output/bin/al tests/coroutine/test_co_mn_chaos.al
# → 8/8 SIGABRT rc=139，[FRAMESWAP] hf->stack.size()=0
# AL_FRAME_REC=1 附加受害线程最后 64 条派发指令
```

## 修复方向

1. 审计 park 保存与认领的握手：CoroBlock 在 parkTeardown 置位后、swap 完成前的
   窗口内，CoroUnblock 的 TryTransition(WAITING→READY) 必须不可达（当前 WAITING
   发布在 parkTeardown 置位之后——重排或让认领方在 RUNNING 前自旋等待 swap 完成）。
2. 防御面：slice 启动时校验 `hf->stack.size() >= hf->stackDepth`（空栈即受控 bust）。
3. 闭环判据：配方 ×20 轮零 bust + 全量三轮。
