# Issue #136: [GC/调度] pool 线程执行 ALang 未纳入 safepoint quorum（GC 屏障等待到齐的线程集合）：mark/sweep 并发变异与 fresh-exec 派发循环死循环

- **分类**: 协程运行时(GC safepoint 屏障覆盖面)
- **风险**: **高**(mark 期间容器被并发变异会造成 UAF（释放后使用）或崩溃；GC root 遭撕裂读；屏障计数被污染)
- **日期**: 2026-10-05
- **状态**: resolved（2026-10-10 审计方验收通过：safepoint_pool UT 五探针、http gc-churn 与全量套件三轮全部通过。原记录：修复 `12fa2734` 已合入，内容为动态 quorum、合成基帧与计数污染修正，TSan 0 race、全量门禁绿；见 `tofix_issue_136.md`，当时待审计方验收）

## 现象(实测)

三处缺陷，由 `tests/ut/safepoint_pool/`（needs_lang_obj UT）配合 ThreadSanitizer 全量插桩实证:

### 1. fresh pool exec 首次调用派发循环死循环(已定位机理)

`VM::EnsureExecBound` 创建的 fresh `VMExec` 帧栈为空(frameDepth_==0)。
`CallFunctionAndReturn`(vm.cc)的嵌套派发循环以 `frameDepth_ > savedFrameDepth`
为外层条件。被调函数帧位于 depth 1，其 `InstReturnVal`(vm.cc)在 depth==1 时走
module-return 分支，该分支**不弹帧**，只置 pc=instsCount 与 moduleReturnedFlag_
（嵌套循环不检查这个 flag）。于是外层条件始终为真且 ip==ipEnd，循环空转，调用永不返回。

探针输出(`-O2` 构建):

```
FAIL: fresh-exec CallFunctionAndReturn never returned (nested dispatch-loop spin)
Assertion failed: (false && "fresh-exec call spins in the nested dispatch loop"), ...
```

树内目前没有使用这条路径的消费者。现行 http 流式 chunkCb、dns、fs/os/pty/time/signal
的 pool 完成回调都已经改回事件环、在 VM 线程执行，所以这个缺陷从未被触发。但它挡住了本
issue 第二缺陷的触发路径：任何宿主经 module API 在自有线程执行 ALang 就会踩中。

### 2. mark/sweep 与 pool 线程 ALang 执行并发（没有任何保底拦截；TSan 实证）

屏障 quorum 只包含 executor 线程(totalWorkers = main+workers)。pool/宿主线程在
`CallFunctionAndReturn` 派发循环内自由执行指令，因为循环从不调用
`MnEnterSafepointIfRequested`，尽管其 exec 会被 mark 当作 root 遍历。探针做法：main
线程 churn（反复创建并丢弃对象：append 并周期重建共享 List，AL_GC_THRESHOLD=1）触发 GC
轮，同时多个 std::thread 经 EnsureExecBound + CallFunctionAndReturn 各自向模块可达的
gLists[t] 做变异。

**红色证据（ThreadSanitizer 全量插桩、撤销 quorum 修复的对照构建）**：50 个
data race，全部落在缺口分析预测的位置：

```
10x SUMMARY: data race vm.h:454  Slot::Tag()          (mark 读 Slot vs pool push_back 写)
 5x SUMMARY: data race vm.h:1778 SlotStack::end()      (mark 遍历操作数栈 vs pool push)
11x SUMMARY: data race gc.cc:336-371 SweepPhase        (sweep 摘链/free vs pool 使用)
 5x SUMMARY: data race gc.h:485-486 ClearAllMarks      (mark 清位 vs pool GcNew 预置)
 2x SUMMARY: data race gc.cc:406 MarkPush              (mark 工作栈 vs pool)
```

修复构建下 TSan 报告为 0（见下文"验证"）。注意：该缺陷在普通或 ASan 构建下的竞争窗口是
纳秒级的（Slot 半写撕裂、vector realloc 后读旧缓冲），ASan 探针跑 10 次都不复现。
**TSan 才是本缺陷的正确检测器**。ASan 混合链接（插桩 UT 加非插桩归档）会产生
假阳性 bad-free，不能作为证据，这一点在本次排查中已确认并排除。

### 3. 屏障计数污染(现存)

pool/宿主线程经 `api->RunFunctionToCompletion` 进入驱动循环时，会到达 safepoint
到达点并 ++safepointCount，但它不在 totalWorkers 之内，于是屏障会被提前触发。这属于
本专项 Phase 3 的范围。

## 缺口后果

1. mark 期容器并发变异（真正的 UAF）：pool 回调 push_back 共享容器（触发缓冲区
   realloc）与 mark 遍历同一容器并发进行，mark 读到了已释放的旧缓冲。
2. mark 遍历 pool exec 的 frameStack_ 时，该线程正在 push/pop 帧，构成同类的撕裂读。
3. 现存的计数污染：pool 线程经 `api->RunFunctionToCompletion` 进入驱动循环时会
   到达 safepoint 点并 ++safepointCount，但它不在 totalWorkers 之内，屏障因此提前触发。
4. 单 worker 运行时没有屏障（不创建 sched_），HandleGcThreshold 的调用线程直接 inline
   收集，防护形态更弱。

现有缓解手段（kMinGcIntervalMs=100 限频、GcNew 预置 marked=true、sweeping gate、
registerMutex_）都只是时序上的压制，不是正确性保证。

## 根因方向

- fresh-exec 没有合成基帧：InstReturnVal 在 depth==1 的 module-return 语义与
  嵌套循环的终止条件不兼容。
- quorum 的成员资格是静态的（建池时定死），而"正在执行 ALang"是动态的状态。
  Go runtime 的 P-token 模型是这个问题成熟的先例："执行 Go 代码 ⟺ 持有 P ⟺ 在 STW
  quorum 内"，进入系统调用时 entersyscall 交还 P，退出时 exitsyscall 取回 P，
  cgocallback 用 needm-dropm 处理。

## 修复方向（专项实施中，完整方案见 alang_sp.md）

1. EnsureExecBound 推入合成基帧，修复缺陷 1。**注册进 poolExecs_ 必须放在基帧初始化
   之后**：注册顺序颠倒会与 mark 的 TraceFrameStack 竞争，这一点已由 TSan 实证。
2. 动态 quorum：CallFunctionAndReturn 入口 join、出口 leave（按 per-exec 深度
   计数，只在最外层操作）。**join 之后、PushFrame 之前必须立即做一次 safepoint
   到达**，采用 Go 的 block-on-exit-syscall 形态：collecting 轮的 quorum 已被消费、
   不等新成员，所以线程要先 park（挂起等待）再推帧。嵌套循环从第 0 条起每 64 条
   检查一次 safepoint。pool 参与者只 park、不参与收集（GcMarkRoots 只遍历
   coordinator-only 的结构）。GcGuard 区内延迟到达：守卫只挡本线程 inline collect，
   挡不住跨线程的屏障轮。
3. HandleGcThreshold：请求屏障时 poke 事件环，使 main 被困在泵里时 quorum 仍有界；
   Pre-Run（未 runReady）阶段的 inline 收集保留。**post-shutdown（sched_ 已删除）必须
   跳过而不是 inline**：残留 pool 调用的 inline collect 会与其它 pool 线程并发。
4. 单 worker 模式统一（始终创建 sched_；MnConfigure 必须先于 sysmon_.Start，因为
   sysmon poll 会读 sched_）；mainThreadId_ 在 VM 构造时记录，避免与 pre-Run 的
   pool-exec 绑定竞争；MnShutdownWorkers 先 sysmon_.Stop 再 delete sched_。
5. RunFunctionToCompletion 增加 pool 支持（membership 覆盖驱动 span 期间）。
6. 配套修改：list/dict reduce 的 accumulator 要跨回调挂 TempRoot（这是现存的漏标，
   sorted 的 keyCache 同款问题）；EvalOrExec 派发循环与 JIT back-edge tick 增加
   safepoint 到达点（pool 成员在 eval/trace 内也要能到达，否则 quorum 会停摆）。

## 验证

- 修复构建：TSan 全量插桩 **0 data race**（核心目标：屏障协议无竞争）；全量
  ASan 10/10 通过；普通 `-O2` 8/8 通过；单 worker 与并行模式均覆盖。
- 撤销构建（TSan）：50 race（见上文）。
- TSan 运行时专属崩溃已分诊完毕，共两层：
  1. **真 race（已修）**：单 worker 模式下 `LockGlobalVars()` 是空操作，依据的是
     "单线程"假设。pool 成员并发跑 ALang 时，main 侧
     `InstIncLocal → SyncModuleAttr → attrs.Insert` 与 pool 侧读形成竞争。
     修复方式：只要存在 pool 成员，全局锁就真实生效（`LockGlobalVars` 检查
     `poolMembers > 0`）；纯单 worker 保持无锁快路径。修复后 TSan 0 race。
  2. **既有野写（已开为 issue_137）**：TSan 二进制下
     `ReapDeadUpvalues` 读到 `allUpvalues_ == 0x52/0x56`（CodeType 枚举值）。
     这是一个先于本专项就存在的越界写，落点随成员布局漂移。专项新增字段插入
     vm.h 中部时，它恰好踩中关键字段；把三个字段**放到结构尾部**后，落点回到无害区
     （mini 6/6、UT 全绿、0 race）。二分实验（B1/B2/B3 行为逐级回退到等价
     HEAD 仍崩）证明它与专项的行为改动无关；同日以 HEAD 对照确认基准无回退。
     详见 issue_137。
- 套件：`tests/run.sh` 默认轮自动运行 ut/safepoint_pool（普通构建，守护
  spin、回归与停摆）；**race 检测属于 TSan 轮**（Linux `build.sh -T` 已作为常态化门禁，
  见 alang_sp.md 阶段 4；上述仅 TSan 可见的残留不阻塞普通门禁）。

## 复现

```bash
# 套件内:tests/run.sh(默认轮含 ut/safepoint_pool)
# 手动 TSan 验证(全量插桩,勿混链):
srcs=$(find lang -name '*.cc' -not -path '*CMakeFiles*' -not -path '*/cli/*' -not -path '*/api/*')
# 逐个 c++ -fsanitize=thread -c(同 tests/run.sh 的 needs_lang_obj 编译参数)→ ar
c++ -std=c++17 -O1 -g -fsanitize=thread -o /tmp/sp_ut/ut \
  tests/ut/safepoint_pool/test_safepoint_pool.cc <archive> \
  -I lang/c/vm -I lang -I lang/c -I lang/ir -I lang/c/compiler -lpthread
AL_GC_THRESHOLD=1 /tmp/sp_ut/ut   # 修复:无 TSan 报告;撤销 quorum 修复:50 race
```
