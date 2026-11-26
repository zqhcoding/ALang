# tofix_issue_192 — 单 worker 嵌套泵深度守卫误报：栈顶叠加的合法观察者 + worker 栈不匹配

## 根因（定案，推翻「计数泄漏」方向）

深度核算 RAII 静态平衡、无泄漏——误报的深度是**真实叠加**的：单 worker 的
round-robin 泵（`RunCoroUntilDone` 的 pump 分支）在等待目标阻塞时内联驱动
readyQueue_ 上的其他协程，而每个观察者协程的 `t.result` 又从上一个泵层内重新进入
`RunCoroUntilDone`。N 个并发阻塞的观察者（或一条等待链）在**同一线程的原生栈上叠
N 层嵌套泵**——每层真实占用 RunCoroUntilDone + RunCoroSlice 帧，计数与真实递归
一致，但它是合法并发而非用户递归，不该按「chain too deep」拒绝：

- `test_co_mn_gc_result_waiters.al`：30 个 fire-and-forget 观察者在首帧全部排队，
  单 worker 泵把 30 次 `t.result` 叠成 30 层（上限 24/64）→ 误报 + 观察重投递 8 次。
- `test_co_wait_chain_native_stack.al`：`Chain(50)` 在 ASan（上限 24）下同理触发。

第二处关联缺陷（复现于排查过程，ASan + 并行/压力轮）：**M:N worker 线程用
std::thread 默认 512KB 栈**（macOS），而等待链深度上限按主线程 8MB 预算标定——
链碎片落到单个 worker 后在守卫触发前就击穿 guard page（SIGBUS/SIGSEGV 在
`__cxa_throw`/libunwind 内，排查转储自身在枯竭栈上再崩）。修复前 stress 轮
wait_chain 3/3 全崩（exit 138/139），release 套件因链在 worker 间碎片化 + release
帧小而侥幸贴边通过（Chain(50) × ~9KB ≈ 450KB，贴 512KB 上限）。

## 修复（`d371327e`）

1. **深度上限前的停车逃生（park 逃生）**：`RunCoroUntilDone` 在深度进入
   `cap - 4`（headroom 供停车 teardown 使用——teardown 在全部层帧仍占用时运行，而裸
   throw 展开时栈收缩）且调用者有可停车协程上下文（非 mainCoro_、非 null）时，
   不再进入更深泵：注册为目标的 result waiter（`MnWaitForResult`，单 worker 已
   解除 `!mnParallel_` 门）并按标准 park 路径展开全部保留的层帧；目标完成后
   `FinishCoro` 唤醒观察者、在浅层重派发观察指令。无帧可停车的调用者（模块顶层
   `.result`）保持原 throw——原生栈预算对其仍然成立。停车语义与 assist 分支一致
   （deadline 已过即抛；停车后到期无 per-waiter timer，与并行路径相同）。
2. **worker 栈扩容**：`MnStartWorkers` 在 POSIX 平台以 `pthread_attr_setstacksize`
   给 worker 8MB 栈（pthread_create，关停时 join；SIGURG 抢占遍历同步扩展；
   Windows 保持 std::thread 默认栈，待实机复核）；创建失败回退默认栈 std::thread。

## 验证记录（2026-10-20，ASan 构建 output/bin/al）

- `AL_CO_MAXPROCS=1 test_co_mn_gc_result_waiters.al`：rc=0 PASS（修复前
  "wait chain too deep" ×8、rc=1）。
- `AL_CO_MAXPROCS=1 test_co_wait_chain_native_stack.al` / 并行 / stress×5：全部
  rc=0 PASS；`Chain(5000)` 在单 worker 与并行模式均经停车级联**完整完成**
  （修复前 ASan 必然守卫拒绝或崩溃）。
- ASan 聚焦回归 `--only coroutine,gc --fresh` 三轮全绿：195/195 + 195/195 +
  162/162（含 stress 轮；修复前 stress 轮 wait_chain 3/3 crash + state 抖红）。
- 修复前对照（stash 复核）：并行 wait_chain 直接 rc=139 复现（预存在缺陷，非本
  修复引入）。

## 状态

tofix（等待蓝军验收）
