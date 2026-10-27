# tofix_issue_212 — alg 模块模式编译函数的第二次调用确定性 SIGSEGV（jit 函数模式无此病）

- **状态**: tofix（红方修复落树待验收）
- **登记日期**: 2026-10-27
- **关联**: #199（embed teardown 面，已闭环）——本面为**调用间重入**，#199 为进程退出

## 根因（实测定位，非推测）

崩溃点（macOS arm64 .ips，`GraphExecutor::RunTensor ← RunGraph::$_0 worker 线程`）：

alg=True 时入口 Code 类型为 **CodeGraph**（compiler.cc `forceGraphMode_` 预置
`@single/`），jit=False 时为 CodeFunction。`VM::Run`（单函数模式）每次进入
`StartGraph(topCode)`：

- 首次：`BeginGraph` 建图，随 `FinishGraph` 构建/优化/绑核，一切正常；
- **第二次：`HasGraph()` 命中 → 直接 `RunGraph()`**——重放首轮构建的节点表。
  其参数节点来自 `PrepareArguments → AddGraphParameter → AddParameter`
  `(tensor::ALTensor *)arg.GetPtr()`：标量 Slot（如 int 3000）被重解释为张量
  指针（宿主真实张量则属首轮调用的已死缓冲）。`RunGraph` 的就绪队列以
  `graph_->param[i]` 播种，worker 线程 `RunTensor` 解引用陈旧/伪指针 → SIGSEGV。

判别矩阵全解释：jit 路径 CodeFunction 永不入 `StartGraph` 图分支（×40 绿）；
alg 编译 ×2 = 每次全新 VM（绿）；alg 编译 ×1 调用 ×N = 第二次起重放（必崩）。

## 修复

`VM::StartGraph`（lang/c/vm/core/eval.cc）增加嵌入重入分支：`singleFunctionMode_`
且 `HasGraph()` 时**整体丢弃图执行器**（`graphExecutor_.reset()`——析构释放
kernels 与 DA context 竞技场，逐调用重建不累积）并重新 `BeginGraph`，第二次及
以后的调用走与首次完全相同的建图流程。**语言内 ALGraph 重复调用路径
（class_ops.cc 的 `StartGraph(callCode)`）语义不变**（该路径的参数张量来自当次
调用，重放本就是设计语义）。

## 验证

- 本地复现脚本（compile×1 + call×2，n=3000）：修复前 rc=139 零输出；修复后
  `call0: 4498500 / call1: 4498500 / SURVIVED`，rc=0。
- `py/python/check_api.py` 扩展金丝雀（与修复同提交）：
  1. **C-API 重入面**：`compile(SRC, True)` ×1 → 调用 ×3（n=10/3000/100）断言
     求和结果（45/4498500/4950）——修复前第二条断言即 SIGSEGV；
  2. `@alg` 装饰器编译逐调用流（零参常量体；标量算术体属张量图语义域，
     ConvertPyArgs int→伪张量指针的既有形态与崩溃面同源，不在本面修）；
  3. `@jit` 既有检查保持。
- 本地全量套件单轮门禁（随提交记录结果）。

## 边界与披露

- `DALangPy::Compile` 覆写 `callable_` 前不释放旧 VM（编译逐调用流泄漏）——
  顺带发现**未修**：多 VM 共享 GcCollector 单例，删除旧 VM 的 teardown 会遍历
  共享堆并可能触碰新 VM 对象（CleanupCoroNativeContexts 的 ForEachObject 无
  VM 归属过滤），安全删除需要收集器多 VM 归属语义，超出本面；单例宿主进程
  生命周期内为有界常量泄漏。建议后续单独立面。
- 更早边界未建立（090146ee 已存在，同单据登记）。
