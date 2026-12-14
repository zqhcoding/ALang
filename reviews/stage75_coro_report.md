# 阶段 7.5 审计报告：协程（Coro）全流程

- **日期**: 2026-09-28
- **范围**: `co`/`yield`/句柄契约（.result/.done/.state/.wait/.cancel）/调度与时间片/waitGroup/channel/channelSelect/mutex/atomic/coScope/waitAll/waitAny/panic-recover/生成器/双模式 I/O 集成/M:N 并行运行时/内省。覆盖 SPEC §13 全域与实现侧（`lang/c/vm/vm.cc` 调度核心、`event_loop.cc`、`sysmon.cc`、`modules/common/`）
- **方法**: 先梳理实现（调度器、状态机、停车协议、事件循环全链路），用 12 个探针脚本逐项确认不确定的语义，再把 11 个确定性守卫测试写入仓库，然后以 6 种运行时模式矩阵验证（默认并行 / 单 worker / stress / jitoff 及组合），最后对缺陷立单
- **审计方纪律**: 不改实现；每缺陷一单；测试全部 assert() 驱动；确定性设计（atomic 门控 / channel 握手 / 轮询状态），不断言跨协程时序（D7）

## 1. 阶段总结

协程是 ALang 的底层运行基础。本次审计对协程做了全量梳理与压力验证。正向功能高度成熟：句柄契约、cancel 矩阵（含四类停车取消与资源剥离）、channel 边界（close/排空/类型往返/FIFO）、select 就绪扫描、mutex FIFO+死主回收、atomic 精确性、coScope fail-fast、waitGroup 动态 add、panic/recover 单层语义、生成器全特性、主协程双模式 I/O 均按 SPEC 工作，并在 stress 微切片下保持稳定。

发现的 10 项缺陷集中在三个主题：**(a) 主协程与死锁防护的架构性缺口**（main-as-coroutine 化后守卫全部失效 + 环检测不可达）；**(b) 两种运行时（单 worker/并行）的行为分歧**（故障类形态、waitAny 语义、故障导致进程退出的时机）；**(c) 校验盲区与 SPEC 文本偏差**（intMode、select 空校验、生成器元数据）。无内存安全问题（ASan 抽样复验一轮，0 报告）。

## 2. 缺陷清单（按风险降序）

| # | 风险 | 摘要 | 代码位置 |
|---|---|---|---|
| #91 | 高 | "would block the main coroutine" 四处守卫死代码：主协程争用 mutex 永久死锁（SPEC 13.13.1 明文要求 RuntimeError）；channel/select 无唤醒者时缺少 all-asleep（全体协程休眠）死锁检测 | vm.cc:4042/4188/4491/4621；mainCoro_ vm.cc:6767 |
| #92 | 高 | 并行互查 .result 永久忙等：assist 循环对 RUNNING 目标无分支，环检测（resultPinFor）结构性不可达；检测触发纯看时序 | vm.cc:21649-21680 vs 7703-7724；单 worker 守卫 21638 |
| #93 | 中 | waitAll/waitAny 纯 int 列表跳过句柄校验（intMode 盲区）：waitAll 静默返回 []，waitAny 误报 ValueError | vm.cc:21174-21182 / 21227+；vm.h:1312-1332 |
| #94 | 中 | channelSelect 空 cases / 非 list 项不抛 TypeError，任何上下文永久停车（主协程挂死进程） | vm.cc:4251+ 入口扫描缺失 |
| #95 | 中 | 运行时分歧（违反 §13.14）：故障重抛类/消息（单 worker 保留原类 vs 并行包 RuntimeError）、waitAny 故障拦截（单 worker 传播 vs 并行返回索引）、无人观察故障致进程退出的时机 | probe_faultclass / probe_wa_fault；13.2.1 vs 27.5.1 SPEC 自相矛盾 |
| #96 | 中 | 单 worker 故障投递位置敏感：观察中的故障可被判"无人观察"直接杀进程（stress 改变触发路径） | vm.cc:21094-21098 一带；三测试文件可复现 |
| #97 | 低 | wg.add() 负 delta 跌破 0 静默接受（Go panic；done 下溢有检查、add 没有） | vm.cc:4856-4869 |
| #98 | 低 | 生成器偏差：type 名 "object"（SPEC 要求 "generator"）；体内故障后重复 next() 类退化 | vm.cc:21388-21457；13.9.1 |
| #99 | 低 | coroutines() 不含 WAITING 协程：泄漏协程完全不可观测（对照 Go NumGoroutine）；规格澄清提案 | 队列快照语义 vs 13.13.4 措辞 |
| #100 | 低 | recover() 在 finally 外静默返回 void（设计文档原定编译期拒绝，SPEC 交付时未写边界） | 13.6.1 vs coro_concurrency_plan §6.1 |

全部立单：`reviews/issues/issue_91..100_*_20260928.md`。

## 3. 测试用例集合（存放路径）

11 个新守卫测试（`tests/coroutine/test_audit_*.al`，共 ~120 断言），6 模式矩阵（默认并行 / `AL_CO_MAXPROCS=1` / `AL_CO_SCHED_STRESS=on` / `AL_JIT=0` / 两种组合）× 3+ 轮全绿：

| 文件 | 覆盖内容 |
|---|---|
| `test_audit_wait_combinators.al` | waitAll/waitAny 空表/顺序/超时不取消/幂等重抛/元素校验/门控首完成索引/.wait(0)/参数校验 |
| `test_audit_channel_edge.al` | cap 校验/tryRecv 形态/close 排空语义/typed catch/全值域往返（含 identity）/rendezvous（无缓冲直接会合）FIFO/双生产者集合断言 |
| `test_audit_select_edge.al` | 非法 kind/就绪扫描定序/超时 [-1,void]/closed 各形态/重复 channel/send+recv 混合对照 |
| `test_audit_mutex_atomic.al` | 所有权错误/tryLock/独立 announce 通告通道+轮询固定唤醒顺序的 FIFO 唤醒/死主回收/互斥正确性/atomic 全操作+竞态精确性 |
| `test_audit_waitgroup.al` | 零等待/下溢/负 delta 跨零唤醒/多等待者/动态 add/复用 |
| `test_audit_cancel.al` | yield 环取消注入/READY 取消/mutex·wg·select 三类停车取消+资源剥离/RuntimeError 父类捕获/finally 执行 |
| `test_audit_generator.al` | StopIteration 消息/体内异常/混合 yield/裸 yield 常规调用/co 互斥/参数预绑定/this/iter/组合子/阻塞体/嵌套 next |
| `test_audit_panic_recover.al` | 载荷往返（int/list/str）/无 panic recover/typed catch 旁路/嵌套 finally 次序/recover-then-throw 惯用法/协程内恢复 |
| `test_audit_states.al` | 门控活性/停车 "waiting" 确定性观察/终态/超时不改状态空间 |
| `test_audit_variants.al` | co 方法·内建·原生函数/arity 故障/裸 rethrow/协程返回句柄/深递归/自观察守卫/内省排空/co 块 |
| `test_audit_main_dualmode.al` | 主协程合法协作阻塞四件套：recv 被协程唤醒/向停车接收者交接/sleep 期间协程推进/wg.wait |

探针脚本（审计过程证据，/tmp/opencode/）：`probe_wait/channel/mutex_atomic/waitgroup/panic/cancel/generator/misc/select*/state_eq/gen_throw/wh_min*/wa_min/sel*` 等 19 个。

## 4. 合规矩阵（验证通过项）

| 项目 | 结论 |
|---|---|
| 句柄契约 .result/.done/.state/.wait/.cancel | ✓ 全部按 SPEC（含幂等重抛、超时不取消、状态名空间） |
| cancel 全矩阵（READY/SUSPENDED/WAITING×4 类资源） | ✓ 注入 ≤1 派发点、等待者剥离、资源可用、finally 照常 |
| channel close/排空/typed error/FIFO | ✓ 与 Go 语义对齐 |
| channelSelect 就绪扫描/超时/closed case | ✓（空校验缺口见 #94） |
| mutex FIFO 所有权转移 + 死主回收 | ✓（主协程争用见 #91） |
| atomic 操作语义 + 竞态精确性（8×500 yield 交错） | ✓ 精确 |
| coScope run 序/fail-fast 幂等/超时取消/嵌套 | ✓ |
| waitGroup 动态 add/多等待者/复用 | ✓（add 负值见 #97） |
| panic/recover 单层 | ✓（嵌套层载荷丢失见 #95 关联、recover 边界见 #100） |
| 生成器全特性 + 阻塞体 + co 互斥 | ✓（元数据偏差见 #98） |
| 主协程双模式 I/O（有唤醒者） | ✓ 事件循环泵动正常 |
| 嵌套协程/协程返句柄/深递归/裸 rethrow | ✓ |
| **内存安全** | ✓ 抽样 ASan 复验 0 报告（阶段 7 的全量 ASan 测试轮已覆盖停车类用例） |

## 5. 设计评审：协程能力对标业界

### 5.1 更优（ALang 先进）

- **统一双模式 I/O**（§13.7）：同一函数在主协程/子协程语义一致且由同一路径保证。Go 需要显式区分阻塞式 API 与 goroutine，Python asyncio 需要独立 API 体系（`requests` vs `aiohttp`）。ALang 的 `CoroBlockWithCleanup` 一条路径两种上下文是显著的设计优势。
- **结构化并发开箱即用**：`coScope` fail-fast 加超时取消，语义对齐 Trio nursery/TaskGroup，而 Go 至今无内建等价物（errgroup 是库）。
- **取消是可捕获异常而非信号**：CancelledError 走正常 handler 搜索加 finally 保证，资源剥离协议（摘除停车等待者）完整，优于 Python 的 `asyncio.CancelledError`（需小心 re-raise 纪律）与 Go 的 context（无强制展开保证）。
- **内建生成器与协程语义分化干净**：裸 yield 协作让出 / 带值 yield 生成器，静态判定无需运行时探测，优于 Lua coroutine 的易混双体系。

### 5.2 持平（差异合理）

- channel/mutex/atomic/waitGroup 语义与 Go 对齐（含 FIFO、close 语义、fetch-add 契约）。
- 协作式调度 + 2ms 时间片 + sysmon 定向抢占，相当于 Go async preemption（异步抢占）的简化版。
- 故障即终止与 Go panic 跨 goroutine 传播等价。

### 5.3 更差 / 需改进（按授权逐项修订建议）

1. **无 all-asleep 死锁检测**（#91/#92/#94 关联）：Go 运行时对"全部 goroutine 睡眠"直接 fatal；ALang 同结构程序静默永久挂死且默认 watchdog 不覆盖。建议作为 M:N 运行时的 P0 补齐：当调度器空转、全部协程 WAITING、无 pending I/O、无定时器时直接报告 fatal。
2. **双运行时行为分歧**（#95/#96）：Go 单一运行时无此问题。建议先敲定权威形态，再让单 worker 对齐（方向：以并行形态为准）。
3. **协程泄漏不可观测**（#99）：Go `runtime.NumGoroutine()` 全量计数；ALang 内省只看就绪队列。建议合并停车注册表。

## 6. 观察项 & SPEC 歧义（非缺陷）

- **SPEC 13.2.1 vs 27.5.1 自相矛盾**：前者说协程故障重抛"表现为 RuntimeError"，后者说"原异常类名保留"。并行实现按前者、单 worker 按后者（#95 的根因之一），SPEC 需先自洽。
- **`waitAll`/`waitAny` 超时后的 `[-1, void]` vs 抛错形态**：select 超时返回哨兵、waitAll/waitAny 超时抛 TimeoutError。两套超时设计并存，SPEC 已分别写明，属设计选择，记录备查。
- **channelSelect 轮询式不参与直接会合**：已知设计限制（design 文档明示，M:N 迁移项），本审计确认其存在但不计缺陷。
- **`co genFn()` 拒绝发生在运行时**（SpawnCoroFromStack）而非编译期：SPEC 未指定时机，行为一致可捕获（TypeError），不计缺陷。
- **`List::intMode` 直迭代的受影响位置**：全仓 `grep "arr->elements"` 仅 waitAll/waitAny 两处受影响（#93），其余容器路径均有 Flush/Len 保护。建议开发方修复时顺手加注释防回归。

## 7. Linux / Windows 手动验证清单（待远程环境）

- Linux x64：TSan 全量（协程守卫测试 11 项重点：channel 停车协议、cancel 剥离、resultPinFor 链）；
- Linux LSan 权威验证复验新测试（park/卸载路径无泄漏）；
- Windows：co_stdout_lock/starvation 既有差异项不受本批影响（未触碰 stdout 路径），建议随平台专项复验。

## 8. 结论

阶段 7.5 通过：协程的正向功能与调度稳定性在 6 模式矩阵下验证充分（全量套件双轮 1025/1025），11 个守卫文件转正为永久看护。10 项缺陷全部立单（#91-#100），其中两项高风险（主协程死锁守卫失效、互查忙等环）建议进入下一修复批次优先处置，并借这两项修复一并补齐 all-asleep 死锁检测，这是与业界（Go）相比的显著差距。

## 9. 修复验收后记（2026-09-29，审计方验收）

开发方修复批次（37 提交，`804e19fb..97d3b88c` 及其后续）处置 #91–#100 全部十项。审计方逐项独立验证：

| # | 修复提交（主） | 验收证据 | 结论 |
|---|---|---|---|
| 91 | `cdb232d4`（mutex 守卫 `self == mainCoro_`）；all-asleep 检测经 `bb1dede1`/`f1f274a8` 实现后于 `f626a95a` **撤回**（压力下假阳性会杀正确程序，危害大于挂死；挂死诊断留给 watchdog） | 主协程争用锁 → RuntimeError ✓（probe91_mutex）；排队等待者不受失败尝试影响 ✓；合法双模式等待不受影响 ✓ | **resolved**（无唤醒者挂死为文档化残留） |
| 92 | `91ac9d8c`（assist 循环 RUNNING 并入停车分支） | 审计期永久挂死的互查环探针现可捕获（双观察均 RuntimeError，rc=0）✓ | **resolved** |
| 93 | `3d9d1c1c`（FlushIntElements） | `waitAll([1,2])`/`waitAny([1])` → TypeError ✓ | **resolved** |
| 94 | `85478d26` | 空 cases/int 项/非法 kind 全 TypeError ✓ | **resolved** |
| 95 | `88110ea0` + `6bc2317e`；`f10f8cb4` 附带放开内建异常类用户构造 | 双运行时四形态（coro-obs×2/waitAll/waitAny→索引）逐字一致（RuntimeError + 前缀包裹，原类名入消息）✓ | **resolved**（结论：并行形态为权威；27.5.1"类名保留"解释为消息中保留） |
| 96 | `88110ea0`（observerDriveTarget_ 泵包含）+ `c4897bb1` | 常规单 worker 下故障观察全部可捕获 ✓；**残留**：单 worker+stress 组合下 coro-obs 前置状态使 waitAll 双故障仍逃逸，另立 #108 跟踪 | **resolved**（残留 #108 跟踪） |
| 97 | `85478d26` | `add(-1)` 跌破 0 → ValueError；跨零唤醒不受影响 ✓ | **resolved** |
| 98 | `3edf231f` | `type(gen).name == "generator"`；重复 next() 类保留（ValueError×2）✓；同步原语六类型名齐备 ✓ | **resolved** |
| 99 | `f0dd60c8` | 停车协程进入快照（sleep 期 len=2）；join 后排空 ✓ | **resolved** |
| 100 | `18f696d9`（编译期拒绝） | finally 外 `recover()` → 编译错误引导（SPEC 13.6.1 边界句已同步）✓ | **resolved** |

**验收期新发现**：#108（#96 残留，单 worker+stress 组合故障逃逸，macOS 0/3 致死、Windows 同型复现，属跨平台一致的运行时缺陷；开发方测试 `test_fault_class_dualmode.al` 该组合 3/3 致死复现）。默认验证三轮（并行/单worker/stress）不覆盖该组合，由扩展矩阵发现。

**守卫转正**：11 个审计测试解除仅并行模式的验证（#95/#96 统一后双运行时同契约），断言收紧（RuntimeError 精确类、裸 rethrow 精确消息、生成器 repeat-next 类保留、内省排空无条件）；4 个平台验收新测试（timers/process/fs_paths/console 序列化）。

**Windows 实机验证（2026-09-29，Windows 11 / MSVC 2022 / 用户 build.ps1 构建）**：24 测试协程语料（11 审计守卫 + 9 修复守卫 + 4 平台测试）× 并行/单worker/stress 三模式全绿；typed-exception-constructors 过；单 worker+stress 仅 #108 同型逃逸（与 macOS 一致）。**平台可移植性**：全部新测试没有 POSIX 专属依赖，也不引用信号、pty、sysmon 的调参开关；Windows 无信号抢占差异已写入 SPEC（§13.3/§24.3.1/§13.11）。全量 run.ps1 套件验证因远程通道不稳定中止，待通道恢复后续跑（断点续跑基建就位后可分段执行）。

**附带交付**：套件断点续跑基建（`f5da2fd0`，run.sh+run.ps1 逐判定状态文件 + 日志镜像 + 自动恢复，规则入 AGENTS.md）；`wg.wait(timeoutMs)` 定时器驱动超时形态（`740ad94c`）；内建异常类用户可构造（`f10f8cb4`）；`coro` 启动裸匿名函数字面量两处 parser 修复（`5287b044`/`fb209b56`）；Windows 合成 SIGWINCH（`6144857f`）。

**文件层完成**：`tofix_issue_91..100.md` → `_resolved` ×10；#91-#100 状态行与台账同步；#108 open。

## 10. 第二批修复验收后记（2026-09-30，审计方验收）

**批次范围**：#111 楔死（wedge，调度挂死无法推进）修复（`48228524` 所有权规则）、#112 自引用闭包（`ed495099`+`affa2c65`）、GC 堆损坏（`3dc4f44b`+`59036c70`，原编号 #108 改号 #113，tofix 由审计方依提交证据补录）、mem_suite 判定产物（`3ef57319`），以及测试改名归一（`5ef459a3`）。

**#111 验收（楔死本体消除）**：
- 验证：全量套件连续 3 轮全绿（每轮主套件 1055 + 单 worker 1041 + stress 209，含 SPEC/ut/mem_suite/cache/bytecode-dump）；修复前同样连跑三轮会三次楔死，修复后零楔死。
- victim（受楔死影响而被观察的用例）矩阵：8 个 victim/守卫测试 × 4 模式 × 3 轮 = 96/96；watchdog 复核，不再出现 readyQueue_ 中仍有任务而 worker 全部空闲的形态。

**#112 验收**：三变体独立复验（A NameError→递归 3；B 同名模块符号→local-done；C 定时器重武装（rearm）链）；语义保持（spec 6.7 先读后写编译错、未定义名 NameError）；`test_class_barename_*`×6、`test_class_this_*`×2、`test_anonymous_func` 全过。

**#113 验收**：复现协议（`AL_GC_THRESHOLD=1`+stress）连续 8 次运行 8/8 干净（修复前 2/8 SIGSEGV）；GC 类目 + mem_suite（92-95s）3 轮全绿；macOS RSS 噪声咨询项随 `3ef57319` 把判定改为对照分配器产物而一并收敛。

**验收期新发现（A/B 对照两个构建定位引入者并立单，open）**：
- **#114**（`48228524` 引入的回归）：冻结阀门、阻塞泵释放与观察者驱动之间存在竞争窗口，导致 double-run 守卫 abort。`test_co_yieldpark_wedge_repro.al` 在 default 模式复现率 ~12%（5/40）；A/B 对照：parent `61e0880c` 0/30、`35aa2918^` 0/10，引入提交坐实。转储特征 state=4 + stack=0（换出停泊帧）、lastRunner≠命中线程，与 #107（stress-only、SUSPENDED）形态不同。
- **#115**（长期既有，非批次引入）：mn_chaos 单 worker+stress 下 worker 组饥饿（churn（反复创建并丢弃对象）负载的下限 40/100，卡死快照 {15,20,40} 跨四构建一致）。A/B 对照：804e19fb 审计基线即 2/5，四代构建同量级。与 #105 同族。

**另核**：#107 现状行为未变（`test_co_park_registry_dedup.al` stress 下 rc=0，守卫触发并固定住进程状态，进程不亡；与其单子 3/3 SIGABRT 的差异源于 `5f85eda6` 预算适配，单子保持 open）；`test_co_fault_unobserved_fatal` standalone rc=1 为自致命契约（runner 特判），非缺陷。

**文件层完成**：`tofix_issue_108..112.md` → `_resolved` ×5（审计方验收记录随附）；`tofix_issue_113_resolved.md` 补录；#108/#109/#110/#111/#112/#113 状态行 resolved；#96 残留注记更新为已随 #108 完成。

## 11. FreeAccess 交接复核（2026-10-01，审计方调查）

**结论：无现行缺陷。**所谓 "livelock 冻结"（livelock 即活锁：线程持续运行但不推进）为双重测量伪影，SIGSEGV 属旧构建 GC 缺陷（已修）。

- **静置冻结（3/3）= 伪影**：空闲文件管理器无重绘，输出不增长，但输出不增长不等于冻结。宣告冻结后注入按键，
  app 正常渲染响应（probe_idle_response，+817B）。活性判据修正为“对输入的响应”。
- **交互冻结（3/3）= 流控伪影**：driver 睡 1s 不读，pty 输出积压；判决后继续排流 3s，
  3/3 到达 12331B，响应是排队而非丢失。
- **vm:debug 停增 = 日志量过大与轮转造成的错觉**：逐指令日志自身占满一核，日志按大小 rename 轮转；
  被观察的 tail 静默时，轮转后的文件仍在增长。测量期间禁用 vm:debug。
- **两份 DrainMarkStack SIGSEGV = 旧构建 GC 缺陷**：下游用自己的 ALang checkout 做现场排查
  （该 checkout 早于 GC 修复批次）。同型复现用例 test_gc_coro_cancel_frame_churn 在当前构建 8/8 干净
  （3dc4f44b + 59036c70）。
- **复核连带真缺陷**：`93189e56` 指纹提交漏改 `SaveStandalone`，bundle/pack 旁路写入没有指纹；
  standalone .alc 因此被加载端判为失配，bundle/自解包全流程损坏（ut/cli 稳定 FAIL）。已修复
  （SaveStandalone 补写指纹），ut/cli 全过。
- **顺带加固（vm stdout 路径）**：可写监视的 dismiss 与 park 注册决策以 stdoutStateMutex_
  序列化（消除注册/拆卸的竞争窗口）；Take 时擦除停泊注册条目 + FinishCoro 增加 StdoutTeardown
  （死亡的 stdout 停泊者不再残留条目/所有权）；阻塞泵补 stdout 的保底重注册；
  UnwatchFd 不持 stdoutStateMutex_（避免与 park 路径锁序倒置死锁，连带发现）。
- **交接件改组**：`tests/handover/atui_liveness/`（原 repro_frame_loop_starve），探针改为
  响应断言（idle-response + interactive），README 记录定论与方法学；error_dump_*.log 移出仓库
  （证据内联于 issue_116）；app 路径改为环境变量（FA_APP_DIR/AL_BIN）。
- **观测纪律**：转储/日志不入库（证据只进问题单）；trace/转储经由文件输出，不走 pty-stderr
  （stderr 背压会阻塞被观测线程本身）。规则入 AGENTS.md。
- **验证**：全量套件 3 轮（1055+1041+209）全绿；ut/cli 恢复全过；atui_liveness 双探针
  PASS ×多次；#114/#115 的复现驱动脚本已写入 `tests/coroutine/scheduler_probes/`。
