# tofix_issue_197: 主协程停泊时帧栈残留数据的清扫（开发方处置）

- **状态**: tofix（待审计方验收）
- **处置日期**: 2026-10-24（修复合入主干 2026-10-22）
- **修复提交**: `8d9f2557`（fix(vm): sweep dead frame residue out of parked coroutine stacks）

## SPEC 引用

- `A_LANG_SPECIFICATION.md` §13.3（调度机制）：协程在时间片边界停泊，"恢复必须从
  保存的完整栈继续"。这意味着停泊保存的 `(hf->stack, hf->stackDepth)` 应满足
  `stackDepth == 栈的活区边界`，深度之上的帧都是内容为零、等待复用的槽位。
- §22（实现限制）与 §24.4（watchdog 与诊断开关）：`AL_DEPTH_TRACE` 是诊断审计门。

## 根因

1. 复用设计与停泊固化：`PopFrame`（lang/c/vm/vm.h）只回退 `frameDepth_`，
   不清向量元素（EstablishFrame 复用时才重置）。异常展开跳帧后，被展开帧的
   vars/slots 留在向量高位。随后在更浅深度停泊时
   （`RunCoroSlice` park 点，slice.cc `E().frameStack_.swap(hf->stack)`）残留被
   固化进 `hf->stack`。
2. 引用被固定为 GC 根：mark 遍历访问 `hf->stack` 的全部帧（gc.cc `GcType_HeapFrame`
   子节点遍历，无 stackDepth 裁剪）。残留 vars 成为每轮 GC 的根集，其引用的
   对象在停泊/恢复各周期中被反复固定住，无法回收。
3. 审计放大：`AL_DEPTH_TRACE` 的 resume 侧审计每周期对残留区做 O(n) 扫描加
   fprintf。下游 tide 会话 29MB stderr 中 92%（323,229 行）是该输出，且退出
   drain 阶段 worker 争抢 `containerMutex_` 空转数分钟。
4. 次要缺陷（一并修）：park 侧诊断检查在 swap 与 `frameDepth_ = 0` 之后才扫描
   `E().frameStack_`。那读的是换出的上一轮复用缓冲，而非刚停泊的活动帧，报告错位。

## 修复内容（`8d9f2557`）

- `VM::ClearDeadFrame(Frame &)`（lang/c/vm/vm.h，PopFrame 相邻）：释放死帧的
  全部持引用字段（slots/vars/names/symbolIndex/captureCells/upvalues/
  retainedCallable/moduleObject/initializerOverrides/returnStack/savedVars），
  与 EstablishFrame 复用时重置的字段集合一致。
- park 时清扫（lang/c/vm/core/coro/slice.cc，`RunCoroSlice` park 分支）：
  `hf->stackDepth` 保存后立即对 `[stackDepth, size)` 区间逐帧 `ClearDeadFrame`。
  全仓仅此一处 park 固化点（`frameStack_.swap(hf->stack)` 全仓两处：resume 322 /
  park 1513；generator 由驱动者嵌套运行，走同一 park 点；RunFunctionToCompletion
  构建新栈，无残留），覆盖完整。
- 删除 park 侧看错向量的诊断检查；resume 侧审计保留为不变量哨兵（清扫后
  必须静默）。

## 验证

- 守卫：`tests/coroutine/test_co_park_stack_residue.al`（+ `.env` 固定
  stress+GC1）——父进程以 `AL_DEPTH_TRACE=1` 拉起子进程，跑"深 throw + catch 内
  park"风暴（主协程 20 轮 × 8 层深链 + 8 spawn 协程 × 10 轮），断言子进程输出
  无任何 `[DEPTH]` 行且功能断言全过。修复前去掉清扫做二分验证时三轮全红，恢复
  清扫后全绿——守卫有效。
- 覆盖面论证：清扫点唯一性核查（枚举 swap 站点）+ 确认 mark 全帧遍历语义。
- 回归：coroutine+gc 聚焦套件（含 SPEC/UT/mem/cache 子套件）4 轮
  228/206/168/40 全部通过（修复当轮）；2026-10-24 在 GC 批次后的新树（41 提交，
  含 park teardown 时序改动与环收集器合入主干）复跑守卫三轮全绿。
- 问题单：`reviews/issues/issue_197_coro_parked_stack_stale_frames_20261022.md`。

## 遗留（另案，非本缺陷本体）

- 正常退出 `MnShutdownWorkers(drain=true)`（call.cc）等待全部就绪队列清空的
  语义未动：主协程结束后，自重入故障重试协程仍会使 exit 后 CPU 占用延续至队列排空。
  是否放弃 drain 属行为设计决策，不在本单范围。
