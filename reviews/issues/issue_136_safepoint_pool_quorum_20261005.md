# Issue #136 — [GC/调度] pool 线程执行 ALang 未纳入 safepoint quorum:mark/sweep 并发变异 + fresh-exec 派发循环死循环

- **分类**: 协程运行时(GC safepoint 屏障覆盖面)
- **风险**: **高**(mark 期容器并发变异 → UAF/崩溃;GC root 撕裂读;屏障计数污染)
- **日期**: 2026-10-05
- **状态**: resolved（2026-10-10 蓝军验收通过（safepoint_pool UT 五探针 + http gc-churn + 全量套件三轮绿）；原记录：修复 `12fa2734` 已合入:动态 quorum + 合成基帧 + 计数污染修正,TSan 0 race、全量门禁绿;见 `tofix_issue_136.md`,待蓝军验收)

## 现象(实测)

三处缺陷,由 `tests/ut/safepoint_pool/`(needs_lang_obj UT)+ ThreadSanitizer 全量插桩实证:

### 1. fresh pool exec 首次调用派发循环死循环(已定位机理)

`VM::EnsureExecBound` 创建的 fresh `VMExec` 帧栈为空(frameDepth_==0)。
`CallFunctionAndReturn`(vm.cc)的嵌套派发循环以 `frameDepth_ > savedFrameDepth`
为外层条件;被调函数帧位于 depth 1,其 `InstReturnVal`(vm.cc)在 depth==1 时走
module-return 分支——**不弹帧**,只置 pc=instsCount 与 moduleReturnedFlag_(嵌套
循环不检查该 flag)。外层条件恒真、ip==ipEnd,循环空转,调用永不返回。

探针输出(`-O2` 构建):

```
FAIL: fresh-exec CallFunctionAndReturn never returned (nested dispatch-loop spin)
Assertion failed: (false && "fresh-exec call spins in the nested dispatch loop"), ...
```

树内无在用消费者:现行 http 流式 chunkCb、dns、fs/os/pty/time/signal 的 pool
完成回调均已整流回事件环在 VM 线程执行,故此缺陷从未被触发;它阻塞了本 issue
第二缺陷的触发路径(任何宿主经 module API 在自有线程执行 ALang 即踩中)。

### 2. mark/sweep 与 pool 线程 ALang 执行并发(无兜底形态;TSan 实证)

屏障 quorum 只含 executor 线程(totalWorkers = main+workers);pool/宿主线程在
`CallFunctionAndReturn` 派发循环内自由执行指令(循环从不调用
`MnEnterSafepointIfRequested`),虽然其 exec 被 mark 作 root 遍历。探针:main
线程 churn(append+周期重建共享 List,AL_GC_THRESHOLD=1)触发 GC 轮,同时多个
std::thread 经 EnsureExecBound + CallFunctionAndReturn 各自向模块可达的
gLists[t] 变异。

**红色证据(ThreadSanitizer 全量插桩,撤销 quorum 修复的对照构建)**:50 个
data race,全部落在缺口预测的位置:

```
10x SUMMARY: data race vm.h:454  Slot::Tag()          (mark 读 Slot vs pool push_back 写)
 5x SUMMARY: data race vm.h:1778 SlotStack::end()      (mark 遍历操作数栈 vs pool push)
11x SUMMARY: data race gc.cc:336-371 SweepPhase        (sweep 摘链/free vs pool 使用)
 5x SUMMARY: data race gc.h:485-486 ClearAllMarks      (mark 清位 vs pool GcNew 预置)
 2x SUMMARY: data race gc.cc:406 MarkPush              (mark 工作栈 vs pool)
```

修复构建下 TSan 报告为 0(见下"验证")。注意:该缺陷在普通/ASan 构建下窗口为
纳秒级(Slot 半写撕裂、vector realloc 旧缓冲读),ASan 探针 10 次不复现——
**TSan 是本缺陷的正确检测器**;ASan 混合链接(插桩 UT + 非插桩归档)会产生
假阳性 bad-free,不可作为证据(本次排查中确认并排除)。

### 3. 屏障计数污染(现存)

pool/宿主线程经 `api->RunFunctionToCompletion` 进入驱动循环时会到达 safepoint
到达点并 ++safepointCount,但不在 totalWorkers 内 → 屏障提前触发(本专项
Phase 3 范围)。

## 缺口后果

1. mark 期容器并发变异(真 UAF):pool 回调 push_back 共享容器(缓冲区
   realloc)与 mark 遍历同一容器并发,mark 读已释放旧缓冲。
2. mark 期遍历 pool exec frameStack_ 时该线程正 push/pop 帧——同类撕裂读。
3. 现存计数污染:pool 线程经 `api->RunFunctionToCompletion` 进入驱动循环时会
   到达 safepoint 点并 ++safepointCount,但不在 totalWorkers 内 → 屏障提前触发。
4. 单 worker 运行时无屏障(不建 sched_),HandleGcThreshold 调用线程 inline
   收集,形态更弱。

现有缓解(kMinGcIntervalMs=100 限频、GcNew 预置 marked=true、sweeping gate、
registerMutex_)均为时序性压制,非正确性保证。

## 根因方向

- fresh-exec 无合成基帧(InstReturnVal 的 depth==1 module-return 语义与
  嵌套循环终止条件不兼容);
- quorum 成员资格是静态的(建池时定死),而"正在执行 ALang"是动态的——
  Go runtime 的 P-token 模型("执行 Go 代码 ⟺ 持有 P ⟺ 在 STW quorum 内",
  entersyscall 交 P / exitsyscall 取 P / cgocallback needm-dropm)是本问题的
  成熟先例。

## 修复方向(专项实施中,方案见 alang_sp.md)

1. EnsureExecBound 推合成基帧(修复缺陷 1;**注册进 poolExecs_ 必须在基帧初始化
   之后**——注册顺序颠倒会与 mark 的 TraceFrameStack 竞争,TSan 实证);
2. 动态 quorum:CallFunctionAndReturn 入口 join / 出口 leave(per-exec 深度
   计数,仅最外层),**join 后、PushFrame 前立即 safepoint 到达**(Go 的
   block-on-exit-syscall 形态——collecting 轮的 quorum 已被消费,不等新成员,
   先 park 再推帧);嵌套循环第 0 条起每 64 条检查 safepoint;pool 参与者
   只 park 不收集(GcMarkRoots 遍历 coordinator-only 结构);GcGuard 区内
   延迟到达(守卫只挡本线程 inline collect,挡不住跨线程屏障轮);
3. HandleGcThreshold:请求屏障时 poke 事件环(main 困泵时 quorum 有界);
   Pre-Run(未 runReady)inline 保留;**post-shutdown(sched_ 已删)必须跳过
   而非 inline——残留 pool 调用的 inline collect 会与其它 pool 线程并发**;
4. 单 worker 统一(恒建 sched_;MnConfigure 必须先于 sysmon_.Start——sysmon
   poll 读 sched_);mainThreadId_ 在 VM 构造时记录(避免与 pre-Run 的
   pool-exec 绑定竞争);MnShutdownWorkers 先 sysmon_.Stop 再 delete sched_;
5. RunFunctionToCompletion pool 支持(membership 覆盖驱动 span);
6. 配套:list/dict reduce 的 accumulator 跨回调 TempRoot(现存漏标,sorted 的
   keyCache 同款);EvalOrExec 派发循环与 JIT back-edge tick 的 safepoint
   到达点(pool 成员在 eval/trace 内也要能到达,否则 quorum 停摆)。

## 验证

- 修复构建:TSan 全量插桩 **0 data race**(核心目标:屏障协议无竞争);全量
  ASan 10/10 通过;普通 `-O2` 8/8 通过;单 worker 与并行模式均覆盖。
- 撤销构建(TSan):50 race(见上)。
- TSan 运行时专属崩溃已分诊完毕(两层):
  1. **真 race(已修)**:单 worker 模式 `LockGlobalVars()` 是 no-op
     ("单线程"假设),pool 成员并发跑 ALang 时 main 的
     `InstIncLocal → SyncModuleAttr → attrs.Insert` 与 pool 侧读竞争——
     修复:存在 pool 成员期间全局锁真实生效(`LockGlobalVars` 检查
     `poolMembers > 0`;纯单 worker 保持无锁快路径)。修复后 TSan 0 race。
  2. **既有野写(open → issue_137)**:TSan 二进制下
     `ReapDeadUpvalues` 读到 `allUpvalues_ == 0x52/0x56`(CodeType 枚举值)
     ——一个先于本专项、落点随成员布局漂移的越界写。专项新增字段插入
     vm.h 中部时它踩中关键字段;三字段**尾置**后落点回到无害区
     (mini 6/6、UT 全绿、0 race)。二分(B1/B2/B3 行为逐级回退至等价
     HEAD 仍崩)证明与专项行为改动无关;同日 HEAD 对照确认基准无回退。
     详见 issue_137。
- 套件:`tests/run.sh` 默认轮自动运行 ut/safepoint_pool(普通构建,守护
  spin/回归/停摆);**race 检测属 TSan 轮**(Linux `build.sh -T` 常态化门禁,
  见 alang_sp.md 阶段 4;上述 TSan-only 残留不阻塞普通门禁)。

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
