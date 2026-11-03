# 设计立项：JIT 覆盖扩展（突破解释器分发地板）

- **状态**: 提案（待评审）
- **日期**: 2026-11-01
- **分类**: 运行时 / JIT
- **预期收益**: char_at/binop_int 等 int+string 混合计算循环 -40~60%（当前这类
  循环 90% 时间在通用分发桶，~7ns/指令的解释地板）；对"纯计算 + 容器/字符串操作"
  的业务负载是唯一能突破地板的杠杆
- **风险等级**: 中高（trace 语义扩展 → deopt 正确性面扩大）
- **前置**: 无；与异常传输层立项独立（但若两者都做，JIT 先行——异常重设计会改变
  trace 的让出/着陆点，JIT 后做可避免返工）

## 1. 背景与证据

### 1.1 现状架构

`lang/c/jit/`：`trace_recorder`（记录）→ `trace_compiler`（arm64/x64 编译）→
`jit_runtime`（执行/失效）。默认开启；back-edge tick（`AL_JIT_TICK`）默认关闭。
JIT 记录循环的 interpreter 指令序列并编译为本地代码，循环回边进入编译体。

### 1.2 采样证据（2026-11-01，P0 批次全部落地后）

| 行 | 通用分发桶占比 | 判定 |
|---|---|---|
| char_at | 533/589 = **90%** | 纯解释开销（结果借用化后 RC 对已消失） |
| binop_int | 同形态 | 纯 int 算术——理论上最适合 JIT 的形态却未产生分化 |
| dict_get_set | 分发桶 44%，InstStoreSubscript 20% | 容器调用是 JIT 边界外 |

**关键矛盾**：binop_int（纯 int 算术循环）理论上最该被 JIT 覆盖，但实测与解释器
无分化——说明覆盖缺口不在"缺寄存器分配"这类深层能力，而在**记录门槛/回边路径**
上：热循环从未被记录成 trace，或 trace 因某个前置条件（首指令采样、hook、字节码
形态）被跳过。立项第一阶段必须先定位该缺口（收益证明的先决条件）。

### 1.3 已知覆盖缺口（历史守护与台账记录）

1. **直接 local-attr 加载、栈接收者方法调用**：abort 记录（baselines 2026-09-07
   起多次记录）；
2. **fallback 结果被算术消费**：循环永久不可 trace（5fac738 语义保守化）；
3. **`co`/channel/park 形态**：trace 让出边界未打通（切片让出即退出 trace）；
4. **safepoint 到达缺口**：trace 执行期间无到达点（#235 理论面——back-edge tick
   默认关闭；挂起的 GC 请求在 trace 内无消费者）。

## 2. 目标与非目标

**目标**：
1. char_at/binop_int/dict_get_set 三个代表形态的 JIT-on/off 分化 ≥2x；
2. 覆盖扩展不引入任何解释器回退（`--jit=disable` 路径零改动）；
3. deopt 安全恢复点语义零回退（5fac738 的 SafeResumePc 体系 + 既有 .jitdump
   守护族全绿）。

**非目标**：寄存器分配器重写、跨函数内联（保留 trace 内直接调用的调用语义）、
并发 trace 编译。

## 3. 覆盖缺口分级（按收益/风险）

### P1：int+string 计算循环的完整覆盖（char_at/binop 形态）
- **缺口**：`do_hot_LoadSubscript` 的字符串 ASCII 快路径、`CompareLocalConst*
  Jump*` 融合比较、`InternChar` 调用——在记录器中走 fallback/abort 路径；
- **方案**：为上述指令族增加记录 IR 节点（string 下标 → 预驻 intern 指针直接
  装载 + 长度守卫；融合比较 → 条件分支 IR）；borrow-tag 结果（c3530a21）在
  trace 内的表示直接是**无 RC 的常量指针**——天然适合编译；
- **守卫**：字符串形态守卫（codepointCount==byteLen、index 界内）、borrow 标签
  守卫（结果仍为 intern 池成员）——守卫失败走解释器恢复；
- **验收**：char_at JIT 分化 ≥2x；`.jitdump` 守护族扩展（string 形态 trace 的
  IR 结构断言）。

### P2：回边路径与热计数定位（binop 形态的先决问题）
- **缺口定位**：binop_int 无分化——需要 trace 记录管线插桩（记录触发率/abort
  原因分布/trace 长度分布，按回边聚合输出 `[JITSTATS]`），定位是"从未记录"、
  "记录后未编译"还是"编译后执行率低"；
- **方案**：按定位结果修对应环节（hot 计数器阈值、记录入口的字节码形态过滤、
  back-edge 进出 trace 的切换成本）；
- **验收**：binop_int 分化 ≥1.5x + `[JITSTATS]` 面板入库。

### P3：方法调用与 attr 的选择性内联（class_instantiate/method_dispatch 形态）
- **缺口**：栈接收者方法调用 abort；直接 local-attr 加载 abort；
- **方案**：白名单式内联（同类内方法、无 try/finally、无 spawn 的直调形态）；
  attr 走 flat 索引守卫（classCodeIndex 一致性守卫已有 IC 机制可复用）；
- **风险**：调用内联扩大 deopt 面——保守起步（仅 Spin/Get 型叶方法），每步带
  `.jitdump` 守护。

### P4（收口）：trace 内 safepoint 到达
- back-edge tick 消费一个惰性标志（`gcPendingFlag_` 置位时由 sysmon/信号通道
  唤醒，与 async-preempt 通道复用），trace 在回边退出——补齐 #235 的理论面；
- 验收：`AL_GC_THRESHOLD=1` 下 JIT 循环期间轮次照常运行（当前 0 轮的对照）。

## 4. 关键设计与风险

1. **deopt 状态完整化**：每类新 IR 节点的 deopt 必须能在 SafeResumePc 体系下
   恢复解释器（操作数栈状态 + pc 映射）——沿用 M-4 批次的 taken-branch/fallback
   语义，扩展时逐节点补 `.jitdump` 守护 + 负向（deopt 中途）守护；
2. **并行形态**：trace 绑定协程（boundCoro_ 已有）——覆盖扩展不得打破该绑定；
   worker 抢占（SIGURG → TLS flag）在 trace 内的响应点 = 回边 tick（P4 一并
   打通）；
3. **GC 交互**：trace 内不持有裸 GC 指针跨安全点（borrow-tag 结果例外——intern
   池对象永生，等价常量）；string 下标 IR 的基址引用需要在 deopt 恢复时重建
   Slot 语义；
4. **失效**：字节码缓存命中/类重定义/模块重载时的 trace 失效链——沿用现有
   jit_runtime 失效机制，新指令族的失效键一并注册。

## 5. 工作量与里程碑

| 阶段 | 内容 | 预估 |
|---|---|---|
| J1 | 记录管线插桩 + 缺口定位（P2 前置） | 1 天 |
| J2 | P1 string/int 融合族 IR + 编译 + 守卫 | 3 天 |
| J3 | P2 回边/hot 计数修正 | 1-2 天 |
| J4 | P3 白名单内联（可选，独立验收） | 2-3 天 |
| J5 | P4 trace 内 safepoint 到达 | 1 天 |
| J6 | 全量门禁 + 守护族扩展 + baselines | 1 天 |

## 6. 验收标准

1. 三个代表形态分化达标（§2）；
2. 全量 5 轮 + SPEC + UT 绿；`.jitdump` 守护族扩展并全绿；
3. `--jit=disable` 路径行为与性能零变化；
4. `[JITSTATS]` 面板入库（记录率/abort 分布/分化比可观测）；
5. #235 的 trace 内到达缺口收口（P4）。

## 7. 实施记录

### 7.1 J1：记录管线插桩 + 运行时根因复证（2026-11-03，已完成）

`AL_JITSTATS=1` 开启进程级 `[JITSTATS]` 面板（`lang/c/jit/jit_stats.{h,cc}`）：
聚合计数（recordStarts / aborts 含 ban 拆分 / whitelistRejects / compileOk /
compileFail / traceEntries / guardExits / tickYields / evictions）+ abort
reason 直方图 + 按 loop key 的分解表，进程退出时输出。`TraceRecorder::Abort`
的 ~131 个位点全部补上 reason（`<指令族>[.<站点序号>]`）。VM 侧顺带修复：
RecordInstruction 失败路径内部已 Abort，slice.cc 的 VM 侧二次 `Abort()` 调用
（会以 "unspecified" 重复计数/记日志）移除。

三形态实测（与 §1.2 静态分析对号）：

| 形态 | 实测（修复前） | 实测（J1 修复后） |
|---|---|---|
| binop_int | whitelistRejects=1（`int()` intrinsic 不在白名单），从未记录 | 同左（J3 目标） |
| char_at | recordStarts=2，abort=`load_local.3`（string 局部载入不支持）ban×2 | 同左（J2 目标；比预期更早：LoadLocal 先于 LoadSubscript 触发） |
| dict_get_set | **recordStarts=10000**，全部 abort=`record_prologue.4`（pc 连续性），ban=0 | recordStarts=1，abort=`load_subscript.4`（dict 载入不支持），ban=1，干净终态 |

### 7.2 J1 过程中定位并修复的三个既有缺陷

1. **fused compare 的 pc 连续性缺口（真实 recorder bug）**：
   `Inst_CompareJumpFalse`（栈操作数）在 recordedTrue=false 时正确设置
   `expectedNextPc_ = jumpTarget`，但 `CompareLocalConstJumpFalse` /
   `CompareLocalLocalJumpFalse`（局部操作数融合形态）缺失同款处理——记录跟随
   jump 方向后，下一条指令必然 pc-continuity 失败。已按栈形态先例补齐
   （int/float 双分支 × 2 case）。
2. **hot 阈值与 trip count 的整除耦合**：threshold=1000 对 trip=100 的循环
   意味着记录永远从退出方向到达开始（1000=10×100 精确对齐）——dict_get_set
   内层 2 的 10000 次空转即此。`kHotThreshold` 改为质数 1021，起始位置跨尝试
   轮转；同步豁免了"exit 到达启动"的确定性。
3. **退出方向尝试的误永久 ban**：记录从退出方向启动时，函数体尾部会撞到
   跳出本循环的外层 back-jump（非闭合 jump）→ 原实现 ban-worthy 永久封禁。
   现按跳转目标区分：目标在循环头之前（`offset < startPc_`，离开本循环）→
   环境性 abort（非 ban，热计数重置后重试）；体内嵌套循环 back-edge 仍 ban。

注：白名单扫描语义为"从循环头扫到闭合 back-edge 为止"（`jumpOffset ==
loopPc` 即 break）——只覆盖循环体，函数尾部的 `LoadLocalReturn`/`StdCout`
不在扫描范围。
