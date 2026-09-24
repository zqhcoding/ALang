# 路线 B：共享内存 M:N 影响面分析（下一阶段地基）

日期：2026-09-16。状态：方向已定案（见 `design/coro_concurrency_plan.md` D1），本文档是迁移的**影响面清单与阶段划分**，供路线 B 启动时展开为详细设计。

目标形态（Go 式）：ALang 协程在 N 个 OS 线程间迁移执行（M:N），共享单一 GC 堆，调度器 work-stealing，`AL_CO_MAXPROCS` 控制并行度。语言层不引入裸线程（D4）。

---

## 1. 被打破的单线程不变量清单

当前运行时一切建立在"堆只被 VM 线程触碰"之上。以下逐项列出依赖点与改造方向：

### 1.1 GC 堆与分配器

| 不变量依赖 | 位置 | 改造 |
|---|---|---|
| `GcHeader.refcount` 非原子加减 | `lang/c/vm/gc.h` | refcount 原子化（relaxed）或去 refcount 化（见 1.2） |
| `SlabAllocator` 每尺寸桶链无锁 | `gc.h:104` | per-thread allocation cache + 全局页池锁（Go tcmalloc 式 mcache/mcentral） |
| mark-sweep 在 VM 线程 STW 执行，root = `readyQueue_`/栈/模块帧 | `gc.cc` | STW safepoint 协议：所有 worker 线程在 safepoint（协程边界）停住；GC 线程或主线程执行 mark-sweep；并发 mark 为后续优化，首版不要求 |
| 堆对象只被单线程读写 | 全局 | 语言层允许真数据竞争（Go 哲学：竞争是 bug，不引入读写锁）；运行时内部容器（list/dict/str 缓冲）需要文档说明"并发读写即未定义"，与 Go map 一致 |

### 1.2 引用计数去留（关键架构决策）

- 现状：GC 对象带 refcount，GcRef/GcUnref 散布全部运行时代码（VM、native 模块、JIT）。
- 路线 B 原子化 refcount：改动面小但每对象访问多一次原子开销，且环/瞬时计数逻辑要复核。
- 备选：过渡到纯 mark-sweep（去 refcount），GcRef/GcUnref 退化为 no-op——改动面大（~所有 GcRef 调用点），但长期与 safepoint GC 自洽。
- **建议**：首版原子化 refcount 保正确，纯 mark-sweep 作为路线 B 内的第二步。

### 1.3 全局单例与表

| 依赖 | 位置 | 改造 |
|---|---|---|
| `nameIntern_` interning 表 | `vm.h` | 读写锁或分片锁；intern 冲突检测原子化 |
| thread-local retainer 集（native Make* 注册清扫） | SPEC §21.8 | 改为 per-(thread,call-scope) 栈；native 模块不再假设"我的线程就是 VM 线程" |
| `CoroCompletionHub` / `BlockingWorkQueue`（进程级单例） | `modules/common/` | 多事件循环分片或 hub 分片化；完成回调必须投递到**拥有该协程的调度器线程**（affinity，见 1.5） |
| stdout 写串行化状态（owner 协程 + FIFO 队列） | `vm.cc` WriteStdoutCooperative | 队列加锁；owner 语义保持（协程可能迁移线程，状态必须跟协程走而不是跟线程走） |
| stdin watcher / rewind 状态 | `vm.cc` | 同上，状态挂协程不挂线程 |

### 1.4 JIT

| 依赖 | 位置 | 改造 |
|---|---|---|
| trace 假设单线程执行流 | `lang/c/jit/` | trace 缓存线程安全（读多写少，RCU/锁）；trace 内全局状态（recorder hook、计数器）per-thread 化；W^X 映射本身线程安全 |
| back-edge yield 检查（波次 1 产物） | trace 编译期 | 检查目标从全局标志改为**当前协程**的标志（TLS 获取当前协程 → 与解释器同一 currentCoro 来源），逻辑不变 |

### 1.5 调度器与事件循环

| 依赖 | 位置 | 改造 |
|---|---|---|
| `readyQueue_` 单 vector + `currentCoro_` | `vm.h:2647` | per-thread runqueue + 全局窃取队列；`currentCoro_` 改 TLS；协程跨线程迁移时保存/恢复的上下文必须完全自包含（HeapFrame 已自包含栈，需核查 native 侧缓存的 currentCoro 指针全部改经 TLS 取） |
| `lang::EventLoop` 单例（epoll/kqueue） | `event_loop.h` | 每调度器线程一个 loop（Go netpoll 模式：fd watcher 结果 → 唤醒拥有等待协程的队列）；`PostCallback` 需带目标线程 |
| watchdog 单线程假设 | `watchdog.cc` | 多线程心跳聚合 |
| `RunCoroUntilDone` 的嵌套泵模型（`.result` 内联泵全部队列） | `vm.cc:16433` | 改为真正的调度循环 + 条件变量 park/unpark；嵌套泵语义（嵌套 `.result` 期间运行其它协程）需要重新定义或保留为"当前线程协助执行" |

### 1.6 native 模块契约

| 依赖 | 位置 | 改造 |
|---|---|---|
| §21.6 值创建/清扫契约假设单 VM 线程 | `module_api.cc` | api 表按线程分发；Make* retainer 集线程局部化（1.3）；文档重写 |
| 各模块 worker 线程 marshal 回 VM 线程的模式 | `modules/*/` | 回投目标从"唯一 VM 线程"改为"协程所属调度器"——需要完成回调携带协程 id → 目标队列映射 |
| glibc `FILE*` 线程局部性（fs 模块同步豁口的根因） | `modules/fs/` | 路线 B 后可重新评估：FILE* 用 `fs.open` 的 `fileno` + 非阻塞化，或改 openat/read 系 |

## 2. 迁移阶段划分（每阶段可独立验收、可回退）

1. **S1 原子化与线程安全地基**：refcount 原子化；intern 表/全局单例加锁；`GcNew` 线程安全。验收：全量测试（仍单线程跑），无行为变化。
2. **S2 TLS 化**：currentCoro、retainer、日志 coro id 等改 TLS；单例改 per-thread 或加锁。验收：同上，纯重构。
3. **S3 双协程双线程试运行**：两个调度器线程、**各自独立堆**（先不做共享堆）跑协程——验证调度/TLS/事件循环分片，不含共享堆难题。此阶段语义等价于路线 A，作为里程碑风险剥离。
4. **S4 共享堆 + safepoint GC**：堆共享、GC safepoint 协议（所有调度器线程在协程边界可达 safepoint）、原子 refcount 生效。同步原语（波次 3/5 产物）替换为线程安全实现。这是最大风险阶段。
5. **S5 work-stealing + AL_CO_MAXPROCS**：per-thread runqueue + 窃取；默认并行度 = CPU 数。
6. **S6 收尾**：并发 mark GC（可选）、LockOSThread 逃生舱、`coroutines()` 内省补全（线程归属）。

## 3. 语义决策点（路线 B 启动前需定案）

- 嵌套 `.result` 的跨线程语义：保留"协助执行"还是改为纯 park？
- 调度确定性放弃范围：文档已按 D7 只承诺结构性性质（FIFO/唤醒序按到达序），调度顺序本身明确为"不承诺确定性"——需要 SPEC 全文一致性梳理。
- Go 式 `GOMAXPROCS` 对应 `AL_CO_MAXPROCS`；`time.slice`/时间片常量是否暴露调参。
- panic/recover（波次 4 产物）在真并行下的展开协议：safepoint 内展开 vs 立即退出线程再处理。
- watchdog 多线程版 hang 判定（单线程卡死 vs 全局卡死）。

## 4. 明确不做

- 语言级裸线程（D4）；共享内存读写锁原语（Go 哲学：竞争是 bug）；进程级 worker（D3）。
- tensor 相关流程不在本方案范围。

---

## 5. S1 交付记录（2026-09-18）

- **refcount 原子化**：`GcHeader.refcount` → `std::atomic<int>`（interned 标志仍占
  bit 30，与计数同字原子化，interned 串因此永不归零、免于释放路径的语义保持不变）；
  `GcRef`/`GcUnref` 用 relaxed/acq_rel；GC 内部 pin（0x7FFFFFFF）、sweep 存活检查、
  手动递减全部改原子操作，守卫语义逐点保持。
- **分配器线程安全**：SlabAllocator 改 per-thread freelist 缓存（分配/释放热路径
  零锁），仅页切分走互斥；统计计数与 pageCount 原子化；`GcNew` 的全对象链表注册
  加锁、allocCount 原子化（Collect 仍只在 VM 线程跑，safepoint 化属后续阶段）。
- **intern 表加锁**：`StringInternTable` 与 `GcStringPool` 用 recursive_mutex——
  Intern → GcNew → OnAlloc → Collect → GcMarkRoots → GcTraceAll 是同线程重入路径，
  非递归锁会自死锁（已验证该调用链存在）。
- **连带修复**：`InternDeep` 的 Dict 整体 `std::move` 改为仅 detach entries 成员
  （GcHeader 原子化后含头对象不可拷贝/移动）。
- **验收**：全套两轮 901/910（9 个上游审计既有失败不变），缓存加载轮一致。
- **性能**（Apple M4，数据见 docs/agents/baselines.md 2026-09-18 节）：引用计数密集行
  +13~30%（list_append_pop 695→788、dict_get_set 911→1036、gc_throughput 127→168）——
  原子 refcount 的既定代价；后续阶段去除 refcount（纯 mark-sweep）时回收该开销。
- **未含（后续阶段）**：CoroCompletionHub/BlockingWorkQueue/stdout 串行化状态等交付
  路径单例的亲和性改造；upvalue/closure 的独立引用计数（当前 VM 线程专用，见
  vm.h upvalue refcount）；tempRoots_/gcDisable 线程局部化。

---

## 6. S2-S5 交付记录（2026-09-19，M:N 并行运行时落地）

**环境变量**：`AL_CO_MN`（默认 1，0 = 回退旧路径）；`AL_CO_MAXPROCS`（默认 1 = 主线程
内联协作式调度，与历史语义逐点一致；>1 = 并行调度器）。

**架构**（按 design/co_mn_parallel_runtime.md §1 影响面逐项落地）：
- **执行器提取**：解释器全量执行状态（frameStack_/frame_/ip_/upvalues/异常栈/
  内联缓存/时间片状态/JIT 热路径缓存）抽入 `VMExec`，经线程绑定访问（`E()`，
  thread_local 指针）。协程 HeapFrame 本就自包含，切片交换即线程级上下文切换。
- **调度器**：`CoroScheduler`（互斥 + 条件变量 + FIFO）。主线程 = 协调者（事件循环、
  I/O 完成回调、补充执行）+ worker 0；N-1 个 worker 从队列拉取协程执行切片。
  所有权标记（`HeapFrame::schedOwned`，spawn 时定死）区分调度器协程与主线程私有
  协程（mainCoro/退出处理临时协程），杜绝双执行。
- **GC safepoint**：分配阈值触发全局停点请求；所有执行线程在协程边界进入屏障，
  最后到达者执行 mark-sweep（堆静止、原生线程释放经 sweeping 门延迟合并、
  原生分配靠 marked=true 保护）。根集合扩展：worker 执行器、调度器队列、
  channel/mutex/waitGroup/coScope 等待者与生成器挂起帧（顺带修复单线程模式
  下这些载荷从未被追踪的根覆盖空洞）。
- **可见性协议**：协程完成发布经 FinishCoro 的互斥量交接（观察者 acquire 后读
  result）；模块级变量经模块命名空间属性同步（worker 的 InstStoreGlobal 写
  attrs，主协程在 slice 边界与等待点刷新；extern 经 upvalue cell 直写属主帧）。
- **原语线程安全**：channel/mutex/waitGroup/coScope 各自加锁（停车路径返回时
  释放锁，恢复时重入）；atomic 映射 `std::atomic<int64_t>`；并行 stdout 走
  互斥 + 阻塞重试（禁用停车簿记）；native 调用粗粒度串行（递归锁，共享 API
  结构的每调用字段）；stdin 消费限主协程。
- **完成回调集中制**：I/O 完成回调与事件循环保持主线程单线程制（不触碰堆的
  并发写路径）；worker 唤醒主协程经 readyQueue_ + 事件循环 post/25ms 有界
  重查定时器。

**验证**：
- 默认模式（N=1）：全套 911 项 910 过（唯一失败 gc/mem_suite = 上游既有问题，
  在纯上游 3f1153d1 上同样复现，与本专项无关）。
- 并行模式（N=2/4）：新增 `tests/coroutine/test_co_mn_parallel.al`（mutex 仲裁、
  atomic 精确求和、channel 跨线程 FIFO、coScope fail-fast、并行计算、模块变量
  可见性）+ 既有协程测试（channel/cancel/waitgroup/generator/slice fairness/
  mutex/panic recover）全过；`AL_CO_MN=0` 与 N=1 的回归等价由全套测试保证。
- SPEC §13.14 新增并行模式语义边界文档；§24.7 环境变量表更新。

**已解决（原已知限制，随本轮修复关闭）**：
- 协作式交错时序钉死的 SPEC/协程测试已完成环境分支改造（state/yield_spec/
  wait_any/combinators 家族），N=1/N=2 双绿。
- worker 上嵌套 `.result` 的 Slot 撕裂已修复：MnParkForResult 保留外层
  native 等待槽 + pc 回卷，RunCoroUntilDone assist 循环恢复嵌套泵语义。
- 原生调用 per-thread api 克隆消除会话状态分裂（http.serve 重绑定 +
  SpawnFunctionCoro 走调度器）。
- work-stealing（S5）：per-executor 本地队列 + lastRunner 亲和 + 轮转窃取
  + 61-tick 全局优先（Go 技巧）。

**已知限制（并行模式，记录为后续专项）**：
- [已修复] safepoint 屏障计数跨轮泄漏 + 收集期间再入并发收集（watchdog
  worker 栈实证 mark 死循环）：MnEnterSafepointIfRequested 改为按轮重入 +
  collecting 门闩 + 每轮计数复位。
- [已修复] 同步载荷 mark 的全堆遍历在阈值驱动 GC 下二次方放大（ASan 下
  mark 30 秒+拖死整个屏障）：改为创建时注册表（RegisterSyncPayload），
  mark 只扫登记表。
- [已修复] 三类并行生命周期竞态（ASan 实证）：并行方法名缓存共享
  FlatHashMap 并发 Rehash 堆损坏（改 per-exec）；FinishCoro 在观察者读取
  fault 前释放子协程（观察者注册时 pin、读取后释放）；coScope run() 丢弃
  创建引用但保留裸指针（scope 持有引用，析构释放）。
- [进行中] test_coro_reuse（AL_GC_THRESHOLD=500）并行下仍间歇挂起，最新
  dump：主线程在 RunCoroUntilDone 事件循环 timed-wait 反复醒检查，worker 1
  阻塞在 CoroScheduler::Enqueue 的 sched_->mu 上，其余 worker 空闲——
  sched_->mu 被一个不在 dump 覆盖内的线程持有（疑似 libhv/HTTP pool 线程
  在 CoroUnblock/WakeResultWaiters 路径持锁深入）。修复方向：watchdog dump
  增加 mnThreads_ 之外的线程枚举，或审计 pool/libhv 线程在持 sched_->mu
  时的阻塞点。
- [已修复] test_coro_reuse（AL_GC_THRESHOLD=500）并行间歇挂起：stdout
  所有权无锁 double-take + park 注册表 swap-out 丢部分排空写者 + waiter
  nullptr 唤醒被 foreign-wait 拒绝三重竞态叠加（见下方 stdout 条目）。
- http.server 重设计后遗留：test_http_stream / post_streaming_family 在
  批量顺序跑时偶发失败但单独运行通过（疑似前序用例端口 TIME_WAIT/负载
  时序），需复跑确认。
- [已修复] os.popen 与并行子进程 stdout 交互挂起：子进程 stdout 所有权为
  无锁 check-then-store，两 worker 同毫秒均观察到空闲流并双双持有（表现为
  64KB 重复段 + 对应 64KB 跳过段）；writability 回调的 swap-out 快照丢失
  mid-drain 停车写者（快照后列表永久为空 -> snapshot=0 死循环）；waiter
  唤醒传 nullptr 被按 foreign-wait 拒绝（pending 非空）。修复：CAS 所有权
  获取 + 条件释放 + 非破坏性快照 + 按 waiter 自身 pending 上下文唤醒 +
  stdout watcher 懒注册/空闲注销（终端 fd1 恒可写，常驻监视会打满轮询）。
- [已修复] freeloop 死键：readRaw 停车路径 stdinBlockedCoros_ 无锁 push
  与回调 swap 并发丢注册 + worker 线程直接 WatchFd 改主循环 fd 集。修复：
  push 全部走 stdinMutex_（AddStdinBlockedCoro），watcher 注册 post 到主
  循环。同批修 stdin GC 根遍历改非破坏性 Copy。
- [已修复] 跨线程容器对象同一性撕裂：List/Dict/Set 无内部锁，freeloop
  keybus 共享字典在 M:N 下同键两线程解析出不同 list 对象。修复：容器操作
  统一递归锁（仅并行运行时启用）。另补 3 个 M:N 看护用例（共享容器同一
  性/channel 交接/atomic 计数）。
- 默认（硬件核数并行）下约 6 个时序敏感用例 flaky（两轮失败集不固定）：
  stdin 状态轮询、stdout 停车家族、waitgroup 唤醒引用计数、coro_reuse、
  native_iterator。共同特征是并行唤醒时序依赖，需逐个专项定位（部分可能
  为测试断言需并行化改造而非运行时缺陷）。相关 2 个用例以 .env 钉 N=1 待修。
  （stdout 停车家族与 coro_reuse 的主因已修，见上；Release 构建全套
  959/959 通过。注意诊断时勿混用 ASan/Debug 与 Release 二进制的计时。）
- freeloop 守护套件残余：S2/S47/S8 退出时序偶发、S63 一次 Abort trap 6
  （SIGABRT，stderr 为空，疑似 worker 线程未捕获 C++ 异常），需专门会话
  定位。已布防：abort 取证处理器（std::set_terminate + SIGABRT/SIGSEGV/
  SIGBUS 打印活跃异常 + 原生栈，见 lang/cli/main.cc InstallAbortForensics）、
  调度压力模式（AL_CO_SCHED_STRESS=on，slice 缩短 + 强制 worker 交接）、
  TSan 构建选项（build.sh -T）、M:N 调试手册（docs/agents/co_mn_debugging.md）。
- [进行中] worker 楔死（writer 消失的真因，COROTRACE + sample 实证）：
  AL_CO_TRACE 追踪显示 writer 的最后事件是 `worker-run state=1` 而
  **无 slice-end**——worker 线程进入 RunCoroSlice 后永不返回；sample 抓楔
  死现场：该 worker 1719/1719 样本停在 InstNewObject 尾部（Slot 析构类型
  分派内联区，vmaddr 0x1001150ec）单条 ALU 指令上，纯用户态、无 syscall、
  无 LDXR/STXR、无后向分支——同址停针指向更深机制（页重试/内存失效/编
  译器内联歧义），atos 单帧符号化在此有歧义（相邻 InstLoadAttr 标签）。主
  协程之后在 sleep 唤醒循环里永久空转（staged wake 反复入队无人消费），
  n 冻结即楔死时刻；exit(1) teardown 挂（MnShutdownWorkers join 楔死线
  程）。AL_JIT=0 8/8 干净 + 双跑 CAS 修复后仍复现 -> 独立于 double-run。
  下步：ASan 下 lldb attach 楔死线程取完整寄存器与循环上下文；检查
  InstNewObject 内联的 slot 析构是否触 GC 释放/页失效路径。复现：
  AL_CO_MN_CHAOS=on tests/coroutine/test_co_mn_jit_slice_stall.al。
- [进行中] channel recv 唤醒丢失（主协程停车类）：9 协程嵌套 spawn +
  缓冲 channel（64）+ 主协程 recv 循环，15s 内仅完成 ~110/180——6 个
  sender 停在 send（缓冲满）而主协程停在 recv，期间 VM 日志零活动（非忙
  等）。怀疑：sender 的 rendezvous CoroUnblock 落在主协程 park 窗口内时
  deferredWake 置位，但主线程 park 路径的冲刷缺失（worker 路径有）。复现：
  AL_CO_MN_CHAOS=on 跑 tests/coroutine/test_co_mn_spawn_chain.al 与
  test_co_mn_chaos.al（后者同场触发 PushLangSlotScope 集合膨胀二次缺陷：
  某次原生调用的 thread-local 转换集合拷贝耗 25s+，见 sample 栈
  InstCallMethod -> PushLangSlotScope -> __hash_table 拷贝）。
- [进行中] 双跑（double-run）守卫实证，升级为独立缺陷：spawn_chain 在
  ASan 下稳定触发 `RunCoroSlice: double-run detected hf id=1 state=1
  (READY) stack=0 depth=1`（vm.cc:18872 守卫按设计拦截；Release 同路径
  SEGV）。取证栈（abort forensics 首战）表明第二 runner 在主线程
  RunCoroUntilDone 内。已加一道加固：RunCoroUntilDone 的 readyQueue_ 泵
  （原 19953）运行前在 sched_->mu 下做 READY/SUSPENDED->RUNNING 认领翻转
  （防 staged-wake 合并与 scheduler 双队列同时持有）；守卫仍触发 => 泵外
  存在第二个无认领路径（疑点：RunCoroUntilDone 主循环对 join 目标/早期唤
  醒的运行分支，或 pendingWakes 与 sched_ 双队列同载一个协程）。上游
  a74f1996/e2673297/ed7d5b2b（lost wakeups / parking registry）与此相关
  但未闭合。下步：给 RunCoroUntilDone 全部 RunCoroSlice 调用点审计认领
  覆盖，或 hf->state 原子化后用 CAS(WAITING->READY) 做唯一唤醒入口。

## 8. 攻坚收口（2026-09-23，lldb/jit-dump/插桩实证）

### 8.1 worker 楔死 —— 根因解决（JIT 毒化 trace）

此前"InstNewObject 尾部单指令停针"是 sample 的**最近符号误归因**：lldb 现场
attach 楔死进程，worker 的 PC 实际落在 **rwx JIT 代码区**（memory region
0x102e00000-0x102e04000），无符号、无帧指针（回溯直接跳到 MnWorkerLoop）。
反汇编揭示编译产物是**无退出条件的死循环**：`load j → +1 → 溢出守卫 →
store → b 回边`，`j < 2000` 的比较整体缺失。

--jit-dump 抓到两种毒化 IR（smoking gun）：
1. 单节点 `[JUMP pc=25]`（startPc=22），编译产物 `b self`——自我死循环；
2. `[GUARD_TYPE, LOAD, CONST 1, ADD, STORE, JUMP]`——无 GUARD_CMP。

成毒机制：录制打开期间，同键已编译 trace 被原生执行（不经过解释器，条件
指令未录制），side-exit 回到循环中部后录制继续，闭合时捕获缺条件 trace 并
FlatHashMap::Insert 覆盖缓存 → 下次进入即无限自转。stress 切片 + 协程迁移
放大了窗口（~50% 复现率）。

修复（5687be35）：闭包必须含 IR_GUARD_CMP（所有可 trace 的循环条件都会产
生）；录制绑定发起协程（RecordInstruction 校验 currentCoro_，跨协程即
abort）；环境性 abort 只重置热计数器不封禁循环头，untraceable 封禁保留给
形状性不健全。验证：jit_slice_stall stress 下 5/5 PASS（修复前 ~50% 楔死）。

### 8.2 chaos 挂死 —— 两个叠加缺陷解决

1. **CallMethod 不分发裸 SlotException**：内部错误到达 .al catch 时绑定
   的是裸异常槽位，catch 内 `e.toString()` 抛 TypeError **替换**原错误 →
   worker 在 waitGroup.done() 之前死亡 → wg 永不归零 → 主协程无声挂死
   （未观察 fault 的延迟上报设计把"应有报错"变成了"无超时的挂"）。修复：
   CallMethod 增加 SlotException 分支（toString 按 VM 既有异常字符串化格
   式）。此缺陷 N:1 同样存在（最小复现 exc_tostring.al）。
2. **测试违反 SPEC**：drill 直接 `throw RuntimeError(...)`——SPEC 18 明文
   异常子类仅由 VM/模块内部抛出，用户用 Exception/裸值；NameError 是正确
   行为。测试改用 Exception；同时删掉使用未记录属性 `w.faulted` 的空操作
   循环（句柄面是 .result/.wait/.done/.state）。
   另修复：PushLangSlotScope 拷贝→移动（25s+ 停顿）；解释器主循环补上
   sliceDeadlineHit_ 置位点（原为死代码，hybrid deadline 设计从未生效）。
验证：chaos stress 下 5/5 PASS；全套件 970/970；基准无回归。

### 8.3 spawn_chain 停摆 —— 未闭合，证据已就位

现状：stress 下 bumped 冻结 ~100-150/180。插桩实证排除项：无 pop-drop、
无 claim-fail、无 staged 泄漏、channel 握手（handoff/refill/rendezvous）
节拍正常、所有协程的 slice 开始/结束配对（"worker-run 无 slice-end"曾是
打点门控假象——旧代码只对 id=2 打 slice-end）。已修的 sender 饥饿
（recv 先排空缓冲 → parked sender 饿死）只是伴生缺陷，FIFO 保序的缓冲回
填修复正确但未消除主停摆。当前主嫌疑：主协程（owned=0，主线程专属）的
唤醒链路——pendingWakes 暂存 + event-loop kick 的实际延迟/丢失，以及
coordinator 助跑（RunCoroUntilDone worker-caller 分支）对 12-inst slice
的每值多次换栈成本。已布插桩（COROTRACE 门控，零开销）：kick-eventloop/
kick-SKIPPED、post-slice、pop-drop/claim-fail、blown-0inst、wg-done/wg-
wake、loadglobal-miss（含 attrs ForEach 名字转储）、channel 全路径。下步：
用 sc_trace 时间戳对测主协程 park→run 延迟分布；审计 PopFor 本地队列
亲和（lastRunner 归队）在 stress 强制迁移下的公平性；`tick % 61` 全局队
列优先窗口对饿死协程的作用。

### 8.4 诊断方法论沉淀（本次会话新增教训）

- sample 的"最近符号"归因对 JIT 区间完全误导——楔死现场必须 lldb 取 PC +
  memory region 判定归属。
- `--jit-dump` 是 JIT 缺陷的首选实证：IR 与机器码并排，可直接发现"IR 有
  GUARD_CMP、机器码无比较"类编译器/录制器分歧。
- 打点本身有盲区（旧 slice-end 只对 id=2 打点）会制造"协程蒸发"假象；
  加插桩前先审计既有打点的覆盖完整性。
- COROTRACE 门控的新增打点（零开销）随修复提交，供下会话直接续用。

### 8.5 pc 断裂毒化 trace（第三形状，已修）与主协程双跑（已修，上游 f92d8e24）

**第三形状（已修，a6c135a6 + b63359b8）**：lldb 抓到编译循环"条件在、自增
失"——stress 下 slice 边界把绑定协程迁去别的 worker 又迁回，期间在别处执
行的指令未被录制，闭合时 pc 流出现缺口，GUARD_CMP 闭包门（只查条件节点）
放行了拼接 trace。修复：RecordInstruction 校验录制流 pc 连续性（顺序推进、
yield 回卷同 pc 重派发、录制器跟随的 taken-branch 目标合法，其余 abort 不
封禁）。jit_stall 8/8 CHAOS、12/12 CHAOS+STRESS。

**主协程双跑（已修，上游 f92d8e24 "RunCoroSlice entry CAS the single
ownership boundary"）**：根因为所有权认领分散在多处（worker pop 的 CAS、
MnPullIfQueued 的 ClaimPulledCoro、waitAny 泵锁内预认领、assist 循环的
MnClaimUnqueuedCoro），重复队列条目让两个 runner 各自通过检查进入
RunCoroSlice，第二个 runner 换入空 hf->stack 对着残留 stackDepth 派发 →
双栈损坏。修复采用单一所有权边界：所有 runner 只经 RunCoroSlice 入口的
READY/SUSPENDED→RUNNING CAS 到达协程栈（同线程嵌套重入以 currentCoro_
身份豁免）；pop/pull 退化为纯队列操作（新增纯查询 MnCoroUnqueued）；
CoroUnblock/CoroForceWake 以 CAS 为唯一唤醒入口；DONE 路径清零 stackDepth
保持 (stack, depth) 自洽。回归修复：入口认领在栈交换前发布 RUNNING，而
SyncModuleRootFromAttrs 以 state==RUNNING 推断帧位置导致 slice-start 刷新
被静默跳过——加显式 liveInExecutor 参数由调用方声明帧位置。spawn_chain
恢复 always-on 前提下的全套验证见 8.6。
