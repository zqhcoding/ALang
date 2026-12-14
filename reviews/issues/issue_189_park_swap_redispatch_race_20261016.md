# 189: [vm/coroutine] stress × 强制 GC 下 park 换栈与再派发之间的竞争窗口：空栈帧被派发（frame invariant bust，确定性复现）

- **问题编号**: 189
- **问题分类**: 协程运行时（M:N park 保存 × 唤醒派发的竞争窗口）
- **风险等级**: 高（确定性触发；frame invariant guard 拦截后受控 abort。没有静默损坏，但同一窗口的另一种释放形态就是 #171 族的跨帧槽写/陈旧槽写）
- **日期**: 2026-10-16
- **状态**: resolved（2026-11-07 审计方验收通过。守卫 test_co_root_shell_complete.al 于 coroutine 聚焦套件 4 轮全绿，DONE 完成语义的三模式复核无回归）


## SPEC 中预期行为引用

- `A_LANG_SPECIFICATION.md` §13.3 调度机制：协程按就绪队列轮转、时间片边界让出、
  I/O 主动让出并"等待 I/O 完成后恢复"。恢复必须从保存的完整栈继续；
- §13.2 协程句柄 / §13.2.3：`.cancel()` 注入延迟 ≤ 1 个时间片，状态机
  （READY/RUNNING/WAITING/DONE）转换由调度器独占仲裁；
- §24.7 / §24.3.1：`AL_CO_SCHED_STRESS` 压力模式与 SysMon 参数仅为测试放大器，
  不改变上述契约。

违反点：park 保存（操作数栈 swap 出去）完成之前，协程被再次派发（state=RUNNING），
切片以空 `hf->stack` 启动，"恢复后继续执行"的契约被破坏。

## 实际观察（实测）

`AL_CO_SCHED_STRESS=on AL_GC_THRESHOLD=1` 下，多个协程测试确定性命中
frame invariant bust（rc=139，受控 abort）：`test_co_park_swap_invariant.al`
4/4、`test_co_mn_chaos.al` 8/8，stress 轮多个测试同时命中（nested/panic_recover/
state/variants/wait_chain/waitany/jit_slice/parallel/stdin_restriction）。
触发率随机器状态剧烈波动：同一 commit 在后续冷窗口（机器负载较低的时段）采样
0/4-0/8；此前归因实验所用 "8/8 确定性" 实际出自热窗口（机器负载较高的时段）。
多份 FRAMESWAP 转储（含 hf->stack.size()==0/stackDepth==1）证明缺陷本体真实存在，
但复现率为 0-100%，随机器负载变化，归因 bisect（二分定位）必须在同等负载下做对照。
关键现场证据（转储 FRAMESWAP 段）：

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
  slice 末尾完成。WAITING 发布与 swap 完成之间存在窗口；
- `lang/c/vm/core/coro/park.cc:134-141`（CoroUnblock）：`TryTransition
  (WAITING→READY)` 认领后即 `EnqueueRunnable`，认领方不等待 swap 完成；
- `lang/c/vm/core/coro/slice.cc:377-381`：`FrameCodeSane()` 失败即
  `BustFrameConfusion("frame-code")`（本缺陷的拦截点）；
- `lang/c/vm/core/mn/scheduler.cc:742-751`：worker 派发路径
  （EnqueueRunnable → 认领 → RunCoroSlice）。

## 复现测试用例

- **守卫（已保存在仓库，当前预期失败/RED）**：
  `tests/coroutine/test_co_park_swap_invariant.al` + `.env`（固定设置
  `AL_CO_SCHED_STRESS=on` + `AL_GC_THRESHOLD=1`）。40 轮 park+fault churn
  （反复创建并丢弃对象），命中即受控 abort（手动直跑需自行带 env；harness 自动注入）。
  修复后转绿（stdout 出现 `PASS test_co_park_swap_invariant rounds=40`）。
- 等价确认：`tests/coroutine/test_co_mn_chaos.al` 在同 env 下 8/8 命中。

## 最小复现代码（补充，不替代守卫）

守卫即最小形态：40 轮 × 6 协程 ×（sleep(0) park → 12 次迭代含 throw/catch →
sleep(0) → wg.done()）+ wg.wait() join。如果单独去掉 park（sleep(0)）或单独去掉
fault 路径，都不触发（0/8）。触发要素是 park 与异常管线穿越 park 保存过程这两者
同时存在。

## 根因方向

CoroBlock 的 park 保存（parkTeardown 置位 → swap → 撤销）与 CoroUnblock 的
WAITING→READY 认领 + deferredWake/enqueue（Dekker 握手）之间仍有窗口：唤醒在
"保存已开始、尚未完成"的间隙认领成功，worker 以被搬空的帧启动切片。这与 #111
的 release 阀门、#107/#114 的入队握手属于同一问题域。stress 微切片加上
AL_GC_THRESHOLD=1 的高频屏障，把该窗口放大到必然触发的程度。

**注意**：归因未定论。打 flag 之前的下游 2835061c 二进制曾同崩（8/8，热窗口），
但 35cb04cf（全部修复之前）与各中间提交在冷窗口采样均 0/6。发现路径的同期伴随
当轮 native-retained flag 修复带来的多次重建与负载变化，无法排除热窗口偏置。
修复方向不变，归因待同等负载下的 bisect。

## 危害

- stress + 高 GC 频率下，任何含 park 或异常管线的协程程序都会确定性 abort（受控）；
- 同一窗口如果 guard 没有拦截（release 构建没有守卫检查），就会成为 #171 族的静默跨帧槽写。

## 2026-10-16 深挖补充（根因修正：不是 park 的竞争窗口，而是 coro 完成语义与守卫的交互）

增强 FRAMESWAP 转储（bust 时打印失败帧的 code/type/instsBase/instsCount）后，
触发帧的精确身份结论：协程根帧（`MakeCoroRootFrame`：type=CodeModule、
code=0、instsCount=0，设计上永不执行、只供全局访问）。而同一场压力轮中，
入口模块帧（instsCount=218，即满额）也合法在场，两种 CodeModule 帧并存。

派发循环对根帧顶置（frameDepth_=1）切片的处理：ip 范围为空 → 切片立即结束 →
park → SUSPENDED → 观察者（wait/assist 泵）再派发，形成无限重派发循环（每轮
零指令）。重派发的驱动力来自完成语义：切片结束的完成判定是 `frameDepth_ == 0`，
而 spawn 协程的根帧始终存在（depth 最低为 1）。函数帧返回后，协程永远到不了
DONE 判定，只能停在"根帧顶置"状态被反复驱动。旧守卫
（FrameCodeSane 对 CodeModule 帧要求 instsCount == size）在该状态上 bust。

**开发方曾尝试两个方向并都撤销**：①FrameCodeSane 双形态豁免（接受根帧）：解除了
bust，但放行了"根帧顶置被派发"这个状态本身，且 #189 的 bust 与 SIGBUS 在负载下
继续出现，因此撤销。②instsCount==0 单项豁免：方向相反（入口帧的 218 被误判拒绝），
因此撤销。严格检查已恢复（当前树等于已知基线行为）。

**定论方向（待专项）**：spawn 协程的完成判定改为 `frameDepth_ <= 1`（函数帧
返回即 DONE，根帧的 result 槽按 InstReturnVal 的 returnModuleToCaller 语义
捕获），并审计 returnModuleToCaller 在根帧上的置位/消费链。这决定 DONE 传播
是否已被根帧语义破坏。完成判据：park_swap 守卫 + chaos 在 stress+GC1 下 20 轮
零 bust，全量三轮含 stress 全绿。

## 修复方向

1. 审计 park 保存与认领的握手：CoroBlock 在 parkTeardown 置位后、swap 完成前，
   CoroUnblock 的 TryTransition(WAITING→READY) 必须不可达（重排 WAITING 发布
   到 swap 完成之后，或认领方在启动切片前等待 swap 完成）；
2. 防御检查：slice 启动时校验 `hf->stack.size() >= hf->stackDepth`，空栈即受控
   bust，并留下 FRAMESWAP 现场记录；
3. 完成判据：守卫 ×20 轮零 bust + 全量三轮（含 stress 轮）。

---

## 附：FA 下游死对象 unref 清单捕获（同日同号并入文档，原独立文档已并入本单）

## Category
VM / GC / memory safety

## Risk
High. Detector-guarded abort ([SLABDEAD]) ~31 minutes into a real terminal-app session.
The victim is a 208-byte list Object unref'd after its slab memory was already released.
Without the detector the same sequence is a silent use-after-free (wild refcount decrement
on freed memory). Synthetic soaks do not reproduce it, so release users hit it stochastically
under sustained interaction.

## Date
2026-10-16

## Status
CLOSED BY SIBLING CASE (2026-10-27)

The forensic capture (sweep-live free ring + FRAMEREC + per-instruction refcount balance) fed
the unified-release investigation filed as the same-numbered sibling ticket
(`issue_189_park_swap_redispatch_race_20261016.md` cross-references this capture; the bust
classification chain landed in the FA dead-object unref family tracked in the row for the
`issue_191_fa_dead_object_unref_capture2_20261027` ticket). The unified child-release
rework (ReleaseChildSlot on every rc destruction path + container-iterator pinning + scheduler
queue gate, commits `6b6d2638`/`f2987f88`/`d6464da2`) closed the premature-free failure mode
this capture exhibits: audit acceptance 2026-10-27 passed the dual-platform mem_suite gate
(29/29, key_member FAIL→PASS) and the forensic probes stayed silent across the soak corpus.
No tree-side repro exists for this capture (downstream session only); any future
`[SLABDEAD]` bust re-opens with the classification protocol below.

## Observed behavior (measured)
Downstream consumer project FreeAccess (terminal file manager on this runtime), interactive pty
session, ~31.7 min in (steady 1899634 ms), release binary with the memory forensics layer enabled:

```
[SLABDEAD] unref on freed object: obj=0x72184b973e10 loadedCount=0x000000004d2cf111
[CRASH] vm frame: coro=3 hf=0x72184edbc610 state=1 fn=AnsiLexer::Feed
        (code type=1 idx=962 pc=50) stack=3/32 src=.../atui/event/ansi_lexer.al
```

Decisive details from the dump:

- Victim: bucket-4 (reqSize 208) Object whose className SSO payload at +0x30 reads `"list"`.
  The freed-state canary qword `0x5afec0debaadf00d` at +8 is intact.
- The per-thread slab-op ring ends with `free-push bucket=4 node=0x72184b973e10 reqSize=208` as
  the last operation: the faulting thread freed the victim and issued the busting
  `GcUnref` with zero intervening slab operations (no allocation and no other free in between).
- `loadedCount=0x4d2cf111` is pointer garbage, confirming post-free reuse of the header word.
- The frame record is refreshed at slice claim (stale-by-design): the recorded `pc=50` is the
  claim point of `AnsiLexer::Feed`; the slice continues through `StoreAttrImm`
  (`this._pendingSince = time.monotonicMs()`, stores an int — no list involvement) and
  `LoadLocalReturn evs`, after which the caller (stdin pump loop) resumes. The busting unref is
  therefore not attributable to a list-valued operand at that pc; the free + unref pair is
  back-to-back refcount/teardown traffic around the Feed return path.
- coro 3 is the stdin pump. The lexer's event list (`evs`) is created, filled, and returned per
  chunk, which is the churn that matches the victim's size signature.

## Ruled out (static audit, this investigation)
- `Slot` assignment operators (destroy-then-copy order safe for all slot combos, `slot.h`).
- For-in protocol: `iterSlot` copy is balanced by `PopBack`; the hidden iterator frame local keeps
  the iterated list traced (`core/ops/attr.cc` InstForInAdvance).
- List method temporaries are temp-rooted (`core/builtin/list_methods.cc`).
- `flatAttrs` mark/clear symmetry: `MarkProcessOne` (gc.cc:528) and `ClearChildSlots`
  (gc.cc:994) both cover `attrs` + `flatAttrs` + `listData/dictData/setData` + payloads.
- `GcMarkRoots` (`core/gc_roots.cc`) traces every holding structure: all executor frame stacks
  (incl. swapped-out running stacks and saved coro stacks), scheduler queues,
  `inFlightDrives_`, module + native-module caches, open/closed upvalues, stdin/stdout-blocked
  and natively-parked coroutines, sync payloads, exit handlers, and the C++ call-result
  retainer set.
- ATUI native modules hold no persistent GC slots (raw `CellBuffer*` in `__ctx` only);
  the pty module has no threads and never touches slots outside the safepoint quorum.
- `AnsiLexer::Feed` bytecode: per-instruction refcount balance verified against the `-c` dump.
- The `CallFunctionAndReturn` untraced-result window (`core/eval.cc:418`) is pool-thread-only;
  not reachable in this session shape (pure bytecode driver, coroutine on an executor).

## Remaining candidate classes
1. **Sweep-live free (mark-roots gap)**: SweepPhase frees unmarked Objects regardless of
   refcount (gc.cc SweepPhase; only String/Bytes get the refcount>0 keep-alive). A list held
   somewhere the marker cannot see (or a cycle member whose holder is invisible) is freed under
   a positive refcount. The holder's next slot op then unrefs freed memory.
2. **Refcount double-unref (arithmetic bug)**: a missing `GcRef` on some copy path lets the
   count hit zero early. The second owner's unref then touches freed memory.

The original log predates the free-path/sweep-live rings, so the two cannot be told apart
retroactively. Both are now instrumented (see below).

## Instrumentation added (commit `5e594096`)
- **Sweep-live ring**: SweepPhase records every unmarked non-string object freed with
  `refcount > 0` (node, count, className) into a fixed 16-entry ring; every dead-object bust
  replays it as `[CRASH] recent sweep-live frees`.
- **Free-path tag**: the recent-frees ring tags each free `path=sweep` (GC sweep) vs `path=rc`
  (refcount destroy).
- Both replay into every `[SLABDEAD]`/`[SLABCANARY]`/bust dump. They are gated behind
  `AL_MEM_DEBUG=1` (zero cost otherwise). Validated: a self-referencing list cycle fires
  `[SWEEPLIVE] ... cls=list count=1`; cycle-free churn stays silent.

## Soak results (synthetic harness does NOT reproduce)
- Idle-input soak (arrows/mouse/Enter batches, 20 s gaps): 98 batches / 35 min — PASS.
- GC-stress soak (`AL_GC_THRESHOLD=20000` + `AL_MEM_DEBUG=1` + `AL_FRAME_REC=1`):
  157 batches / 30 min — PASS.
The real-session crash needed ~32 min of genuine interactive use; the metronomic synthetic
driver never triggered it.

## Impact
Stochastic dead-object abort (or silent UAF without the detector) in long interactive sessions
of downstream pty apps. No reproduction outside real interaction cadence so far.

## Reproduction / monitoring
Run the downstream app with the probes enabled and wait for the next bust; the dump then
classifies the root cause on its own:

```
AL_MEM_DEBUG=1 AL_FRAME_REC=1 AL_MODULE_PATH=<atui-native-lib> $AL_BIN main.al
# on [SLABDEAD]:
#   victim listed in "[CRASH] recent sweep-live frees"  -> class 1 (mark-roots gap)
#   victim only in "[CRASH] recent frees ... path=rc"   -> class 2 (refcount arithmetic)
#   FRAMEREC ring names the exact instruction site
```

Synthetic drivers (no repro, kept for regression watching): soak under
`/tmp/fa_idle_soak.al` conventions: pty-spawned FA session, sporadic key batches, bust scan on
capture (`[SLABDEAD]`/`[SLABCANARY]`/`AddressSanitizer`).

## Root-cause direction
Once classified: for class 1, audit the holder class named by the sweep-live ring (className +
count) against every C++-local/persistent holding path in that session; for class 2, diff the
victim's expected owner set (from FRAMEREC context) against the refcount arithmetic at the
`path=rc` free site.
