#197 — [vm/coroutine] 主协程停泊帧栈残留 stale frame：resume 侧无界检出 + 二次方扫描 + 退出 drain 放大（下游 TUI 退出后 CPU 风暴数分钟）

- 类别：协程运行时（M:N park/resume 帧栈 swap 不变量）
- 风险：高（帧栈不变量 `frameDepth_ == frameStack_.size()` 被破坏且无恢复路径；陈旧帧 vars 钉住引用，长期运行内存单调增长）
- 日期：2026-10-22
- 状态：tofix（2026-10-22 红方修复 `8d9f2557` 落树待验收：park 时 `ClearDeadFrame` 清扫 stackDepth 之上死帧残留 + 删除看错向量的 park 侧审计；守卫 `test_co_park_stack_residue` 有牙验证（去清扫红/恢复绿）+ 聚焦套件 4 轮全绿 + 2026-10-24 新树复跑全绿。详见 `tofix_issue_197.md`）

## SPEC 中预期行为引用

- §13.3 调度机制：协程时间片边界停泊，"等待 I/O 完成后恢复——恢复必须从保存的
  完整栈继续"；停泊保存的 `hf->stack` 与 `hf->stackDepth` 应满足
  `stackDepth == stack.size()`（栈顶即当前深度），恢复后一切高于深度的帧都应
  是零占用复用槽。
- 违反点：`hf->stack` 中长期残留 `stackDepth` 之上带 slots/vars 的帧
  （`[DEPTH] resume ... stale frame at [i] slots=0 vars=N`），每次 resume 重新
  检出、永不清理。

## 观测行为（实测）

下游 TUI 应用（tide，`main.al`，9 worker M:N 模式）一次会话：

1. stderr（error.log，29,263,160 字节）共 350,678 行，其中 **323,229 行（92%）
   是 `[DEPTH] resume coro=1 stale frame` 刷屏**。检出主体恒为同一帧
   `hf=0x106fe0010`（主协程），var 计数签名反复出现（3/5/16/9）。
2. 残留区间随时间增长：日志首行 `depth=5 stale frame at [5] slots=0 vars=3`，
   尾段已到 `depth=7 stale frame at [21..27]` 与
   `depth=14 stale frame at [14..27]`（栈总量 ~28 帧，残留 13–22 帧）。
   每次恢复对整个残留区间做 O(n) 扫描 + fprintf → 二次方 CPU + 29MB 日志洪泛。
3. 用户退出应用（`exit: 0` 已打印）后进程仍存活 5 分钟以上：
   - 阶段一（~2 CPU 核）：主线程 `MnShutdownWorkers → pthread_join`，9 个
     worker 仍在跑协程切片（`InstForInAdvance`/`AppendSlotStr`/
     `GcStringPool::Intern`，争抢全局 `containerMutex_`）——drain 模式在消化
     应用的后台 AttributeError 重试协程风暴（tide.log 的 RecordWorkFault 行在
     退出后仍持续 ~1 分钟）。
   - 阶段二：`~VM() → CleanupCoroNativeContexts` 单核空转。
   - 阶段三：`GcCollector::ReleaseAll` 逐对象释放 67GB 堆
     （physical footprint 63.2G@14:44 → 67.1G@14:47，VM_ALLOCATE 86.4G /
     707,752 区域，DefaultMallocZone 25.1G）。堆膨胀主体疑似 #194 棘轮族
     （风暴期 alloc 速率远超 GC 轮次），但陈旧帧 vars 钉引用为持续放大项。
   - 全程 `sample`（macOS）四份线程采样覆盖三阶段，主线程栈逐阶段演进。
4. `FrameDepthSane`（vm_exec.h:163）只校验 `frameDepth_ <= frameStack_.size()`
   （深度越界方向）；`frameDepth_ < frameStack_.size()`（欠深度方向）不触发
   `BustFrameConfusion`，无任何恢复/清理路径。

## 复现测试用例

- **落盘守卫**：`tests/coroutine/test_co_park_stack_residue.al`（+ `.env` 钉
  `AL_CO_SCHED_STRESS=on` / `AL_GC_THRESHOLD=1`）。父进程以 `AL_DEPTH_TRACE=1`
  拉起子进程跑"深 throw + catch 内 park"风暴（主协程 20 轮 × 8 层深链 +
  8 spawn 协程 × 10 轮），断言子进程输出无任何 `[DEPTH]` 行且功能断言全过。
- **状态**：已转绿（随修复 `8d9f2557`）。修复前验证为红：临时移除清扫后三轮
  全红（子进程输出 `[DEPTH] resume coro=1 ... stale frame`），恢复后三轮全绿。
- 最小复现代码内嵌于守卫子脚本（TMPDIR 运行时生成），不再单列。

## 根因方向

1. **残留帧的产生者**（待逐指令定位）：某条路径在不弹出 `frameStack_` 元素的
   前提下回退 `frameDepth_`（首要嫌疑：异常展开到 catch 落点 / 深链
   unwinding / `wait` 驱动链回退），或某路径压帧不推进深度。此后
   park 保存 `hf->stackDepth = frameDepth_`（slice.cc:1514）把残留固化进
   停泊栈，resume 侧检出于 slice.cc:328-334。
2. **park 侧诊断检查看错向量**（次要，独立可修）：slice.cc:1521-1528 的
   `[DEPTH] park` 检查在 `swap` 与 `frameDepth_ = 0` 之后扫描
   `E().frameStack_`——那是换出的上一轮停泊缓冲（待执行器复用），而非刚换入
   `hf->stack` 的活动帧。应以 `hf->stackDepth` 为起点扫 `hf->stack`。
3. **退出 drain 放大**：正常退出 `MnShutdownWorkers(drain=true)`
   （call.cc:3938）等待全部就绪队列清空，自重入的故障重试协程使 exit 后
   CPU 风暴延续；`drain=false` 路径的注释（scheduler.cc:165-167）已承认该
   形态，但正常退出未设防。

## 复现命令

```sh
# 下游应用形态（tide 会话：TUI + 后台工作协程反复 AttributeError 重试）
# 1) 运行 tide，正常退出（exit: 0 打印后）
#    观察: 进程存活 5min+，前 ~2min 双核（worker drain），ps TIME 持续增长
#    stderr 大量 "[DEPTH] resume coro=1 ... stale frame"
# 2) 原生层验证（退出后挂起时）:
#    sample <pid> 3          # 主线程 MnShutdownWorkers→pthread_join;
#                            # worker 栈 RunCoroSlice→InstForInAdvance→mutex
# 最小复现构造方向（修复时使用）: 深调用链中 try/catch 捕获后停泊（wait/sleep），
# resume 后再停泊——检查 hf->stack 是否残留高于 stackDepth 的带 vars 帧。
```

## 证据留存说明

29MB 原始 error.log 已被下游应用重启截断（仅存尾部 20KB 于会话临时目录），
关键行已内联上文；四份线程采样与 vmmap 摘要在会话临时目录，不复入树。
