# 设计立项：异常传输层重设计（C++ 异常 → 解释器原生传输）

- **状态**: 提案（待评审）
- **日期**: 2026-11-01
- **分类**: 运行时 / 解释器核心
- **预期收益**: throw_propagate -50% 以上（481ms → ~200ms）；try_catch_hot 同比；异常密集业务负载整体受益
- **风险等级**: 高（触及全部 217 个 throw 位点的传输语义与中间帧 RAII 契约）
- **前置**: 无硬依赖；建议在 #233/#239 收口后启动（GC 记账稳定是重构安全网）

## 1. 背景与证据

### 1.1 现状

ALang 异常的传输**骑在 C++ 异常机制上**：指令处理器（InstThrow / 各运行时错误位
点）以 `throw RuntimeError(...)`（C++ 异常）发起，经 Itanium C++ ABI unwind 到
`RunCoroSlice` 的 `catch (Exception &)`（`lang/c/vm/core/coro/slice.cc:1366`），
再由 VM 自有的 `exceptionHandlers_` 栈（`coro_types.h:74`——catchPc / 栈深 / 帧深
/ finally 标记）完成 ALang 层的着陆。

采样证据（throw_propagate，2026-11-01，静机）：

```
InstThrow 120/127 主线程样本（94%），其中：
  __cxa_throw                → 89
    _Unwind_RaiseException   → 38（phase2 清理 + personality + unw_set_reg）
    __gxx_personality_v0     → 10
  （其余为 phase1 搜索与 .eh_frame/DWARF 解析）
VM 侧 prep（ExceptionInfo 构造、消息串、filename/lineno 捕获）仅 ~30 样本
```

即：**每次 throw 的成本主体是 C++ ABI unwind 机器**（~400ns/次），VM 自己的语义
工作占比很小。异常被解释器用作跨指令处理器的控制传输——每 throw 一次完整 unwind，
而 ALang 语义只需要"回到最近的 ALang handler"。

### 1.2 为什么当初用 C++ 异常

传输路径穿越多层 C++ 帧（InstXxx handler → RunCoroSlice → RunCoroUntilDone →
Run → 宿主），每层都有需要正确析构的 RAII 对象。C++ 异常免费提供正确的中间析构。
这是正确性上的正确起点，但把 libunwind 的成本永久钉在了异常热路径上。

### 1.3 ALang 层已有的结构（重设计的基础设施）

- `exceptionHandlers_`（VMExec）：ALang handler 栈——catchPc、恢复栈深/帧深、
  codeIndex 陈旧性检查、finally 标记。**ALang 层的着陆逻辑已完全自持**。
- 切片边界已统一处理异常（`slice.cc:1366` catch → handler 分派 → 重调度）。
- `savedExceptionHandlers` 的协程换出/换入协议（slice.cc:277-289）。
- 跨协程的异常值传递（`.result` 幂等重抛族）有成熟守护。

## 2. 目标与非目标

**目标**：
1. 异常传输成本从 ~400ns/throw 降到 ~50ns 以内（longjmp 级）；
2. 保持全部现有异常语义：catch/finally 着陆、栈/帧恢复、跨协程 `.result` 重抛、
   模块级裸 rethrow 的类型/消息/退出码保真（SPEC 12 章）；
3. 中间 C++ 帧的资源零泄漏（TempRootGuard/ContainerGuard/锁/文件句柄）。

**非目标**：
- 不改 ALang 语言的异常语义（SPEC 8/12 不动）；
- 不追求 C++ 异常的完全移除（native 模块边界与宿主嵌入路径可保留 C++ 异常作为
  兜底传输——见 §4.4）。

## 3. 方案候选

### 方案 A（推荐主案）：setjmp/longjmp + 受保护 C 栈记账（Lua 式）

**机制**：
1. `RunCoroSlice` 进入分发循环前，对**每个活跃 ALang handler**（`exceptionHandlers_`
   栈顶起）安装一个 `JmpBuf`（`setjmp`），登记到 per-exec 的 `jmpChain_`（跳转点
   栈，与 exceptionHandlers_ 同步压/弹）；
2. throw 位点改为 `TrThrow(ex)`：登记异常值到 `E().thrownValue_`（已有字段）→
   `longjmp(jmpChain_.top(), tag)`；
3. 着陆点：setjmp 返回 tag → 弹 jmpChain_ 与 exceptionHandlers_ 至 handler 层级 →
   恢复栈深/帧深（复用现有 landing pad 逻辑）→ 跳 catchPc。

**中间帧 RAII 的补偿——受保护栈（关键设计）**：
longjmp 跳过中间 C++ 帧的析构。清点传输路径上的 RAII 资产（`grep -c
TempRootGuard|ContainerGuard` = 58 位点 + 各 handler 的 Slot 局部）：

| 资产 | 现状 | longjmp 后 | 补偿 |
|---|---|---|---|
| TempRootGuard（GC 临时根） | 析构即 RemoveTempRoot | 跳过 → 根滞留 | **不补偿**：根只多不少，下次 DrainDeferredTempRoots/teardown 清——过保留方向安全 |
| ContainerGuard（容器锁） | 析构即解锁 | 跳过 → **死锁风险** | 锁不可滞留：改保护区为**计数式**（disable 计数 + 显式 unlock 清单），longjmp 着陆点统一清算 |
| Slot 局部（C++ 栈上） | 析构即 GcUnref | 跳过 → rc 滞留 | per-exec **slot 债券表**：跨 throw 窗口的 Slot 局部登记（仅限传输路径上的少数函数——见 §5 帧清单），着陆点统一 GcUnref |
| mut_ 等普通 mutex | 析构即解锁 | 跳过 → 死锁 | 同 ContainerGuard 计数式方案 |

**帧清单纪律**：允许被 longjmp 穿越的 C++ 函数构成**封闭清单**（RunCoroSlice →
InstXxx → 内建/内联两层），清单内函数禁止新增无补偿的 RAII；清单外（call.cc 的
RunClassInit、native 回调等深层）保持 C++ 异常路径——两级传输并存，`TrThrow` 按
清单深度选择。

**协程边界**：jmpChain_ 挂 VMExec（与 exceptionHandlers_ 同生命周期），切片换出
时随 exceptionHandlers_ 一起保存/恢复（复用 slice.cc:277-289 协议）。

### 方案 B（备选）：返回码 + 显式检查（CPython 式）

所有可能 throw 的指令处理器改 `Result<>` 返回或 `E().pendingException_` 出参 +
调用方显式检查。**优点**：无跳转、RAII 完全显式、对 TSan 最友好。**缺点**：217
个 throw 位点 × 全部内部调用链的签名改造；每指令加一条检查分支（分发地板上再
+2-3%）；工作量约为方案 A 的 3 倍。仅当方案 A 的受保护栈记账在评审中被否决时
启用。

### 方案 C（基线对照）：维持 C++ 异常 + VM 侧削减

InstThrow 的 VM prep 已占比很小（~30/120 样本），可削减面：ExceptionInfo 的
filename/lineno 捕获节流、消息串 SSO 化。收益上限 ~25%，作为方案 A 落地前的
对照基线（A 的收益必须与 C 的可达收益比较后确认净值）。

## 4. 关键设计与风险

### 4.1 两级传输并存

清单内（可 longjmp 穿越的封闭帧集）走快速路径；清单外（RunClassInit、native
回调嵌套、pool 线程 CallFunctionAndReturn）抛真 C++ 异常——外层 catch 统一后
按需转换为 longjmp 或继续 unwind。`TrThrow` 运行时以帧深度/清单标记判别。

### 4.2 与 GC 的交互

- longjmp 着陆点必须**先过 safepoint 到达**再继续执行（跳过了若干到达点——
  着陆点补一次 `MnEnterSafepointIfRequested`）；
- 受保护栈的 Slot 债券在 GC mark 中必须可见（登记表本身是根结构，或着陆点即清）；
- 异常值 `thrownValue_` 已是 GC 根 ✓。

### 4.3 native 模块与宿主边界

native 回调内部的 ALang 异常：回调帧不在封闭清单内 → 走 C++ 异常路径到回调边界
→ 转换为 LangSlot 错误返回（现状契约不变）。宿主嵌入（apy/RunFunctionToCompletion）
同理。两级传输的边界即"封闭清单"的边界。

### 4.4 信号安全与工具链

- longjmp 不安全于信号上下文：crash forensics/看护路径不得经过（现状已隔离 ✓）；
- TSan：longjmp 跨越持有的锁计数会被工具视为死锁风险——受保护栈的锁清算需要在
  TSan 注解（现有 `common/tsan_annotate.h` 体系）下声明；
- ASan：longjmp 跳过的帧上有 ASan 侧的容器注解清算——需验证 ASan 构建无假阳
  （mem_suite 全套是验收门）。

## 5. 工作量与里程碑

| 阶段 | 内容 | 预估 |
|---|---|---|
| M1 | 帧清单封闭 + RAII 资产盘点表（逐点核对 58 个 guard 位点） | 1 天 |
| M2 | jmpChain_ + TrThrow + 着陆点（主循环单层先行） | 2 天 |
| M3 | 受保护栈（锁计数 + slot 债券）与清算点 | 2 天 |
| M4 | 协程/嵌套/native 边界接入（两级传输） | 2 天 |
| M5 | TSan/ASan 验证 + 全量门禁 + 性能验收 | 1 天 |

依赖与顺序：#233/#239 收口 → M1-M5。建议特性开关（`AL_EXC_TRANSPORT=legacy|fast`）
双路径共存一个门禁周期，回退有门。

## 6. 验收标准

1. throw_propagate/try_catch_hot 相对方案 C 基线 -40% 以上；
2. 全量 5 轮 + SPEC + UT + mem_suite 绿（ASan 与 Release 双构建）；
3. TSan 无新增告警；
4. 现有 exception/coroutine 全类目零回退（SPEC 12 章全量）；
5. 特性开关回退路径随时可用。
