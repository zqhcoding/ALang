# 189 — [vm/coroutine] stress × 强制 GC 下 park 换栈与再派发竞窗：空栈帧被派发（frame invariant bust，确定性复现）

- **问题编号**: 189
- **问题分类**: 协程运行时（M:N park 保存 × 唤醒派发竞窗）
- **风险等级**: 高（确定性触发；frame invariant guard 拦截后受控 abort——无静默损坏，但同窗口的释放形态即 #171 族的跨帧槽写/陈旧槽写）
- **日期**: 2026-10-16
- **状态**: tofix（2026-10-16 当轮修复落树 `b1d2051f`：切片以耗尽根壳顶置结束时按 DONE 完成并从根壳操作数栈捕获返回值——删除重派发循环本体而非放宽守卫；守卫 test_co_park_swap_invariant + test_co_mn_chaos 在 stress+GC1 下转绿，待下游复验）

## SPEC 中预期行为引用

- `A_LANG_SPECIFICATION.md` §13.3 调度机制：协程按就绪队列轮转、时间片边界让出、
  I/O 主动让出并"等待 I/O 完成后**恢复**"——恢复必须从保存的完整栈继续；
- §13.2 协程句柄 / §13.2.3：`.cancel()` 注入延迟 ≤ 1 个时间片，状态机
  （READY/RUNNING/WAITING/DONE）转换由调度器独占仲裁；
- §24.7 / §24.3.1：`AL_CO_SCHED_STRESS` 压力模式与 SysMon 参数仅为测试放大器，
  不改变上述契约。

违反点：park 保存（操作数栈 swap 出去）完成之前，协程被再次派发（state=RUNNING），
切片以空 `hf->stack` 启动——"恢复后继续执行"的契约被破坏。

## 实际观察（实测）

`AL_CO_SCHED_STRESS=on AL_GC_THRESHOLD=1` 下，多个协程测试确定性命中
frame invariant bust（rc=139，受控 abort）：`test_co_park_swap_invariant.al`
4/4、`test_co_mn_chaos.al` 8/8、stress 轮多测试同发（nested/panic_recover/
state/variants/wait_chain/waitany/jit_slice/parallel/stdin_restriction）。
**触发率随机器状态剧烈波动**（同 commit 在后续冷窗口采样 0/4-0/8；此前
归因实验所用 "8/8 确定性" 实为热窗口——多份 FRAMESWAP 转储（含
hf->stack.size()==0/stackDepth==1）证明缺陷本体真实存在，但复现率为
0-100% 机器负载相关，归因 bisect 需同负载对照）。
关键取证（转储 FRAMESWAP 段）：

```
[FRAMESWAP] site=frame-code frameDepth_=1 frameStack_.size()=32 frameStack_.capacity()=32
[FRAMESWAP] coro hf=0x10d5df010 id=6 state=1 hf->stackDepth=1 hf->stack.size()=0
```

**hf->stack.size()==0 而 hf->stackDepth==1、state==RUNNING**：操作数栈已被 park
路径换出（E().frameStack_.swap 保存到 coroSavedStack_），该帧却被 worker 再派发。
主轮/单 worker 轮不触发（窗口未被放大）。

## 源码证据（lang/c/）

- `lang/c/vm/core/coro/park.cc:242-260`（CoroBlock）：`retryPc` 记录 →
  `parkTeardown.store(true)` → `ForceState(CORO_WAITING)` → 保存/swap 在调用方
  slice 末尾完成——WAITING 发布与 swap 完成之间存在窗口；
- `lang/c/vm/core/coro/park.cc:134-141`（CoroUnblock）：`TryTransition
  (WAITING→READY)` 认领后即 `EnqueueRunnable`——认领方不等待 swap 完成；
- `lang/c/vm/core/coro/slice.cc:377-381`：`FrameCodeSane()` 失败即
  `BustFrameConfusion("frame-code")`（本缺陷的拦截点）；
- `lang/c/vm/core/mn/scheduler.cc:742-751`：worker 派发路径
  （EnqueueRunnable → 认领 → RunCoroSlice）。

## 复现测试用例

- **守卫（已落盘，当前预期失败/RED）**：
  `tests/coroutine/test_co_park_swap_invariant.al` + `.env`（钉
  `AL_CO_SCHED_STRESS=on` + `AL_GC_THRESHOLD=1`）——40 轮 park+fault churn，
  命中即受控 abort（手动直跑需自行带 env；harness 自动注入）。修复后转绿
  （stdout 出现 `PASS test_co_park_swap_invariant rounds=40`）。
- 等价确认：`tests/coroutine/test_co_mn_chaos.al` 在同 env 下 8/8 命中。

## 最小复现代码（补充，不替代守卫）

守卫即最小形态：40 轮 × 6 协程 ×（sleep(0) park → 12 次迭代含 throw/catch →
sleep(0) → wg.done()）+ wg.wait() join。单独去掉 park（sleep(0)）或去掉
fault 路径均不触发（0/8）——触发要素 = park + 异常管线穿越 park 保存。

## 根因方向

CoroBlock 的 park 保存（parkTeardown 置位 → swap → 撤销）与 CoroUnblock 的
WAITING→READY 认领 + deferredWake/enqueue（Dekker 握手）之间仍有窗口：唤醒在
"保存已开始、尚未完成"的间隙认领成功，worker 以被搬空的帧启动切片。与 #111
的 release 阀门、#107/#114 的入队握手同域；stress 微切片 + AL_GC_THRESHOLD=1
的高频屏障把窗口放大到确定性。

**注意**：归因未定案——pre-flag 的下游 2835061c 二进制曾同崩（8/8 热窗口），
但 35cb04cf（全部修复之前）与各中间提交在冷窗口采样均 0/6；发现路径同期伴随
当轮 native-retained flag 修复的多次重建/负载，无法排除热窗口偏置。修复方向
不变，归因待同负载 bisect。

## 危害

- stress + 高 GC 频率下任意含 park/异常管线的协程程序确定性 abort（受控）；
- 同一窗口若 guard 未拦截（release 无守卫盲区）即 #171 族的静默跨帧槽写。

## 2026-10-16 深挖补充（根因修正：非 park 竞窗，是 coro 完成语义 × 守卫交互）

增强 FRAMESWAP 转储（bust 时打印失败帧的 code/type/instsBase/instsCount）后，
触发帧的精确身份定案：**协程根帧**（`MakeCoroRootFrame`：type=CodeModule、
code=0、instsCount=0 —— 设计上"永不执行、仅供全局访问"）。而同一场压力轮中
**入口模块帧**（instsCount=218=满额）也合法在场——两种 CodeModule 帧并存。

派发循环对根帧顶置（frameDepth_=1）切片的处理：ip 范围为空 → 切片立即结束 →
park → SUSPENDED → 观察者（wait/assist 泵）再派发 —— **无限重派发循环**（每轮
零指令）。重派发的驱动力 = 完成语义：切片结束的完成判定是
`frameDepth_ == 0`，而 spawn 协程的根帧恒在（depth 最低为 1）——函数帧返回后
协程永远到不了 DONE 判定，只能停在"根帧顶置"状态被反复驱动。旧守卫
（FrameCodeSane 对 CodeModule 帧要求 instsCount == size）在该状态上 bust。

**红方曾尝试两方向并撤销**：①FrameCodeSane 双形态豁免（接受根帧）——解除
bust 但放行了"根帧顶置被派发"的状态本身，且 #189 的 bust 与 SIGBUS 在负载下
继续出现，撤销；②instsCount==0 单豁免——方向相反（入口帧 218 被误杀），撤销。
严格检查已恢复（当前树 = 已知基线行为）。

**定案方向（待专项）**：spawn 协程的完成判定改为 `frameDepth_ <= 1`（函数帧
返回即 DONE，根帧的 result 槽按 InstReturnVal 的 returnModuleToCaller 语义
捕获），并审计 returnModuleToCaller 在根帧上的置位/消费链——这决定 DONE 传播
是否已被根帧语义破坏。闭环判据：park_swap 守卫 + chaos 在 stress+GC1 下 20 轮
零 bust，全量三轮含 stress 全绿。

## 修复方向

1. 审计 park 保存与认领的握手：CoroBlock 在 parkTeardown 置位后、swap 完成前，
   CoroUnblock 的 TryTransition(WAITING→READY) 必须不可达（重排 WAITING 发布
   到 swap 完成之后，或认领方在启动切片前等待 swap 完成）；
2. 防御面：slice 启动时校验 `hf->stack.size() >= hf->stackDepth`（空栈即受控
   bust，带 FRAMESWAP 取证）；
3. 闭环判据：守卫 ×20 轮零 bust + 全量三轮（含 stress 轮）。
