# tofix_issue_136 — pool 线程执行 ALang 未纳入 safepoint quorum:mark/sweep 并发变异 + fresh-exec 派发循环死循环

- **根因**(三处缺陷同源:quorum 成员资格静态(建池时定死),而「正在执行 ALang」是动态的):
  1. fresh pool exec(EnsureExecBound)无合成基帧——嵌套派发循环以 `frameDepth_ > savedFrameDepth`
     为终止条件,depth==1 的 module-return 分支不弹帧 → 循环空转,调用永不返回;
  2. pool/宿主线程在 `CallFunctionAndReturn` 派发循环内自由执行指令(从不调用
     `MnEnterSafepointIfRequested`),屏障 mark/sweep 与其容器变异并发——TSan 全量插桩实证
     50 data race(Slot::Tag、SlotStack::end、SweepPhase、ClearAllMarks、MarkPush);
  3. pool 线程经 `RunFunctionToCompletion` 到达 safepoint 点并 `++safepointCount` 但不在
     totalWorkers 内 → 屏障提前触发(计数污染)。
- **修复**(提交 `12fa2734`,`lang/c/vm/vm.cc` +560 / `vm.h` +91):
  - Go P-token 形态动态成员资格:`CallFunctionAndReturn` 最外层入口 join / 出口 leave
    (per-exec `poolQuorumDepth_` 计数);join 后、PushFrame 前立即 safepoint 到达
    (collecting 轮的 quorum 已消费,先 park 再推帧);
  - 嵌套派发循环、eval 循环、JIT back-edge tick 按节奏(每 64 条)到达 safepoint;
    pool 成员只 park,executor 经 `quorumReached` 认领收集;
  - fresh pool exec 推合成基帧;`poolExecs_` 注册在基帧初始化之后(顺序颠倒与 mark 的
    TraceFrameStack 竞争,TSan 实证);
  - 调度器恒建(单 worker 同走屏障,屏障成为唯一收集路径);HandleGcThreshold 请求屏障时
    poke 事件环;post-shutdown 跳过 inline collect;`LockGlobalVars` 在 pool 成员存在期间
    真实生效;sysmon 启动/关闭顺序修正;
  - `RunFunctionToCompletion` 的 membership 覆盖驱动 span(消除计数污染);
  - 配套:list/dict reduce 的 accumulator 跨回调 TempRoot(`accRoot`)、sorted keyCache
    元素 TempRoot;新增 http POST 流式 GC churn 守卫 `tests/http/test_http_post_streaming_gc_churn.al`。
- **验证**:
  - `tests/ut/safepoint_pool/`(needs_lang_obj C++ UT):修复构建 TSan 全量插桩 **0 data race**
    (撤销 quorum 修复的对照构建 50 race);普通 `-O2` 8/8、全量 ASan 10/10;单 worker 与并行模式均覆盖;
  - 套件默认轮自动运行 ut/safepoint_pool(守护 spin/回归/停摆);全量测试绿;
    benchmark 无回归(`docs/agents/baselines.md` 2026-10-06 门禁记录)。
- **状态**: resolved(2026-10-09 蓝军验收通过:UT 五探针复跑全绿 + 全量套件三轮 1113+1097+246 + benchmark 无回归)
