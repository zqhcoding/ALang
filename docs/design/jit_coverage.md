# 设计立项：JIT 覆盖扩展（突破解释器分发开销下限）

- **状态**: 已实施完成（P1/P2/P4 完成，2026-11-03，实施记录见 §7；P3 方法内联推迟另立）
- **日期**: 2026-11-01（提案）；2026-11-03（实施记录）
- **分类**: 运行时 / JIT
- **预期收益**: char_at/binop_int 等 int+string 混合计算循环 -40~60%（当前这类
  循环 90% 的时间花在通用分发桶，即 ~7ns/指令的解释开销下限）；对"纯计算 +
  容器/字符串操作"的业务负载，这是唯一能突破该开销下限的手段
- **风险等级**: 中高（trace 语义扩展会让 deopt 的正确性风险变大）
- **前置**: 无；与异常传输层立项独立（若两者都做，JIT 先行：异常传输重设计会改变
  trace 的让出/着陆点，JIT 后做可避免返工）

## 1. 背景与证据

### 1.1 现状架构

`lang/c/jit/`：`trace_recorder`（记录）→ `trace_compiler`（arm64/x64 编译）→
`jit_runtime`（执行/失效）。默认开启；back-edge tick（`AL_JIT_TICK`）默认开启
（`AL_JIT_TICK=0` 可关）。JIT 记录循环的 interpreter 指令序列并编译为本地代码，
循环回边进入编译体；trace 内的回边 tick 处理 GC safepoint、信号抢占和截止期请求
（`JitTickShouldYield`）。

### 1.2 采样证据（2026-11-01，P0 批次全部完成之后）

| 行 | 通用分发桶占比 | 判定 |
|---|---|---|
| char_at | 533/589 = **90%** | 纯解释开销（结果借用化后已无 RC 增减） |
| binop_int | 同形态 | 纯 int 算术，理论上最适合 JIT 的形态，却仍未与解释执行拉开差距 |
| dict_get_set | 分发桶 44%，InstStoreSubscript 20% | 容器调用在 JIT 边界之外 |

**关键矛盾**：binop_int（纯 int 算术循环）理论上最该被 JIT 覆盖，但实测速度与
解释器没有差距，说明覆盖缺口不在"缺寄存器分配"这类深层能力，而在**记录门槛/回边
路径**上：热循环从未被记录成 trace，或 trace 因某个前置条件（首指令采样、hook、
字节码形态）被跳过。立项第一阶段必须先定位该缺口（收益证明的先决条件）。

### 1.3 已知覆盖缺口（历史守护与记录中已有）

1. **直接 local-attr 加载、栈接收者方法调用**：abort 记录（baselines 2026-09-07
   起多次记录）；
2. **fallback 结果被算术消费**：循环永久不可 trace（5fac738 语义保守化）；
3. **`co`/channel/park 形态**：trace 的让出边界尚未实现（切片让出即退出 trace）；
4. **safepoint 到达缺口**：trace 执行期间没有到达点（#235 记录的理论缺口：
   back-edge tick 默认关闭，挂起的 GC 请求在 trace 内无人消费）。

## 2. 目标与非目标

**目标**：
1. char_at/binop_int/dict_get_set 三个代表形态的 JIT 开/关加速比 ≥2x；
2. 覆盖扩展不引入任何解释器回退（`--jit=disable` 路径零改动）；
3. deopt 安全恢复点语义零回退（5fac738 的 SafeResumePc 体系 + 既有 .jitdump
   守护用例全绿）。

**非目标**：寄存器分配器重写、跨函数内联（保留 trace 内直接调用的调用语义）、
并发 trace 编译。

## 3. 覆盖缺口分级（按收益/风险）

### P1：int+string 计算循环的完整覆盖（char_at/binop 形态）
- **缺口**：`do_hot_LoadSubscript` 的字符串 ASCII 快路径、`CompareLocalConst*
  Jump*` 融合比较、`InternChar` 调用——这三类在记录器中走 fallback/abort 路径；
- **方案**：为上述指令族增加记录 IR 节点（string 下标 → 直接装载预先 intern 的
  指针并加长度守卫；融合比较 → 条件分支 IR）；borrow-tag 结果（c3530a21）在
  trace 内的表示直接是**无 RC 的常量指针**，天然适合编译；
- **守卫**：字符串形态守卫（codepointCount==byteLen、index 界内）、borrow 标签
  守卫（结果仍为 intern 池成员）；守卫失败时回到解释器恢复执行；
- **验收**：char_at JIT 加速比 ≥2x；`.jitdump` 守护用例扩展（string 形态 trace 的
  IR 结构断言）。

### P2：回边路径与热计数定位（binop 形态的先决问题）
- **缺口定位**：binop_int 没有加速，需要先给 trace 记录管线插桩（记录触发率/abort
  原因分布/trace 长度分布，按回边聚合输出 `[JITSTATS]`），定位问题属于"从未记录"、
  "记录后未编译"还是"编译后执行率低"；
- **方案**：按定位结果修对应环节（hot 计数器阈值、记录入口的字节码形态过滤、
  back-edge 进出 trace 的切换成本）；
- **验收**：binop_int 加速比 ≥1.5x + `[JITSTATS]` 面板入库。

### P3：方法调用与 attr 的选择性内联（class_instantiate/method_dispatch 形态）
- **缺口**：栈接收者方法调用 abort；直接 local-attr 加载 abort；
- **方案**：白名单式内联（同类内方法、无 try/finally、无 spawn 的直调形态）；
  attr 走 flat 索引守卫（classCodeIndex 一致性守卫已有 IC 机制可复用）；
- **风险**：调用内联会扩大需要 deopt 的范围。保守起步：仅 Spin/Get 型叶方法，
  每步带 `.jitdump` 守护。

### P4（收尾）：trace 内 safepoint 到达（已验证，见 §7.6）
- back-edge tick 消费一个惰性标志（`gcPendingFlag_` 置位时由 sysmon/信号通道
  唤醒，与 async-preempt 通道复用），trace 在回边退出，补齐 #235 记录的理论
  缺口；
- 实施时发现该机制在当前代码中已默认开启（`JitTickShouldYield` 处理 GC
  safepoint、SIGURG 和截止期），剩余工作只有验证与修正文档；
- 验收：`AL_GC_THRESHOLD=1` 下 JIT 循环期间轮次照常运行
  （`tests/jit/test_jit_gc_rounds.al` 守护，子进程实测 140+ 轮）。

## 4. 关键设计与风险

1. **deopt 状态完整化**：每类新 IR 节点的 deopt 必须能在 SafeResumePc 体系下
   恢复解释器（操作数栈状态 + pc 映射）。沿用 M-4 批次的 taken-branch/fallback
   语义，扩展时逐节点补 `.jitdump` 守护和 deopt 中途触发的负向守护；
2. **并行形态**：trace 绑定协程（boundCoro_ 已有），覆盖扩展不得打破该绑定；
   worker 抢占（SIGURG → TLS flag）在 trace 内的响应点就是回边 tick（P4 一并
   完成）；
3. **GC 交互**：trace 内不得跨 safepoint 持有裸 GC 指针（borrow-tag 结果例外：
   intern 池对象永生，等价于常量）；string 下标 IR 的基址引用需要在 deopt 恢复时
   重建 Slot 语义；
4. **失效**：字节码缓存命中、类重定义、模块重载时的 trace 失效处理，沿用现有
   jit_runtime 失效机制，新指令族的失效键一并注册。

## 5. 工作量与里程碑

| 阶段 | 内容 | 预估 |
|---|---|---|
| J1 | 记录管线插桩 + 缺口定位（P2 前置） | 1 天 |
| J2 | P1 string/int 融合族 IR + 编译 + 守卫 | 3 天 |
| J3 | P2 回边/hot 计数修正 | 1-2 天 |
| J4 | P3 白名单内联（可选，独立验收） | 2-3 天 |
| J5 | P4 trace 内 safepoint 到达 | 1 天 |
| J6 | 全量门禁 + 守护用例扩展 + baselines | 1 天 |

## 6. 验收标准

1. 三个代表形态加速比达标（§2）；
2. 全量 5 轮 + SPEC + UT 绿；`.jitdump` 守护用例扩展并全绿；
3. `--jit=disable` 路径行为与性能零变化；
4. `[JITSTATS]` 面板入库（记录率/abort 分布/加速比可观测）；
5. #235 的 trace 内到达缺口完成收尾（P4）。

## 7. 实施记录

### 7.1 J1：记录管线插桩 + 运行时根因复证（2026-11-03，已完成）

`AL_JITSTATS=1` 开启进程级 `[JITSTATS]` 面板（`lang/c/jit/jit_stats.{h,cc}`）：
聚合计数（recordStarts / aborts 含 ban 拆分 / whitelistRejects / compileOk /
compileFail / traceEntries / guardExits / tickYields / evictions）+ abort
reason 直方图 + 按 loop key 的分解表，进程退出时输出。`TraceRecorder::Abort`
的 ~131 个位点全部补上 reason（`<指令族>[.<站点序号>]`）。VM 侧顺带修复：
RecordInstruction 失败路径内部已 Abort，slice.cc 的 VM 侧二次 `Abort()` 调用
（会以 "unspecified" 重复计数/记日志）移除。

三形态实测（与 §1.2 静态分析的对应）：

| 形态 | 实测（修复前） | 实测（J1 修复后） |
|---|---|---|
| binop_int | whitelistRejects=1（`int()` intrinsic 不在白名单），从未记录 | 同左（J3 目标） |
| char_at | recordStarts=2，abort=`load_local.3`（string 局部载入不支持）ban×2 | 同左（J2 目标；比预期更早：LoadLocal 先于 LoadSubscript 触发） |
| dict_get_set | **recordStarts=10000**，全部 abort=`record_prologue.4`（pc 连续性），ban=0 | recordStarts=1，abort=`load_subscript.4`（dict 载入不支持），ban=1，干净终态 |

### 7.2 J1 过程中定位并修复的三个既有缺陷

1. **fused compare 的 pc 连续性缺口（真实 recorder bug）**：
   `Inst_CompareJumpFalse`（栈操作数）在 recordedTrue=false 时正确设置
   `expectedNextPc_ = jumpTarget`，但 `CompareLocalConstJumpFalse` /
   `CompareLocalLocalJumpFalse`（局部操作数融合形态）缺失同款处理：记录跟随
   jump 方向后，下一条指令必然 pc-continuity 失败。已按栈形态的先例补齐
   （int/float 双分支 × 2 case）。
2. **hot 阈值与 trip count 的整除耦合**：threshold=1000 对 trip=100 的循环
   意味着记录永远从退出方向到达时开始（1000=10×100 精确对齐）；dict_get_set
   内层 2 的 10000 次空转就是这个原因。`kHotThreshold` 改为质数 1021，起始
   位置在不同次尝试之间轮转，同时也消除了"exit 到达启动"的确定性。
3. **退出方向尝试被误永久 ban**：记录从退出方向启动时，函数体尾部会撞到
   跳出本循环的外层 back-jump（非闭合 jump），原实现按 ban-worthy 处理并
   永久封禁。现按跳转目标区分：目标在循环头之前（`offset < startPc_`，即
   离开本循环）算环境性 abort（非 ban，热计数重置后可重试）；体内嵌套循环
   的 back-edge 仍 ban。

注：白名单扫描语义为"从循环头扫到闭合 back-edge 为止"（`jumpOffset ==
loopPc` 即 break）。扫描只覆盖循环体，函数尾部的 `LoadLocalReturn`/`StdCout`
不在扫描范围内。

### 7.3 J3：int() intrinsic 记录 + arm64 float 守卫修复（2026-11-03，已完成）

白名单条件放行 `LoadIntrin(offset==IntrinsicType_int)`（其他 intrinsic 仍拒绝），
recorder 新增 `LoadIntrin`/`CallIntrin` case：`int()` 在 IR_INT 上是恒等，在
IR_FLOAT 上是 int64 范围双守卫 + `IR_FLOAT_TO_INT`（越界时 side-exit，由
解释器抛 OverflowError）。binop_int 自此全程编译为 native 执行。

过程中暴露出两个缺陷，都藏在从未执行过的代码路径里：
1. arm64 `CompileGuardCmp` 对 float 守卫也走 `IntCmpToCond`，float 操作码落入
   default=EQ，于是所有 float GUARD_CMP 都被编译成"不等即退出"。修复为按操作码
   分流 `FloatCmpToCond`（该 helper 此前从未被调用）。首个 float 守卫测试
   （`while f < 1000.0`）立即失败：trace 首次进入就退出，结果 1022≠2000。
2. int() 的 int64 范围守卫以 `SafeResumePc`（栈中性点）为恢复地址；恢复后
   解释器重新执行转换并就地抛 OverflowError，符合 5fac738 语义。

### 7.4 J2：char_at string 融合族 + 退出分类 fitness（trace 保留价值）策略（2026-11-03，已完成）

P1 的五项改动全部完成：
1. `LoadLocal` 接受 string 槽位（GUARD_TYPE 同时接受 kTagString 与
   kTagInternedString 两种表示：局部可在两种表示间合法翻转，只守单一 tag 的
   精确守卫会因表示翻转空转）；
2. `IR_LOAD_SUBSCRIPT_STRING` + `LangJitSubscriptString` helper（运行期复核
   ASCII 形态 `CodepointCount==ByteLen` 与界内，失败返回 null → side-exit，
   解释器以完整 UTF-8/错误语义重执行；结果 = `InternChar` 的 intern 池借用
   指针，永生无 RC）；
3. 字符串相等比较改为对 intern 指针做 GUARD_CMP：需要 SSA 来源证明（ref 必须
   来自本 trace 的下标 load 节点，经 `StoreLocal` 的类型化 ref 转发后仍保持），
   并在记录期把常量 intern 化（`ConstantString` NUL 安全），运行期因此零额外
   检查；
4. 循环体内前向 Jump 按线性续记处理（`expectedNextPc_ = target`，不发 IR），
   if/else 单向路径可 trace；
5. 借用串 STORE_LOCAL 直接构造 `kTagInternedString` 槽位，不走 adoption，
   否则会把借用指针当成拥有者去维护引用计数。

**SideExit 增加 kind 分类**（stub ABI 不变：HandleJitSideExit 从缓存中的 trace
读 kind）：kLoopEnd（循环自身条件失败，即跑满一趟 native 后的正常退出）与
kFlipResume（记录方向翻转）均保留 trace 缓存；仅 kNormal（类型守卫/范围检查
失败等，说明 trace 形状存在持续问题）计入 churn（trace 反复逐出并重录）比例
（`exits*4 >= entries` 才逐出）。关键教训：FlipResume 退出不能计入 churn——
重入速率与翻转速率天然相同（每次 flip = 1 次解释迭代 + 1 次重入），短翻转周期
会形成 1:1 churn 永久逐出循环（str_subscript 曾 970 次重录、比解释器慢 31%；
修正后 60ms → 18ms）。重录也无法修复方向：记录起点由 threshold 对齐的到达位置
决定，每次重录方向相同。

过程中另外修复了一个问题：**arm64 helper 调用的返回值被恢复弹栈覆盖**（X0 没有
先暂存到 scratch，c 被存成纯 tag、丢了指针，翻转的内层 if 守卫永真，静默跳过
then 体；该缺陷由 Phase-T 的 `test_str_subscript_trace` 守护抓出）。

### 7.5 J3b：dict 下标 int-key 快路径（2026-11-03，已完成）

白名单加入 `Inst_StoreSubscript`；新节点 `IR_LOAD_SUBSCRIPT_DICT` /
`IR_STORE_SUBSCRIPT_DICT` + helpers：运行期复核 dict 形态、键存在性与值的
inline-int 表示（status≠0 → side-exit，解释器以 KeyError/异构值语义重执行），
store 在 ContainerGuard 内插入（rehash 可分配，寄存器经 spill 对保持）。
list store 与非 int 键保持解释执行。元素类型守卫从一开始就加上（不重蹈 list
float 载入 SEGV 覆辙）；list 下标载入的 KNOWN ISSUE（trace_recorder.cc 死
检查）按原样保留未动。

### 7.6 验收结果（2026-11-03，同机 A/B 对比，基线 2049851f = 本系列改动前）

| 形态 | JIT 前 | JIT 后 | 加速比 | 达标（≥2x） |
|---|---|---|---|---|
| micro/binop_int | 140ms | 10ms | **14x** | ✓ |
| string/char_at | 1190ms | 204ms | **5.8x** | ✓ |
| datastruct/dict_get_set | 1480ms | 449ms | **3.3x** | ✓ |
| micro/str_subscript（附带） | 60ms | 18ms | 3.3x | ✓ |
| micro/cmp_jump（附带） | 77ms | 25ms | 3.1x | ✓ |

- 全量 5 轮 1251/1252（唯一失败 = 既有的 select-timeout-uaf 守护用例，在改动
  前的 HEAD 上就已失败）；`.jitdump` 守护用例扩展至 10 个（新增 str_subscript/
  if_else/int_cast/subscript_dict 四类）并全绿；
- `--jit=disable` 路径零改动（全部改动在 jitEnabled_ 分支内；A/B（同机新旧
  版本对比）确认 for_array_sum 等未覆盖形态无回归）；
- `[JITSTATS]` 面板入库（§7.1）；
- P4 收尾完成：trace 内回边 tick 处理 GC safepoint、信号抢占和截止期，在当前
  代码中已默认开启（提案 §1.1/§1.3 的"默认关闭"表述已过时）；`AL_GC_THRESHOLD=1`
  下带分配热循环的轮次照常运行，由 `tests/jit/test_jit_gc_rounds.al` 守护（子
  进程实测 140+ 轮），#235 的"trace 内无到达点"理论缺口至此闭合。

### 7.7 J4：普通 string local 的相等比较特化（2026-12-31，已完成）

§7.4 的字符串相等特化要求 SSA 来源证明（值来自本 trace 的下标 load）。普通 string
local 的比较因此一直不可 trace——判别式热循环（`state == "ok"` 形态）整体留在解释器。

本项放开到两类新形态，全部复用现有 IR（GUARD_TYPE + LOAD_LOCAL 的 IR_STRING_SLOT
形态 + LOAD_CONST_PTR + GUARD_CMP 的 64 位比较，无新 opcode）：

1. **local vs 常量（recorded-equality 形态）**：类型化 load 发出字符串双标签守卫
   （kTagString/kTagInternedString 都接受）并携带完整槽位；常量按记录期的编码烘成
   完整槽位立即数（`Tag() | intern 指针`）。运行期原位相等 ⇒ 同对象同编码 ⇒ 内容
   相等（字符串不可变）；任何错配（不同对象、编码翻转、重新赋值后的非字符串值）
   side-exit 回解释器按内容比较。**recorded-mismatch 不特化**：指针不同不能证明
   内容不等（local 可能持有同内容的非驻留副本）。来源证明形态（§7.4）保留双极性
   特化不变。
2. **local vs local（recorded-equality 形态）**：两侧类型化 load 后对完整槽位做
   64 位比较。要求记录期同编码同对象（标签不同但同对象的跨编码相等不特化——原位
   位比较看不到跨编码相等）。

双后端 `CompileGuardCmp` 的 64 位比较臂补上 `IR_STRING_SLOT` 操作数（此前该形态
落到无比较发射——Jcc 读到陈旧标志位，守卫恒真/恒假）。

验收（tests/jit/test_str_local_cmp_trace.al，.jitoff + .jitdump 双标记）：命中环
与 local-local 相等环真 trace（compileOk=4）；同内容非驻留副本环、混合类型重赋值
环、recorded-mismatch 环按设计 side-exit 或不录制（aborts=3），双模输出一致。
