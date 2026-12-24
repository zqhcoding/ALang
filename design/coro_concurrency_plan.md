# ALang 并发机制演进方案（P0–P3 → M:N）

日期：2026-09-16。状态：已定案，按波次实施。
范围：`co`/`yield`/`waitGroup`/调度器/事件循环/阻塞卸载及其后续演进。tensor 相关流程不在本方案范围内。

配套阅读：`reviews/coro_gap.md`（缺口评估与横向对比）、`design/co_mn_parallel_runtime.md`（M:N 影响面分析，下一阶段地基）。

---

## 1. 决策记录

| # | 决策 | 说明 |
|---|---|---|
| D1 | 终态为路线 B：共享内存 M:N（Go 式） | 协程跨多 OS 线程迁移、共享堆。当前 N:1 架构先完成 P0–P3 全部语义建设 |
| D2 | 故障语义 = Go 式 panic/recover | `panic(v)` 绕过 `catch`（finally 照常执行）；`recover()` 仅在 `finally` 内合法。普通 `throw`/`try`/`catch` 行为不变 |
| D3 | 过渡期不提供进程级 worker | 路线 B 已定案，避免引入 API 债；CPU 并行缺口随路线 B 的落地消除 |
| D4 | 语言级不引入裸 OS 线程 | goroutine 式协程是唯一的并发抽象。配套 `AL_CO_MAXPROCS`（随路线 B 引入）与 LockOSThread 逃生舱（有真实用例再暴露） |
| D5 | 命名：并发家族新内建用小写全拼 | `waitAll`/`waitAny`/`channel`/`channelSelect`/`mutex`/`atomic`/`coScope`，跟随既有 `waitGroup`；M:N 演进不改名 |
| D6 | select 用函数式，无新语法 | `channelSelect(cases[, timeoutMs])`；`select` 不保留为关键字 |
| D7 | 新原语的语义按 M:N 下可满足的方式书写 | 实现允许先单线程化（无锁、无内存序），但 FIFO、唤醒顺序、可见性契约按多线程模型定义。新测试不得对跨协程交错时序做硬性断言；单通道 FIFO、close 语义这类结构性性质可以断言 |
| D8 | P3 调度器伸缩性改造（intrusive 队列等）推迟 | 队列结构随路线 B 重写，现在不做 |

## 2. 波次总览与依赖

```
波次1 调度公平性 ──► 波次2 WaitSet/组合子 ──► 波次3 channel/select ──► 波次4 panic/recover+cancel ──► 波次5 mutex/atomic/scope
                                                                                                              │
                 波次6 P3 卫生（独立，随时可插队） ◄──────────────────────────────────────────────────────────┘
```

每一波交付以下内容：VM/compiler 实现、SPEC 修订（`A_LANG_SPECIFICATION.md` §13 与 `tests/SPEC/13_coroutine/`）、行为测试（`tests/coroutine/`），并验证无回归。每个子任务一个提交，message 遵循 `type(scope): summary`。

---

## 3. 波次 1 —— 调度公平性

### 3.1 混合时间片（解释器）

现状：`RunCoroSlice` 按固定的 100 条指令（`kCoroYieldInterval`）切分执行。单条原生指令的代价没有上界，只按指令数切片不公平。

设计：
- 保留 100 条指令的预算，新增时间预算（默认 2ms，常量 `kCoroSliceTimeBudgetMs`）。
- 时间检查只在就绪队列存在其它可运行协程时启用（单协程时零开销）：
  - 每 `kTimeCheckInterval`（64）条指令检查一次 `steady_clock`；
  - 超过预算时置 `coroYieldRequested_`，走既有让出路径。
- 无限循环且没有其它协程时行为不变（不引入时钟读取开销）。

SPEC 修订：§13.3 的时间片描述改为"指令数 + 时间双阈值"，§22.8 常量表补充相应条目。

### 3.2 JIT（即时编译）trace 的 yield 检查

现状：JIT trace 不检查 `coroYieldRequested_`，跑热循环的协程可以一直执行，把其它协程饿死（SPEC §13.11/§22.6.8 已记录该限制）。

设计：
- 在 trace 的循环回边（recorder 标记的 loop back-edge）处插入廉价检查：读当前协程的 `yieldPending` 标志和指令计数，命中就 side exit 回解释器，由解释器执行让出。
- Hook 位置遵守 `docs/agents/jit-recorder-notes.md`：检查放在 trace 编译期生成的代码里，不依赖冷热 handler 不对称路径。
- 单协程时该标志始终为 false，预测几乎全不跳转，预期没有可测回归。以 `benchmark/run.sh --al-only --c-only` 验证，更新 `docs/agents/baselines.md`。

SPEC 修订：§22.6.8 改为"trace back-edge 携带 yield 检查"。

### 3.3 验收（实际交付记录）

- 解释器切片公平性：`tests/coroutine/test_slice_fairness.al`（再以 `.jitoff` 等价跑一遍，结果应相同）。验证热协程与兄弟协程交错运行，兄弟协程完成时热循环仍未结束。
- C++ UT：`tests/ut/coro_slice/`（以 friend 类 `CoroSliceTestAccess` 开测试缝隙）。覆盖 `JitTickShouldYield` 的未武装、未来截止、已过期、blown 四种语义，以及 `sliceDeadlineHit_` 与 `coroYieldRequested_` 相互独立。
- 全量 855/855 通过。同一代码树上做 A/B（开启/关闭新特性）对比 benchmark，无回归（baselines.md 2026-09-16 条目）。

### 3.4 实现要点与踩坑记录（Route B 与后续波次的实现者必读）

1. `coroYieldRequested_` 是一个双重语义标志。它既表示"让出请求"，又是"原生调用已让出、
   恢复时重派发本指令"协议的一部分（`InstCallMethodImm`/`InstLoadLocalCallMethodImm` 看到该
   标志会 `Erase` 插入的栈槽；`CallFunctionAndReturn` 看到它会向原生调用方返回 Void）。
   任何在指令派发前预置该标志的机制，都会破坏正常完成的原生调用的操作数栈。实测症状：
   `assert(fs.exists(...))` 的 assert 内建槽位被错位弹出（"invalid intrinsic"）。因此新增
   独立标志 `sliceDeadlineHit_`（仅切片循环条件消费）与 `coroDeadlineBlown_`（嵌套循环标记）。
2. 外层循环底部的"帧耗尽回收"路径（`returnModuleToCaller` 处理）假设内层循环因指令流
   耗尽而退出。任何新的"未耗尽退出"路径必须先 `break` 掉，否则会把执行到一半的模块帧
   弹出，并把半初始化模块暴露给调用方（实测症状：stdlib/logging.al 初始化中途让出后
   `getLogger`/`levelName` 全部缺失）。
3. JIT 回边 tick（`AL_JIT_TICK=1`，默认关闭）：全局计数器 `gJitLoopTickCounter` +
   `LangJitLoopTick` + 专用让出 exit（`kJitLoopTickYieldExitId`，`HandleJitSideExit` 对其
   跳过驱逐）。已知问题：arm64 上启用后 trace 内的迭代进度不保持（循环变量每次让出只前进
   ~1）。已排除的嫌疑：寄存器池改动（已回滚，`kMaxGpRegs` 必须与池大小一致，此前有
   off-by-one 越界读垃圾寄存器）、补丁时序（`loopBodyStart` 必须在 check 发射之前捕获，
   否则回边跳过检查）、慢路径保存/恢复（已验证与问题无关）、空 helper（无 VM 访问时正常）。
   嫌疑集中在让出 exit 的恢复路径与 helper 内 VM 状态访问的交互，待后续专项排查
   （lldb 断点 + 单步 trace 循环）。
4. kMaxGpRegs 与池大小必须同步（x86 Win 8 / Linux 10、ARM64 25）。池缩减时忘改
   边界常量会导致分配越界（读到垃圾寄存器），且没有任何报错。

---

### 波次 3 交付记录

- `channel(cap)` / send / recv / tryRecv / close / len / closed 全部实现。FIFO 顺序、
  会合交接（消费标记 + 重派发清理协议）、close 唤醒语义，均由
  `tests/SPEC/13_coroutine/12_channel/` 与 `tests/coroutine/test_channel_basic.al` 测试固定。
- `channelSelect(cases[, timeoutMs])`：轮询式实现（5ms 定时唤醒重扫，case 顺序决定优先级），
  recv/send case 与超时返回 `[-1, void]` 由 `test_channel_select.al` 测试固定。已知限制：
  轮询式 select 不参与直接会合，挂起中的 select 不与挂起中的 send 直接交接；绝对
  deadline 存于 select state（轮询不重置超时）。M:N 迁移时替换为等待者注册式实现。
- 协议要点：waiter 条目采用"标记消费 + 重派发清理"，不得弹出条目后再重派发，否则发送者会二次
  发送。交接只针对未消费条目。close 不触碰已交付条目。

### 波次 4 交付记录（cancel 交付机制的重要修正）

- c.cancel() 的 CancelledError 注入不能放在外层 dispatch try。注入点抛出会直接进入
  C++ catch，置 exceptionHit 后按故障处理，绕过协程自己的 handler 搜索。也不能用逐指令的
  成员门控（`hf->cancelRequested` 每指令读取，实测全行基准 +5~12% 回归，与波次 1 同因）。
- 最终机制：slice start 一次性捕获 `cancelInjectPending = hf->cancelRequested`
  （非 const，注入后清零），注入点放在内层指令 try 的顶部（handler 搜索可见）。取消
  延迟 ≤ 1 slice（100 指令）。一次性语义必须配对 `cancelInjectPending = false`，否则
  catch 变量的下一条指令会再次注入，异常逃逸。
- 性能：同树 A/B 无回归（recursive_local 506 vs 501、binop_int 105 vs 103、cmp_jump
  64 vs 64）。

### 波次 6 交付记录

- `coroutines()` 内省：返回调度器跟踪的协程句柄列表，不含主协程。
- BlockingWorkQueue：worker 数 `AL_BLOCKING_WORKERS`（默认 4，1..64），队列上限 1024。
  队列饱和时告警并内联执行，onComplete 仍经事件循环回投。
- http：每请求裸线程改为提交到共享 BlockingWorkQueue（libhttp 链接
  modules/common 的队列源）。libhv loop 重构未做，记录为备选。
- 生成器（yield 表达式化）未在本波次交付：需要 parser/compiler/VM 三层联动
  （yield 语句与生成器 yield 的语义分化），独立立项，见下方 Route B 前工作。

### 波次 5 交付记录

- `mutex()`：非重入，所有权按 FIFO 转移（unlock 直接移交所有权，唤醒者重派发时仅做验证）。
  遇到的问题：唤醒者重派发时若再"取锁"，会与 unlock 之后的新加锁竞争（实测 balance=0），
  所以所有权必须在 unlock 点转移。
- `atomic(v)`：get/set/add/swap/cas。这是对 SPEC 13.5 counter++ 竞态的官方解法。
- `coScope()`：run(fn)（闭包捕获状态）与 wait([timeout])，wait 支持 join、fail-fast（任一
  成员失败立即取消其余成员）、超时取消三种语义。SpawnCoroFromStack 从 InstCo 提取，
  InstCo 与 coScope.run 共用 spawn 路径。
- 以上行为由 `tests/SPEC/13_coroutine/13_sync_structured/` 与
  `tests/coroutine/test_mutex_atomic_scope.al` 测试固定。

### 波次 6 收尾补充

- wait_all/wait_any 的 SPEC 测试改为由 yield 推进的协程，去掉 sleep/worker 竞态窗口，
  20 次连跑 0 失败。原来的 sleep 版本在 SPEC runner（stdin=/dev/null + 前序测试状态）下
  3/5 次触发波次 2 已知缺陷的 30s 挂起。该已知缺陷本身仍未修复。
- test_http_timeout 依赖 SPEC runner 的 delay_server（端口 19199），standalone 运行时
  ConnectionRefused 属预期，不是回归。
- 测试计数：861（855 基线 + 6 协程新增）。

### 任务 4 交付记录（issue 3 生成器，已交付）

按五步方案实现完成。语义分化的最终形态与原方案略有出入，是实现之后修正的结果：

- 语义分化：带值的 `yield expr` 是生成器 yield；裸 `yield` 仍是协作式协程让出，行为
  不变。一个函数是否为生成器，由是否存在带值 yield 静态决定
  （`Code.isGenerator`，字节码缓存 v4 序列化）。因此"只有裸 yield 的生成器"不存在，
  需要产出空值的生成器要写成 `yield Void()` 这类表达式。
- 解析：`yield` 的可选值表达式必须起始于同一行（先跳过同行注释 token）。
  初版照抄 throw 的可选值解析，会跨行取走后续表达式，导致 7 个既有测试回归：
  `yield` 后随的语句行被吞为产出值，求值时机前移。正确的语义是 yield 位于行尾即语句结束。
- 调用路径：CallCode（直接调用）、类方法表路径（含 this 绑定）、attr-callable
  路径、CallFunctionAndReturn（JIT 方法调用/module API）四处拦截 isGenerator
  Code：建 root+func 帧（复用 MakeCoroRootFrame，从 SpawnCoroFromStack 提取），
  状态为 CORO_SUSPENDED，不入 readyQueue_，包装为 generator 对象
  （Object.generatorHf，GC（垃圾回收）的 pin/unpin 于析构与 gc.cc 子槽清理）。
- 驱动：DriveGeneratorStep 循环调用 RunCoroSlice，直到 generatorYielded（Inst_Yield
  offset=1 时把栈顶移入 hf->result）或 DONE（抛 StopIteration，return 值并入消息）。
  处于 WAITING（体内阻塞 I/O）时泵事件循环（blockingPump + RunEventLoop + 恢复扫描）。
  保存并恢复 currentCoro_，支持协程内嵌套 next()。
- 协议接入：next()/iter() 方法（两处方法分派钩子）；iter() 内建返回
  IteratorGenerator（container=GcRef 的 HeapFrame）；next() 内建直接步进；
  InstForInAdvance 增加生成器对象分支；enumerate() 扩展为接受迭代器/生成器源
  （lazy IteratorEnumerate 路径）；map/filter 经 iter(gen) 即可使用。
- 顺带修复一个既有缺陷：协程故障重抛时丢失类型化异常的值槽
  （`throw Exception("x")` 在协程内经 .result/next 抛出后，type 退化为
  RuntimeError）。重抛现在携带 SlotException 值，裸值仍按原契约转 RuntimeError。

测试：tests/coroutine/test_generator.al（12 项断言：next/for-in/iter/内建/
组合子/参数绑定/方法 this/co 拒绝/裸 yield 不变异/阻塞体/异常传播）；
SPEC 13.9.1 tests/SPEC/13_coroutine/9_yield/1_generator/。全套 881/881。

### 任务 3 修复记录（issue 2 JIT tick，已修复）

`AL_JIT_TICK=1` 下热循环崩溃/挂起。用复现脚本（函数帧内 200 万次 while 累加）
确认了两个独立缺陷，均已修复：

1. 游离补丁破坏 prologue：`EmitLoopTickSlowPath` 的 DEBUG 桩从不设置
  `loopTickSlowBcondPatchInsn_`（保持 0），`Compile()` 仍无条件对其调用
  `PatchBcondOffset`，把指令 0（prologue 的 `SUB SP, SP, #384`）改写成了
  B.cond。此后每个循环 trace 的栈帧不再分配，SP 相对写入踩踏调用方栈帧，
  造成 SIGBUS/pc=0。反汇编比对证实：关闭 tick 时首指令是 `SUB SP`，开启后变成
  `B.NE`。真实慢路径落地后，该补丁有了正确目标，问题随之消失。
2. ARM64 SUB 不置标志位：回边检查用 `SUB X17, X17, #1` + `B.EQ`。x86 的
   SUB 会置 ZF，ARM64 的 SUB 不会，`B.EQ` 测到的是循环体上一条比较的残留标志，
   慢路径几乎每次检查都触发（采样显示 96% 时间耗在 LangJitLoopTick 及其内部
   steady_clock::now；插桩确认 helper 入口 counter=4095 时仍被分支）。修复：emitter
   新增 `EmitSubsRegRegImm`（SUBS 置 NZCV），检查改用 SUBS。

同时补齐真实实现。慢路径按既有 helper 调用模式：`EmitSaveCallerSavedRegs` 落
池寄存器，`BLR LangJitLoopTick`，X17 暂存返回值，恢复寄存器，走 `CBZ/CBNZ` 语义的
`CMP+B.NE`，无让出则 `B` 回到检查。`LangJitLoopTick` 无条件重置计数器，否则
yield 退出后计数器停在 0，检查只在等于 0 时触发，后续 tick 的检查永远不再执行；
让出判定经 `VM::JitTickShouldYield()`。验证：复现脚本结果正确且 0.01s 完成；
`test_slice_fairness.al` 在 `AL_JIT_TICK=1` 下通过（热循环协程经 tick 让出，
兄弟协程仍能获得调度，不会被饿死）。x86_64 SysV/Win64 两条慢路径为手写实现，
但从未在真实 x86 硬件验证，需 Linux x64 / Windows 环境交叉验证后才能考虑默认开启。

注：排查中发现的 `test_coscope` 20s/5s 退出方差与 shutdown 排空竞态为既有问题
（stash 对照 2/10 vs 3/10，与本次改动无关），后随阻塞泵截止竞态一并修复（见
已知缺陷节 ⑤）。

### 任务 2 交付记录（issue 1 交付加固 + 残余竞态）

已修复/加固：
- RunEventLoop 的等待改为有界（epoll_wait/kevent 250ms），并在循环内加
  FireExpiredTimers 扫描：丢失的 one-shot（一次性）定时器事件能在 250ms 内被
  软件扫描重新投递。
- RunCoroUntilDone 阻塞泵返回后补恢复扫描（ProcessPosts + FireExpiredTimers）。
- /dev/null 重复 EOF：首次 EOF 投递哨兵后摘除 stdin watcher，不再无限循环重启泵。

效果：flake（偶发失败）复现脚本（sleep-based wait_all + 超时组合，stdin=/dev/null）的挂起
从 5/30 降到 2-3/30。残余竞态（约 10%）已定位到 sleep 恢复协议：采样栈固定为
`waitAll → RunCoroUntilDone(Mk2) → RunEventLoop → kevent`，且 10s 定时器事件已被投递
（trace ident=256 delivered）、slow 的 200s 定时器已注册（id=257）、deadline 定时器已
注册并投递（id=258）。也就是说，首个 waitAll 的 sleep 恢复协议（resumeContext 传递）
偶尔失效，协程在 sleep 的重派发上无限循环（30s = 3 × 10s sleep 周期）。resume 机制
（api->resumeContext 由 coroResumingNative 门控）在所有现有 sleep 测试中都正确，失效
窗口需要一个专门的排查会话，在 `api->resumeContext` 赋值处下 lldb 断点定位。复现配方：
`/tmp/alang_tmp_orig.al`（sleep-based wait_all + 0.01s 超时组合，stdin=/dev/null，
约 1/20 挂起）。

### 已知缺陷（专项排查结论汇总，2026-09-17 完成收尾）

专项排查的问题已全部处理完毕，没有遗留：

- 已修复：① 完成交付加固（任务 2：有界等待 + 恢复扫描 + EOF 摘除）；
  ② cancel/coScope 的 I/O 停车场景取消（CoroForceWake）；③ JIT tick（任务 3，含
  ARM64 SUBS 修复与游离补丁修复）；④ 生成器（任务 4）；⑤ sleep 恢复协议竞态。
  交付加固后仍残余约 10% flake，经恢复链插桩推翻了"resumeContext 丢失"的假设。
  真正的缺陷是：RunCoroUntilDone 的阻塞泵在截止期限剩余不足 1ms 时，把
  remainingMs 截断为 0，不武装任何定时器，却仍进入阻塞事件循环，没有任何东西能
  使它停止，线程从此永久卡死。修复：remaining 下限 1ms；无法武装定时器时跳过
  阻塞循环，交由循环顶检查抛 TimeoutError。复现配方挂起率 8/20 → 0/70
  （macOS 全套 881/881）。
- 跨平台 JIT tick 验证（2026-09-17）：Linux Deepin x64（gcc 12.3）与
  Windows 11（MSVC 2022）均完成真实硬件验证。AL_JIT_TICK=1 热循环复现、
  test_slice_fairness（tick 让出生效）、生成器/通道/panic 全部通过；
  Linux 全套 881/881（tick 开启）；Windows 全套 874/880，6 个失败项在
  tick 关闭下完全相同（extern pin/stdout 控制台锁/pty 等 Windows 平台既有
  差异，与 tick 无关）。x86_64 SysV 与 Win64 两条慢路径验证通过。
- 顺带发现并修复（跨平台构建暴露）：AST 节点池（NewStmt/NewExpr）malloc 复用
  未清零，布尔标志（如 Assign.isConst）读到陈旧字节，gcc 布局下普通赋值被
  误判为 const 声明，fibonacci 样例编译失败。改用 calloc。

### 遗留事项（2026-09-18 完成收尾）

任务收尾：
- 上游 4 提交（stdout 排空 x2、字符串下标锚点缓存、pty 回归测试）审计完成：
  与本专项改动无重叠、无语义冲突。d9f4414a 为 rebase 产生的孤儿提交，其修改
  已人工 review 确认无问题，不再追查。
- SPEC 一致性收尾修订（随本节同仓提交）：§13 补记 `.cancel`（13.2.3）与
  panic/recover（13.6.1）；§13.11 限制表刷新（取消机制已交付，JIT tick 经三架构
  验证后去掉"已知问题"表述）；§27 异常目录修正（TimeoutError 归位 RuntimeError，
  补 CancelledError/ChannelClosedError）；§24.7 补 AL_JIT_TICK/AL_BLOCKING_WORKERS。

跨平台遗留（复验暂缓，恢复时机待定）：
- Windows 平台既有失败 6 项（tick 开/关一致，非本专项引入，属 Windows 平台专项）：
  extern_shadow_bytecode、extern_warning_pins、coro_panic_fatal、co_stdout_lock、
  co_stdout_starvation、pty_setrawmode_reapply。
- 上游 stdout 排空改动合入后，Windows 的 stdout 用例（co_stdout_lock/
  co_stdout_starvation）未在合并态复验；Linux 全套未在合并态补跑。
- 远端环境备忘：Linux ssh2（Deepin x64 / gcc 12.3 / 无 sudo / OpenSSL 自建于
  thirdparty/openssl，BUNDLE_OPENSSL=1）；Windows ssh3（MSVC 2022 / 16 核，
  schtasks 不可靠，同步 powershell -File run_build.ps1 / run_suite.ps1 可行）。
- 本地基线 @ac8f8ada（macOS）：910 项中 901 过、9 失败。失败项全部是上游审计新增的
  已知缺陷回归测试集（reviews/issues/ 下 issue_64..71 对应：augassign 下标、not 真值、
  list minmax/store-oob、dict for-in/list-key、操作符诊断、slice 诊断、
  str/float tostring），非本专项引入；Route B S1 验收以该清单为差异基线。

coro 任务遗留（设计性限制，非缺陷）：
- channelSelect 为轮询式实现（已按 M:N 就绪语义书写，替换留待迁移时进行）。
- 协作式调度无抢占；JIT tick 仍默认关闭（已三架构真机验证）。
- Route B（M:N 迁移）为下一阶段：阶段划分与影响面见 design/co_mn_parallel_runtime.md；
  S3 启动前需定案语义决策点（嵌套 `.result` 跨线程语义、生成器 M:N 处理、
  panic/recover 展开协议、watchdog 判定）；字符串下标锚点的 mutable 字段
  （6fa9fd5c）需在 M:N 复查。

## 4. 波次 2 —— WaitSet 基座 + 组合子/超时

### 4.1 WaitSet 调度原语

调度器新增通用多源等待：当前协程可以挂起在 N 个"可等待对象 + 可选 deadline"上，任一源就绪或到期即唤醒。这是超时、`waitAny`、波次 3 select、波次 4 取消共同依赖的基础。

- 数据结构：`WaitSource { kind, void *target }` 加 deadline；协程进入 `CORO_WAITING`，WaitSet 登记在各源的等待者列表。
- 唤醒：源完成时调用 `CoroUnblock`（复用既有回调机制）；到期由 event loop timer 驱动。
- 唤醒后必须把 WaitSet 整体注销，其它源上的残留登记要清理干净。
- M:N 兼容：等待者列表 FIFO、唤醒顺序确定（按登记序），契约按多线程模型书写。

### 4.2 API

| API | 语义 |
|---|---|
| `waitAll(list[, timeoutMs])` | 等待全部完成，返回结果列表，顺序同入参。任一协程故障时幂等重抛该故障（同 `.result` 契约）。超时抛 `TimeoutError`。已完成的不再取消：见 D 决定，超时不中断子协程，仅本调用抛错 |
| `waitAny(list[, timeoutMs])` | 返回第一个完成协程在 list 中的索引（int）。同时完成时取登记序最小者。全部故障不拦截，返回先完成者的索引，其 `.result` 语义照旧。超时抛 `TimeoutError`，空列表抛 `ValueError` |
| `c.wait([timeoutMs])` | 句柄方法，等价于带超时的阻塞读 `.result`。超时抛 `TimeoutError`，协程本身不受影响，之后仍可 `.result` 或再 `.wait` |
| `TimeoutError` | 新异常类，父类 `RuntimeError` |

`.result` 保持无参属性不变（语法上是属性，不能带参）。

SPEC 修订：§13.2 新增子节（wait/waitAll/waitAny/TimeoutError）；`tests/SPEC/13_coroutine/` 下建立对应的 `####` 级用例。

---

## 5. 波次 3 —— channel + channelSelect

### 5.1 类型与构造

- `channel(cap=0)`：`cap=0` 无缓冲（rendezvous），`cap>0` FIFO 缓冲，`cap<0` 抛 `ValueError`。
- 值类型名 `"channel"`；新 GC 值类型 `kTagChannel`（Slot 标签 0xFFF6 域内取号）。
- 底层：`ChannelData`（GC 堆对象），缓冲用 `std::deque<Slot>`（GC 引用经 GcRef 计数），等待者列表（发送者/接收者各一，FIFO）。

### 5.2 方法语义（M:N 就绪书写）

| 方法 | 语义 |
|---|---|
| `.send(v)` | 有接收者等待时直接交接（跳过缓冲）；缓冲未满时入队；否则挂起当前协程至可发送。close 后 send 抛 `ChannelClosedError`（Go 式 panic 等价物，波次 4 后映射为 panic） |
| `.recv()` | 有缓冲或有等待发送者时取值；空且 open 时挂起；close 且空时抛 `ChannelClosedError` |
| `.tryRecv()` | 立即返回 `[value, ok]`。ok=false 表示 close 且空（Go 的 `,ok` 形式）。永不挂起 |
| `.close()` | 关闭。唤醒全部等待的发送者（它们抛 ChannelClosedError）与接收者（缓冲剩余值先消费，耗尽后 recv 抛错）。重复 close 幂等返回 |
| `.len()` | 当前缓冲元素数（无缓冲时始终为 0） |
| `.closed` | 属性，bool |

交接顺序契约（D7）：单方向严格 FIFO；`len()>0` 的 channel 上 close 后，recv 先排空缓冲再报错；多接收者竞争时按挂起序唤醒。

### 5.3 channelSelect

`channelSelect(cases[, timeoutMs])`：
- `cases` 是 list，每项为 `[ch, "recv"]` 或 `[ch, "send", value]`。空 list 或非法项抛 `TypeError`。
- 返回 `[index, value]`。index 是就绪 case 在 cases 中的下标；recv 就绪时 value 是收到的值，send 就绪时 value 为 void。就绪判定按 cases 登记序扫描，结果是确定的，不是随机选择。
- 没有就绪 case 时挂起。超时返回 `[-1, void]`，不抛错，select 的超时是常态分支。
- 同一 channel 可以在多个 case 中出现，这是合法的。send case 的 value 在挂起期间保持登记，所有权随 case。

### 5.4 SPEC

新增 §13.12 channel 与 channelSelect（含全部边界表格），并建立 `tests/SPEC/13_coroutine/12_channel/` 等目录承载用例；§13.11 限制表移除"无 channel"行。

---

## 6. 波次 4 —— panic/recover + 协作取消

### 6.1 panic/recover（D2）

| API | 语义 |
|---|---|
| `panic(v)` | 抛出带 panic 标记的异常值。任意值可作 panic 载荷，非异常值包装为 `PanicError`，其 `.value` 属性携带原值。展开过程跳过所有 `catch` 块，`finally` 照常执行。main 协程顶层未 recover 时进程终止，报 panic 值与位置 |
| `recover()` | 仅在 `finally` 块内合法（编译期检查，其它位置抛 `RuntimeError`）。有活跃 panic 时返回其载荷值并终止展开，异常被视为已处理；无 panic 时返回 `void` |

- 与普通 throw 的关系：`throw e` 完全维持现状，catch 可以捕获。panic 是更重的"不可恢复"信号，只有 finally 中的 recover 能拦住它。
- panic 捕获后可以 `throw` 再抛，与 Go 的 `panic(recover())` 惯用法等价。
- 协程边界（与 Go 一致）：
  - 普通 throw 逃逸协程时协程进入故障态（现状不变：`.result` 幂等重抛可捕获；无人观察时在调度点终止进程）；
  - panic 逃逸协程且未 recover 时立即终止进程，不进入故障状态，也不经 `.result` 传递，这是 Go 语义。
- 与异常处理器机制的关系：`ExceptionHandler` 增加 `isPanicBarrier` 判定。catch 类型 handler 在 panic 模式下跳过；finally handler 正常执行，并允许在其中 recover。

### 6.2 协作取消

| API | 语义 |
|---|---|
| `c.cancel()` | 请求取消：置取消标志。协程若在 `CORO_WAITING`（等待 I/O、超时、channel 或互斥量），立即唤醒并在恢复点注入 `CancelledError`；若在运行队列，则在下一个让出点注入（yield、时间片用尽、阻塞调用入口）。对已完成协程是 no-op，返回 `false`；成功标记返回 `true` |
| `CancelledError` | 新异常类，父类 `RuntimeError`。它是否像 panic 一样不走 `.result` 传递？答案是否：cancel 后的异常若未被协程内捕获，仍按普通 throw 故障语义传播，可经 `.result` 捕获，便于调用方区分"子任务被取消"与"子任务崩溃" |

- 不提供硬终止取消（见 D 决定：协作式）；不提供独立的 cancelToken 类型，协程句柄本身就是取消凭据，已经够用（YAGNI）。
- 双模式 I/O 的取消点：协程表 `Park` 入口的 `abandon` 回调在挂起时注册取消回调，唤醒时原生模块需清理在途上下文，走既有 `CoroNativeContextEntry.cleanup` 路径。
- M:N 兼容：取消是单向标志 + 唤醒，无需锁。

SPEC 修订：§13.6 重写（throw/panic 双轨 + 协程边界矩阵）、§13.2 新增 cancel/cancelled、§13.11 移除"无取消"行。

---

## 7. 波次 5 —— mutex/atomic + 结构化并发

### 7.1 mutex()

| 方法 | 语义 |
|---|---|
| `mutex()` | 创建互斥量（初始解锁） |
| `.lock()` | 已锁时挂起当前协程直到获得锁（等待者 FIFO，D7 契约）。单线程实现下，lock 等待期间不会发生时间片抢占导致的虚假唤醒 |
| `.unlock()` | 解锁并按 FIFO 唤醒一个等待者。未持有时 unlock 抛 `RuntimeError`（所有权跟踪到协程句柄） |
| `.tryLock()` | 立即返回 bool，不挂起 |

用途：跨 yield 的 check-then-act（先检查再操作）临界区。这是 SPEC §13.5 竞态的官方解法。

### 7.2 atomic()

int 专用的原子对象。语义按 M:N 可满足的方式定义：路线 B 时映射到 `std::atomic<int64_t>` 的 acquire/release 语义，文档预留内存序说明：

| 方法 | 语义 |
|---|---|
| `atomic(v=0)` | 创建；v 必须 int |
| `.get()` / `.set(v)` | 原子读/写 |
| `.add(n)` | 原子加，返回旧值（fetch-add） |
| `.swap(v)` | 原子交换，返回旧值 |
| `.cas(old, new)` | 比较交换，返回 bool |

### 7.3 coScope() 结构化并发

| API | 语义 |
|---|---|
| `coScope()` | 创建作用域对象 |
| `sc.run(fn, ...)` | 启动子协程（等价 `co fn(...)`）并登记到作用域；返回句柄 |
| `sc.wait()` | join 全部子协程。fail-fast：任一子协程抛出未捕获异常时，取消其余子协程（用波次 4 cancel）并在 wait 处重抛首个故障；全部成功时返回结果列表，顺序同 run 顺序 |
| `sc.wait([timeoutMs])` | 超时时取消全部子协程并抛 `TimeoutError` |

结构化保证：子协程生命周期被作用域约束。若未调用 `wait` 而作用域对象被 GC 回收或进程退出，按现有 WAITING 清理路径处理，并在文档标注"非结构化用法不受保护"。

SPEC 修订：§13.13 mutex/atomic/coScope；§13.5 竞态示例改写为 mutex/atomic 方案。

---

## 8. 波次 6 —— P3 卫生

| 项 | 设计 |
|---|---|
| BlockingWorkQueue | worker 数 `AL_BLOCKING_WORKERS` 可配（默认 4，≥1）。队列上限 1024，队满时 Submit 记 LOG_W，并在 VM 线程内联执行，保证任务不丢失。内联执行路径不得再 Submit，否则有死锁风险 |
| http 线程 | `HttpDoRequestSync`/`HttpDoPostStreamSync` 的每请求 `std::thread` 改为提交 `BlockingWorkQueue`，worker 数可配后并发度受控。libhv loop 重构记录为备选，不做 |
| 内省 | `coroutines()` 返回当前调度器跟踪的协程句柄列表。是否含 main？不含，只返回 `co` 创建的句柄。配合 `.state`/`.done` 使用 |
| 生成器 | 含 `yield`（带值/表达式位置）的函数编译为生成器：调用返回 generator 对象，实现 `iter()`/`next()` 契约，接入 for-in 与内建 `iter`/`next`/`map`/`filter`/`zip`/`enumerate`。生成器函数禁止用 `co` 启动（编译期报错）。纯协程用途的 `yield` 语句用法不变。§13.9 与迭代器章节同步修订 |

生成器是本波次最大单项（parser/compiler/VM 三层），置于波末独立提交。

---

## 9. M:N 兼容性约束（全程有效）

1. 语义文档按多线程下可满足的方式书写：FIFO、唤醒顺序、close/cancel 竞争的确定性，在单线程下按"登记序"给出，在多线程下按"到达序 + 锁"给出，API 契约不因实现而退化为 undefined。
2. 新测试不得对跨协程交错时序做硬性断言。可以固定为断言的性质限于：单 channel FIFO、close 语义、WaitSet 唤醒正确性、组合子的最终一致性结果。跨协程输出交错一律改用"集合或最终状态"断言，或加显式同步点。
3. 实现允许先单线程化：channel/mutex/WaitSet 当前无锁、无内存序。路线 B 落地时，在同一契约下替换为线程安全实现。
4. 调度器伸缩性改造推迟（D8）。

## 10. 提交与验证流程

- 工作仓：`<checkout>/`（从主仓 `3162d4a3` 起）。设计文档随首个实现波次提交（`docs(design): ...`）。
- 每个子任务一个提交：实现、SPEC 修订、测试在同一提交里同仓交付。性能相关提交附 `docs/agents/baselines.md` 数据。
- 每波验收：`bash build.sh` 做一次全量编译（涉及 CMake 时），`bash tests/run.sh --double`，SPEC 全部通过。波次 1/3 跑 benchmark。channel/WaitSet 路径经 ASan（AddressSanitizer 内存错误检测器）验证。
- 主仓 `./design/` 下两份文档在实现合入主仓时一并提交。
