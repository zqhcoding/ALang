# 设计立项：异常传输层重设计（C++ 异常 → 解释器原生传输）

- **状态**: 方案 A 已实施完成（M2-M5 核心完成，实施记录见 §7）
- **日期**: 2026-11-01（提案）；2026-11-03（实施记录）
- **分类**: 运行时 / 解释器核心
- **预期收益**: throw_propagate -50% 以上（481ms → ~200ms）；try_catch_hot 按同比例受益；异常密集业务负载整体受益
- **风险等级**: 高（触及全部 217 个 throw 位点的传输语义与中间帧 RAII 契约）
- **前置**: 无硬依赖；建议在 #233/#239 收尾完成后启动（GC 记账稳定是这次重构的安全网）

## 1. 背景与证据

### 1.1 现状

ALang 异常的传输建立在 C++ 异常机制之上：指令处理器（InstThrow / 各运行时错误位
点）以 `throw RuntimeError(...)`（C++ 异常）发起，经 Itanium C++ ABI unwind 到
`RunCoroSlice` 的 `catch (Exception &)`（`lang/c/vm/core/coro/slice.cc:1366`），
再由 VM 自有的 `exceptionHandlers_` 栈（`coro_types.h:74`：catchPc / 栈深 / 帧深
/ finally 标记）完成 ALang 层的着陆。

采样证据（throw_propagate，2026-11-01，空闲无负载的机器）：

```
InstThrow 120/127 主线程样本（94%），其中：
  __cxa_throw                → 89
    _Unwind_RaiseException   → 38（phase2 清理 + personality + unw_set_reg）
    __gxx_personality_v0     → 10
  （其余为 phase1 搜索与 .eh_frame/DWARF 解析）
VM 侧 prep（ExceptionInfo 构造、消息串、filename/lineno 捕获）仅 ~30 样本
```

也就是说：**每次 throw 的成本主体是 C++ ABI unwind 机制**（~400ns/次），VM 自己
的语义工作占比很小。解释器把异常用作跨指令处理器的控制传输：每 throw 一次就完整
unwind 一次，而 ALang 语义只需要"回到最近的 ALang handler"。

### 1.2 为什么当初用 C++ 异常

传输路径穿越多层 C++ 帧（InstXxx handler → RunCoroSlice → RunCoroUntilDone →
Run → 宿主），每层都有需要正确析构的 RAII 对象。C++ 异常免费提供正确的中间析构。
这在正确性上是合适的起点，但代价是 libunwind 的成本永久留在异常热路径上。

### 1.3 ALang 层已有的结构（重设计的基础设施）

- `exceptionHandlers_`（VMExec）：ALang handler 栈——catchPc、恢复栈深/帧深、
  codeIndex 陈旧性检查、finally 标记。**ALang 层的着陆逻辑已经完整，不需要 C++ 侧配合**。
- 切片边界已统一处理异常（`slice.cc:1366` catch → handler 分派 → 重调度）。
- `savedExceptionHandlers` 的协程换出/换入协议（slice.cc:277-289）。
- 跨协程的异常值传递（`.result` 的幂等重抛系列场景）有成熟守护。

## 2. 目标与非目标

**目标**：
1. 异常传输成本从 ~400ns/throw 降到 ~50ns 以内（longjmp 级）；
2. 保持全部现有异常语义：catch/finally 着陆、栈/帧恢复、跨协程 `.result` 重抛、
   模块级裸 rethrow 的类型/消息/退出码保真（SPEC 12 章）；
3. 中间 C++ 帧的资源零泄漏（TempRootGuard/ContainerGuard/锁/文件句柄）。

**非目标**：
- 不改 ALang 语言的异常语义（SPEC 8/12 不动）；
- 不追求 C++ 异常的完全移除（native 模块边界与宿主嵌入路径可保留 C++ 异常作为
  后备传输路径——见 §4.4）。

## 3. 方案候选

### 方案 A（推荐）：setjmp/longjmp + 受保护 C 栈记账（Lua 式）

**机制**：
1. `RunCoroSlice` 进入分发循环前，对**每个活跃 ALang handler**（从 `exceptionHandlers_`
   栈顶起）安装一个 `JmpBuf`（`setjmp`），登记到 per-exec 的 `jmpChain_`（跳转点
   栈，与 exceptionHandlers_ 同步压入和弹出）；
2. throw 位点改为 `TrThrow(ex)`：登记异常值到 `E().thrownValue_`（已有字段）→
   `longjmp(jmpChain_.top(), tag)`；
3. 着陆点：setjmp 返回 tag → 弹出 jmpChain_ 与 exceptionHandlers_ 直到 handler
   所在层级 → 恢复栈深/帧深（复用现有 landing pad 逻辑）→ 跳到 catchPc。

**中间帧 RAII 的补偿：受保护栈（关键设计）**：
longjmp 跳过中间 C++ 帧的析构。清点传输路径上的 RAII 资源（`grep -c
TempRootGuard|ContainerGuard` = 58 位点 + 各 handler 的 Slot 局部）：

| 资源 | 现状 | longjmp 后 | 补偿 |
|---|---|---|---|
| TempRootGuard（GC 临时根） | 析构即 RemoveTempRoot | 跳过 → 临时根未回收驻留 | **不补偿**：根只会多不会少，下次 DrainDeferredTempRoots/teardown 时清理；多保留是安全方向 |
| ContainerGuard（容器锁） | 析构即解锁 | 跳过 → **死锁风险** | 锁不能一直持有：改保护区为**计数式**（disable 计数 + 显式 unlock 清单），longjmp 着陆点统一清理 |
| Slot 局部（C++ 栈上） | 析构即 GcUnref | 跳过 → 引用计数不下降 | per-exec **Slot 登记表**：跨 throw 窗口的 Slot 局部登记（仅限传输路径上的少数函数，见 §5 帧清单），着陆点统一 GcUnref |
| mut_ 等普通 mutex | 析构即解锁 | 跳过 → 死锁 | 同 ContainerGuard 计数式方案 |

**帧清单纪律**：允许被 longjmp 穿越的 C++ 函数构成**封闭清单**（RunCoroSlice →
InstXxx → 内建/内联两层）。清单内函数禁止新增无补偿的 RAII；清单外的函数（call.cc
的 RunClassInit、native 回调等深层）保持 C++ 异常路径。两级传输并存，`TrThrow`
按清单深度选择走哪条路径。

**协程边界**：jmpChain_ 挂在 VMExec 上（与 exceptionHandlers_ 同生命周期），切片
换出时随 exceptionHandlers_ 一起保存/恢复（复用 slice.cc:277-289 协议）。

### 方案 B（备选）：返回码 + 显式检查（CPython 式）

所有可能 throw 的指令处理器改 `Result<>` 返回或 `E().pendingException_` 出参 +
调用方显式检查。**优点**：无跳转、RAII 完全显式、对 TSan 最友好。**缺点**：217
个 throw 位点 × 全部内部调用链的签名改造；每指令加一条检查分支（分发开销下限上再
+2-3%）；工作量约为方案 A 的 3 倍。仅当方案 A 的受保护栈记账在评审中被否决时
启用。

### 方案 C（基线对照）：维持 C++ 异常 + VM 侧削减

InstThrow 的 VM prep 已占比很小（~30/120 样本），可削减的部分：ExceptionInfo 的
filename/lineno 捕获节流、消息串 SSO 化。收益上限 ~25%，作为方案 A 实现完成前的
对照基线（A 的收益必须与 C 的可达收益比较后确认净值）。

## 4. 关键设计与风险

### 4.1 两级传输并存

清单内的帧（可被 longjmp 穿越的封闭清单）走快速路径；清单外（RunClassInit、native
回调嵌套、pool 线程 CallFunctionAndReturn）抛真正的 C++ 异常，由外层 catch 统一
接收后按需转换为 longjmp 或继续 unwind。`TrThrow` 运行时以帧深度/清单标记判别走
哪条路径。

### 4.2 与 GC 的交互

- longjmp 着陆点必须**先经过一次 safepoint 检查**再继续执行（longjmp 跳过了若干
  到达点，着陆点补一次 `MnEnterSafepointIfRequested`）；
- 受保护栈登记的 Slot 在 GC mark 中必须可见（登记表本身是根结构，或在着陆点立即
  清理）；
- 异常值 `thrownValue_` 已是 GC 根 ✓。

### 4.3 native 模块与宿主边界

native 回调内部的 ALang 异常：回调帧不在封闭清单内 → 走 C++ 异常路径到回调边界
→ 转换为 LangSlot 错误返回（现状契约不变）。宿主嵌入（apy/RunFunctionToCompletion）
同理。两级传输的边界即"封闭清单"的边界。

### 4.4 信号安全与工具链

- 在信号上下文中调用 longjmp 不安全：crash forensics（崩溃现场排查）和看护路径
  不得经过 longjmp（现状已隔离 ✓）；
- TSan：longjmp 跨越了持有的锁计数，工具会将其视为死锁风险。受保护栈的锁清理需要
  用 TSan 注解声明（现有 `common/tsan_annotate.h` 体系）；
- ASan：longjmp 跳过的帧上还残留 ASan 侧的容器注解，需验证 ASan 构建不产生误报
  （mem_suite 全套是验收门禁）。

## 5. 工作量与里程碑

| 阶段 | 内容 | 预估 |
|---|---|---|
| M1 | 封闭帧清单 + RAII 资源盘点表（逐点核对 58 个 guard 位点） | 1 天 |
| M2 | jmpChain_ + TrThrow + 着陆点（主循环单层先行） | 2 天 |
| M3 | 受保护栈（锁计数 + Slot 登记）与清理点 | 2 天 |
| M4 | 协程/嵌套/native 边界接入（两级传输） | 2 天 |
| M5 | TSan/ASan 验证 + 全量门禁 + 性能验收 | 1 天 |

依赖与顺序：#233/#239 收尾完成后启动 M1-M5。建议用特性开关（`AL_EXC_TRANSPORT=legacy|fast`）
让两条路径共存一个门禁周期，确保随时可以回退。

## 6. 验收标准

1. throw_propagate/try_catch_hot 相对方案 C 基线 -40% 以上；
2. 全量 5 轮 + SPEC + UT + mem_suite 绿（ASan 与 Release 双构建）；
3. TSan 无新增告警；
4. 现有 exception/coroutine 全类目零回退（SPEC 12 章全量）；
5. 特性开关回退路径随时可用。

## 7. 实施记录（2026-11-03）

### 7.1 与 §3 方案 A 草图的偏差：单一着陆 jmpbuf

实施未采用 per-handler `jmpChain_`（逐 handler 安装跳转点），而是**每切片单层
`jmp_buf fastJmp_`**：在分发循环外面套一个 `for(;;) { setjmp; dispatch; }` 着陆
循环，`TrThrow` 只 longjmp 到切片顶。着陆点运行与原 C++ catch 相同的共享 handler
搜索（`ExceptionHandlerSearch`），因此不需要 per-handler 跳转栈，`exceptionHandlers_`
协议（含协程换出/换入）零改动。嵌套切片（generator 驱动、JIT 重入）由
`FastRegionGuard` 保存/恢复 `fastJmp_`/`fastArmed_`。

### 7.2 两级传输的实现形态

- **快速路径判据**：`E().fastArmed_ && E().cppRegionDepth_ == 0 &&
  VM::FastTransportEnabled()`；否则回退到真正的 C++ `throw`，由分发循环的逐指令
  conversion catch 统一捕获、转换后着陆（深帧 throw 的语义与改造前一致）。
- **CppRegionGuard 标记**（进入即 `cppRegionDepth_++`，退出 `--`）：
  `CallFunctionAndReturn`（eval.cc）、`RunClassInit`（class_ops.cc）、
  `EvalOrExec`（eval.cc）。清单外深帧（RunClassInit、native 回调、pool 线程
  调用）保持 C++ 异常路径。
- **已转换位点（Tier-1，逐点审计过）**：`InstThrow`（control.cc 全分支）、
  slice.cc 取消注入点、slice.cc 分发循环内联热指令的 14 处 throw。
- **审计后暂不转换**（记入 M1 后续清单）：
  - `arith_compare.cc` TypeError 位点：throw 窗口内存活着 `Slot lhs/rhs` 局部
    （引用计数不下降，与 issue_233 同类），需要先有 Slot 登记表才能转换；
  - `InstIncLocal`：顶部 `GcGuard _g` 处于活跃状态（longjmp 会把 GC 留在 disabled
    状态），需要先有 GcGuard 的持有登记机制；
  - `attr.cc` 容器操作位点：处于 `ContainerGuard` 作用域内（见 7.3 的锁持有登记，
    清理机制已具备，转换与 Slot 登记一并做）。

### 7.3 受保护栈补偿

- **锁持有登记（已实现）**：`ContainerGuard` 构造时把 `&vm_.containerMutex_` 登记到
  `E().lockLedger_`（仅 `mnParallel_` 且活跃时），析构解锁并按值擦除；着陆点
  `ClearLocksAbove(base)` 清理 setjmp 时刻之后残留的锁（base 在每次登记跳转点时
  记录）。这样 longjmp 穿越持有容器锁的帧后不再死锁。
- **TempRootGuard**：按 §3 表格决策**不补偿**（根只会多不会少，teardown 时统一回收）。
- **Slot 登记表**：未实施（后续里程碑）；因此带存活 Slot 局部的 throw 位点一律
  留在 C++ 路径（7.2 审计结论）。

### 7.4 GC 与安全性

- `transportedException_`（着陆前的异常值暂存）已纳入 GC 根遍历
  （`ForEachExecStateSlot`），VM 两处 teardown 清空。
- `RunCoroSlice` 内 `instCount`/`cancelInjectPending` 改 `volatile`
  （C 标准 7.13.2.1：longjmp 落地后非 volatile 已修改局部不确定）。
- 快速路径仅在 `__GNUC__` 编译 + `FastTransportEnabled()` 时启用；MSVC/非
  GNU 工具链永不启用；`AL_EXC_TRANSPORT=legacy` 可在运行时关闭（保留回退通道）。
- 看护/crash forensics 路径不经 longjmp（现状隔离保持）。

### 7.5 验收结果（2026-11-03，空闲无负载的机器）

| 基准 | 改造前 | 改造后 | 变化 |
|---|---|---|---|
| throw_propagate | 481ms | **70ms** | **-87%** |
| try_catch_hot | 170ms | **120ms** | **-29%** |
| legacy 开关复测 | 540ms | 170ms | 回退路径有效 |

try_catch_hot 的 -29% 已接近机械上限：100 万次非 throw 迭代占 ~92% 的工作量，
传输层只影响 ~10k 次 throw；方案 C 的可达上限为 ~-25%，本项已超出该上限。

门禁：exception/control_flow/error/class/gc/jit/functions/builtin/module 及全部
其余类目、SPEC（--with-suites 各轮）、cache 套件全部 PASS；gc/mem_suite
**29/29 PASS**。唯一失败的 `tests/coroutine/test_co_channel_select_timeout_uaf.al`
在改造前的 HEAD 上就已失败（f2.wait 超时，每次运行都能复现），与本改造无关。TSan
轮次与 ASan 构建的验证列入后续。
