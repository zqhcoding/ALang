# Issue #165 — [runtime/M:N·致命] 链式协程 wait 无原生栈深度记账：~91 层即静默 SIGBUS/SIGILL（取证机制自身在耗尽栈上崩溃，零诊断）

- **分类**: 协程运行时（M:N assist 泵 × 原生栈耗尽 × abort 取证盲区）
- **风险**: **致命**（概率性静默进程死亡、零诊断——用户手写递归 spawn+wait
  模式 ~100 层即入死亡区；对照：ALang 函数递归有 AL_RECURSION_LIMIT 干净
  RuntimeError，本路径无任何记账）
- **日期**: 2026-10-09
- **状态**: resolved（2026-10-10 蓝军验收通过（守卫 ×3 模式 39/39 + 边界探针：单 worker 63/65 精确、env 双模式有效、并行 D5000 触发可捕获 RuntimeError——记账对象为每线程真嵌套泵深度）。原记录 2026-10-10：嵌套泵深度记账 + 可捕获 RuntimeError；sigaltstack/SA_ONSTACK 取证加固；详见文末修复记录）

## 现象（实测，默认 M:N 并行运行时，release）

```al
func Leaf() { return 1 }
func Chain(depth) {
    if depth <= 0 { l = co Leaf(); return l.wait(2000) }
    s = co Chain(depth - 1)
    return s.wait(5000)          # <- 每层一次链式 wait
}
r = Chain(300)
```

| 深度 / 模式 | 结局 |
|---|---|
| ≤ 50（任意模式） | rc=0 正常 |
| 91–99（默认并行） | 混合：rc=0 / rc=138（SIGBUS）随调度波动 |
| 200–300（默认并行） | 大概率 SIGBUS/SIGILL，偶发通过 |
| 5000（默认并行，9 次采样） | 8× 静默 SIGBUS/SIGILL + 1× 干净 RuntimeError |
| 300 / 1000（`AL_CO_MAXPROCS=1` 单 worker） | rc=0（阈值更高） |
| ≥ 2000（单 worker） | 静默 SIGSEGV（同一递归环，.ips 明示 "Thread stack size exceeded due to excessive recursion"） |
| ≥ 5000（`AL_CO_MN=0`） | 静默 SIGSEGV（同上） |
| 8MB 栈阈值 ≈91；4MB 栈阈值 ≈80–100 | 每层原生栈耗为数十 KB（RunCoroSlice 巨帧 + assist 循环） |

- 崩溃时 **stderr 全空、无 crash dump 文件**——不是没有取证，而是取证
  机制自身死亡（见下）。

## 根因（指令级，macOS .ips 崩溃报告两份权威栈）

1. **无界原生递归循环**（两份报告同一五帧循环，逐层重复）：

   ```
   RunCoroUntilDone → RunCoroSlice → InstLoadLocalCallMethodImm
     → InstCallMethodImm → HandleCoroMethod → RunCoroUntilDone → ...
   ```

   `RunCoroUntilDone` 的 assist 分支（vm.cc:24185-24244）对 QUEUED/SUSPENDED
   目标**本地拉取切片**（`MnPullIfQueued` → `RunCoroSlice`，vm.cc:24234-24239）；
   目标切片内再 `.wait()` 其子代时，`HandleCoroMethod`（vm.cc:23799-23803）再开
   一层嵌套泵——每层链式 wait 增加 ~数十 KB 原生栈，**无任何深度记账**。
   assist 本身是合法设计（RunFunctionToCompletion 依赖），缺的是深度上限。
2. **既有守卫在错误的轴上**：`MnWaitForResult` 的深度守卫（vm.cc:8988-9010）
   统计**已停车**观察者的 `resultPinFor` 链跳数 ≥128 才抛「wait chain too
   deep」——本地切片路径不停车、不积累 pin，守卫永远看不到该递归；即使
   停车链凑满 128 跳，此时原生栈也早已越过 ~91 层的耗尽点（守卫阈值 >
   栈预算，throw 自身可能在残栈上死亡——报告二即死于 `MnParkForResult →
   __cxa_throw` 途中触界 SIGILL）。
3. **取证机制对栈耗尽不免疫**：报告一显示 `AlangSigSegvHandler →
   CrashDumpBegin → ResolveDumpDir → __vfprintf` 在守卫页上二次触界
   （`KERN_PROTECTION_FAILURE`，"Could not determine thread index for stack
   guard region"）——崩溃转储路径未用 `sigaltstack` 预留备用栈，栈溢出类
   故障永远零输出。这解释了「用户手写用例静默假死/死亡无任何线索」的
   一大类下游体验。

## 复现测试用例

`tests/coroutine/test_co_wait_chain_native_stack.al`（RED 守卫，已落盘）：
浅链（50）正向断言 + 深链（5000）契约断言（完成或可捕获错误二选一，
禁止静默死亡）。当前三种模式实测全部 FAIL：默认模式 ~83% SIGBUS +
~17% 干净 RuntimeError；单 worker 与非 M:N 在 5000 层同样静默 SIGSEGV
（同递归环，阈值更高 ~2000）——崩溃即失败；未捕获错误 rc=1 亦失败——
确定性 RED。

## SPEC 引用

- §13.11（wait 语义）/ §13.13（waitAll）：无原生栈深度限制的记载——
  嵌套观察深度是运行时实现细节，不应以静默 SIGBUS 收场。
- §24.7（解析器与运行时调优）：AL_RECURSION_LIMIT 对 ALang 帧递归提供
  「可捕获 RuntimeError + 诊断」契约——链式 wait 的原生递归应遵守同等
  契约（当前为零记账 + 零诊断）。
- §24.3.1（watchdog/abort 取证契约）：崩溃取证应覆盖 SIGABRT/SIGSEGV/
  SIGBUS——栈耗尽形态因取证自身触界而系统性失明。

## 源码证据

- 递归环：vm.cc:24219-24244（assist 循环 + 本地切片）× vm.cc:23799-23803
  （HandleCoroMethod wait → RunCoroUntilDone）× RunCoroSlice 巨帧。
- 错轴守卫：vm.cc:8988-9010（resultPinFor 128 跳 = 停车链轴，非原生帧轴）。
- 取证盲区：crash dump 路径（ResolveDumpDir/__vfprintf）未设 sigaltstack
  （报告一原位证据）；`InstallAbortForensics`（lang/cli/main.cc）对
  SIGSEGV/SIGBUS 的 handler 未用 `SA_ONSTACK`。

## 危害

- 用户可达：递归并行遍历（目录扫描/树归并/分治）每节点 spawn+wait，
  深度 ~100+ 即进入死亡区——**概率性**静默崩溃（调度决定是否停车断链），
  且零诊断（stderr 空、无 dump 文件、rc=138/132 无含义）。
- 取证失明放大归因成本：下游「偶发崩溃无日志」类工单与本形态一致。

## 修复方向（建议）

1. 深度记账：assist 泵进入时对（每执行器）嵌套泵深度计数，上限按
   `栈预算 / 每层实测开销` 钉安全余量（如 64），超限抛可捕获
   RuntimeError（对齐 AL_RECURSION_LIMIT 契约与消息形态），并重审
   resultPinFor 128 跳阈值与栈预算的一致性。
2. 取证加固：`sigaltstack` + `SA_ONSTACK` 安装 SIGSEGV/SIGBUS/SIGABRT
   handler，转储路径只用 async-signal-safe 写调用——栈溢出现场至少留下
   「stack overflow (nested coroutine drive depth=N)」一行。
3. 长期：assist 泵迭代化（显式驱动栈）消除原生递归本体。

## 修复记录（2026-10-10）

### 深度记账（vm.cc / vm.h）

1. 每执行器 `nestedDriveDepth_` 计数：`RunCoroUntilDone` 在免计入口
   （目标已 DONE 早退、自等/环检、PoolThreadWaitDone 泊车路径——均无
   原生递归）之后、进入 assist/嵌套泵分支之前检查并递增，RAII 守卫
   保证所有退出路径配平。
2. 超限（默认 64，`AL_CO_WAIT_CHAIN_DEPTH` 可调，与 AL_RECURSION_LIMIT
   同款严格解析器）在**压入更多帧之前**抛可捕获
   `RuntimeError: coroutine wait chain too deep (native stack budget N
   nested pumps; tune AL_CO_WAIT_CHAIN_DEPTH)`——64 层 × ~90KB/层 ≈ 5.6MB，
   对 8MB 主线程栈留 ~2.5MB 余量（实测耗尽点 91 层）。停车链守卫
   （resultPinFor 128 跳）保持不变——本地切片不停车，两轴互补。
3. 开销：每次 wait 驱动一次整数比较 + 递增递减（非每指令），指令
   分发热路径零改动。

### 取证加固（lang/common/crash_stack.h、lang/cli/main.cc、vm.cc）

4. 新增 `lang::RegisterSignalAltStack()`（每线程 256KB 备用信号栈，
   thread_local 幂等）：main 线程在 `InstallAbortForensics` 注册，
   M:N worker（MnWorkerLoop 入口）与池线程（EnsureExecBound 绑定 exec
   时）各自注册——sigaltstack 是线程属性，仅注册主线程覆盖不了
   worker 上的栈耗尽。
5. SIGSEGV/SIGBUS/SIGABRT handler 全部加 `SA_ONSTACK`：栈溢出故障时
   handler 在备用栈上运行，转储不再触界。

### 验证（A/B 对照）

- 守卫 `tests/coroutine/test_co_wait_chain_native_stack.al` 三轮全绿：
  浅链 50 完成；深链 5000 抛可捕获错误被 catch（`deepOk || deepErr`）。
- **取证 A/B**：`AL_CO_WAIT_CHAIN_DEPTH=500` 强制真实栈溢出——
  修复前（基线二进制）rc=138、**stderr 0 字节**、无 dump 文件；修复后
  rc=139、stderr 193 行取证 + dump 文件落盘 + 64 帧回溯。
- coroutine 类 154×3 轮（默认/单 worker/stress）全绿。
- 既有义务注记：处置期间发现的 `test_co_mutex_dead_owner_fifo_breadth`
  偶发 FIFO 序抖动经三方二分（基线/#163/#163+#164+#165 同窗交错采样）
  证实为**既有调度竞态**（基线同样复现，与本波改动无因果），另行立单。
