# Issue #165 — [runtime/M:N·致命] 链式协程 wait 不统计原生栈深度：~91 层就静默 SIGBUS/SIGILL（崩溃现场采集机制自身也在耗尽的栈上崩溃，没有任何诊断输出）

- **分类**: 协程运行时（M:N assist 泵 × 原生栈耗尽 × abort 现场采集的覆盖缺口）
- **风险**: **致命**（进程概率性静默死亡，没有任何诊断输出。用户手写的递归 spawn+wait
  模式到 ~100 层就会崩溃。作为对照：ALang 函数递归有 AL_RECURSION_LIMIT，会给出
  干净的 RuntimeError，而这条路径完全不统计深度）
- **日期**: 2026-10-09
- **状态**: resolved（2026-10-10 蓝军验收通过：守卫用例在 3 种模式下 39/39 全部通过；边界探针结果是
  单 worker 63/65 精确、env 两种模式有效、并行 D5000 触发的是可捕获 RuntimeError，说明统计对象确实是
  每个线程上的真实嵌套泵深度。2026-10-10 的原记录：增加嵌套泵深度统计，超限抛可捕获 RuntimeError；
  用 sigaltstack/SA_ONSTACK 加固崩溃现场采集；详见文末修复记录）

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
| 8MB 栈阈值 ≈91；4MB 栈阈值 ≈80–100 | 每层原生栈消耗为数十 KB（RunCoroSlice 栈帧很大，加上 assist 循环） |

- 崩溃时 stderr 完全是空的，也没有 crash dump 文件。不是没有做崩溃现场采集，而是采集机制
  自身也死掉了（见下）。

## 根因（指令级，两份 macOS .ips 崩溃报告给出完整调用栈）

1. 无界的原生递归循环（两份报告里是同一个五帧循环，逐层重复）：

   ```
   RunCoroUntilDone → RunCoroSlice → InstLoadLocalCallMethodImm
     → InstCallMethodImm → HandleCoroMethod → RunCoroUntilDone → ...
   ```

   `RunCoroUntilDone` 的 assist 分支（vm.cc:24185-24244）对 QUEUED/SUSPENDED
   目标直接在当前线程拉取切片执行（`MnPullIfQueued` → `RunCoroSlice`，vm.cc:24234-24239）；
   目标切片里再 `.wait()` 自己的子代时，`HandleCoroMethod`（vm.cc:23799-23803）又开一层
   嵌套泵。每层链式 wait 多花掉 ~数十 KB 原生栈，完全不统计深度。
   assist 本身是合理设计（RunFunctionToCompletion 依赖它），缺的是深度上限。
2. 已有的守卫检查的不是出问题的维度：`MnWaitForResult` 的深度守卫（vm.cc:8988-9010）
   统计的是已停车观察者的 `resultPinFor` 链跳数，要 ≥128 才抛「wait chain too
   deep」。本地切片路径不会停车，也不会积累 pin，所以这个守卫永远看不到该递归；即使
   停车链真的凑满 128 跳，那时原生栈早就越过 ~91 层的耗尽点（守卫阈值高于
   栈预算，throw 本身可能在剩余的栈上死亡。报告二就是死在 `MnParkForResult →
   __cxa_throw` 途中触及守卫页而产生的 SIGILL）。
3. 崩溃现场采集机制本身扛不住栈耗尽：报告一显示 `AlangSigSegvHandler →
   CrashDumpBegin → ResolveDumpDir → __vfprintf` 在守卫页上第二次触发
   `KERN_PROTECTION_FAILURE`（"Could not determine thread index for stack
   guard region"）。崩溃转储路径没有用 `sigaltstack` 预留备用栈，所以栈溢出类
   故障永远没有任何输出。这就解释了下游一大类「用户手写用例静默假死或死亡，
   一点线索都没有」的现象。

## 复现测试用例

`tests/coroutine/test_co_wait_chain_native_stack.al`（当前预期失败的守卫，已提交进仓库）：
浅链（50）正向断言 + 深链（5000）契约断言（要么正常完成，要么给出可捕获错误，二者
必居其一，禁止静默死亡）。当前三种模式实测全部 FAIL：默认模式约 83% SIGBUS +
约 17% 干净 RuntimeError；单 worker 与非 M:N 在 5000 层同样静默 SIGSEGV
（同一个递归环，阈值更高，约 2000）。崩溃即失败；未捕获错误导致 rc=1 也失败，
所以结果是确定的 RED。

## SPEC 引用

- §13.11（wait 语义）/ §13.13（waitAll）：没有记载原生栈深度限制。
  嵌套观察深度是运行时的实现细节，不应该以静默 SIGBUS 结束。
- §24.7（解析器与运行时调优）：AL_RECURSION_LIMIT 对 ALang 帧递归给出
  「可捕获 RuntimeError + 诊断」的承诺。链式 wait 的原生递归应当遵守同样的
  承诺；当前既不统计深度，也没有诊断。
- §24.3.1（watchdog/abort 现场采集契约）：崩溃现场采集应覆盖 SIGABRT/SIGSEGV/
  SIGBUS。栈耗尽这一形态因为采集机制自身触及守卫页而完全采集不到。

## 源码证据

- 递归环：vm.cc:24219-24244（assist 循环 + 本地切片）× vm.cc:23799-23803
  （HandleCoroMethod wait → RunCoroUntilDone）× RunCoroSlice 的大栈帧。
- 检查维度错误的守卫：vm.cc:8988-9010（resultPinFor 128 跳统计的是停车链，不是原生帧）。
- 现场采集缺口：crash dump 路径（ResolveDumpDir/__vfprintf）没有设置 sigaltstack
  （报告一给出原处证据）；`InstallAbortForensics`（lang/cli/main.cc）里
  SIGSEGV/SIGBUS 的 handler 没有使用 `SA_ONSTACK`。

## 危害

- 用户可以直接碰到：递归并行遍历（目录扫描/树归并/分治）每个节点 spawn+wait，
  深度到 100 以上就会崩溃，而且是概率性静默崩溃（是否停车断链由调度决定），
  没有诊断（stderr 空、没有 dump 文件、rc=138/132 说明不了什么）。
- 现场采集不到，定位问题的成本被进一步放大：下游「偶发崩溃但没有日志」一类工单
  与本形态一致。

## 修复方向（建议）

1. 统计深度：assist 泵进入时按执行器统计嵌套泵深度，上限用
   `栈预算 / 每层实测开销` 留出安全余量（例如 64），超限时抛可捕获
   RuntimeError（与 AL_RECURSION_LIMIT 的承诺和消息形态一致），同时重审
   resultPinFor 128 跳阈值与栈预算是否一致。
2. 加固崩溃现场采集：用 `sigaltstack` + `SA_ONSTACK` 安装 SIGSEGV/SIGBUS/SIGABRT
   的 handler，转储路径只使用 async-signal-safe 的写调用。栈溢出现场至少留下
   「stack overflow (nested coroutine drive depth=N)」一行。
3. 长期：把 assist 泵改成迭代式（显式驱动栈），从根本上消除原生递归。

## 修复记录（2026-10-10）

### 深度统计（vm.cc / vm.h）

1. 每个执行器增加 `nestedDriveDepth_` 计数：`RunCoroUntilDone` 在不计入深度的入口
   （目标已 DONE 提前返回、自等/环检、PoolThreadWaitDone 的等待路径——都没有
   原生递归）之后、进入 assist 或嵌套泵分支之前检查并递增，用 RAII 守卫
   保证所有退出路径都能减回来。
2. 超限（默认 64，可用 `AL_CO_WAIT_CHAIN_DEPTH` 调整，与 AL_RECURSION_LIMIT
   同样严格解析）在压入更多帧之前抛可捕获的
   `RuntimeError: coroutine wait chain too deep (native stack budget N
   nested pumps; tune AL_CO_WAIT_CHAIN_DEPTH)`。64 层 × ~90KB/层 ≈ 5.6MB，
   对 8MB 主线程栈留约 2.5MB 余量（实测耗尽点 91 层）。停车链守卫
   （resultPinFor 128 跳）保持不变：本地切片不停车，两个维度的检查互相补充。
3. 开销：每次 wait 驱动一次整数比较和一次递增递减（不是每条指令），指令
   分发热路径没有改动。

### 崩溃现场采集加固（lang/common/crash_stack.h、lang/cli/main.cc、vm.cc）

4. 新增 `lang::RegisterSignalAltStack()`（每线程 256KB 备用信号栈，
   thread_local 幂等）：main 线程在 `InstallAbortForensics` 里注册，
   M:N worker（MnWorkerLoop 入口）和池线程（EnsureExecBound 绑定 exec
   时）各自注册。sigaltstack 是线程属性，只注册主线程覆盖不了
   worker 上的栈耗尽。
5. SIGSEGV/SIGBUS/SIGABRT handler 全部加上 `SA_ONSTACK`：栈溢出故障时
   handler 在备用栈上运行，转储不再触及守卫页。

### 验证（A/B 对照，即同一场景分别用修复前后两个构建各跑一遍）

- 守卫 `tests/coroutine/test_co_wait_chain_native_stack.al` 三轮全部通过：
  浅链 50 正常完成；深链 5000 抛出的可捕获错误被 catch 住（`deepOk || deepErr`）。
- 崩溃现场采集的 A/B 对照：用 `AL_CO_WAIT_CHAIN_DEPTH=500` 强制产生真实栈溢出。
  修复前（基线二进制）rc=138、stderr 0 字节、没有 dump 文件；修复后
  rc=139、stderr 输出 193 行现场信息、dump 文件写入磁盘、回溯 64 帧。
- coroutine 类 154×3 轮（默认/单 worker/stress）全部通过。
- 过程中发现的既有问题记录：处置期间发现的 `test_co_mutex_dead_owner_fifo_breadth`
  偶发 FIFO 顺序抖动，用三方对照（基线、#163、#163+#164+#165 同时交错采样）
  确认是既有的调度竞态（基线同样复现，与本次改动没有因果关系），另开工单跟踪。
