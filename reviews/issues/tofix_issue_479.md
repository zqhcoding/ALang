# 479 — 并发导入模块时 FrameCodeSane 不加锁读取代码表长度

状态为 tofix。开发方完成修复，待审计方按发现单验收（`reviews/issues/issue_479_concurrent_import_code_table_race_20261213.md`）。

## 根因

代码表 `StableVector<Code> codes_` 的长度是一个普通 `size_t`：追加方在模块导入互斥锁下 `push_back`（先构造元素再 `++size_`），而读取方（`FrameCodeSane` 只是其中之一）在切片路径上不加锁读长度。实际读取点超过一百处（切片起始诊断、属性与方法处理器、异常栈渲染、GC 根遍历等）。另外代码表还有第二个写入方：`EvalOrExec` 在 `lazyCacheMutex_` 下追加 eval 编译产物，与并发 import 的追加之间没有任何公共锁。

## 修复

1. `lang/common/stable_vector.h`：长度改为 `std::atomic<size_t>`，追加方以 release 存储发布新长度（元素构造先于发布），读取方以 acquire 读取；`size()`、`empty()`、`back()`、迭代器 `end()` 与拷贝/移动构造全部随行。`GrowPtrs` 不再释放退役的指针数组（读取方可能仍持有旧数组下标，泄漏量以几何增长为界，可忽略），并在类注释中写明并发契约：变更器仍需外部串行化，读取方可无锁。
2. `lang/c/vm/vm.h` 新增 `codesAppendMutex_`（recursive）：`LoadModuleCodes`（覆盖 import、reload 与 CLI 预载路径）与 `EvalOrExec` 的基址读取加追加循环都在这把锁内，两个写入方串行化。锁序全局统一为 `codesAppendMutex_ → lazyCacheMutex_`（eval 侧先取追加锁再取缓存锁），避免与既有锁序形成环。
3. 新增守卫 `tests/module/test_module_eval_reload_code_append.al`：两个协程并发执行 eval（每轮追加新代码）与 reload（每轮追加整代代码），在 TSan 构建下必须无竞争报告，任何构建下断言两条写入路径结果正确。
4. 2026-12-16 补遗：守卫的 TSan 轮暴露 InternCodeSymbols 自身的竞争——eval 在 lazyCacheMutex_ 下、reload 在导入锁下各跑一份 intern，双方清空重写名字解析每次读取的扁平表。修复：InternCodeSymbols 自取追加锁（recursive，全局锁序不变），并按 `codeInternStamp_` 跳过符号表未增长的代码——可达代码的扁平表在运行期不再被拆除；eval 的符号合并不再重 intern 入口模块（编译侧种子池继续增长，parked-regime 同步路径在单线程下重建）。
5. 2026-12-16 补遗二：补遗 4 中"入口模块不再重 intern"的判断有误，本地全量门抓到回归——`tests/basic/test_eval_complex.al` 的 exec/eval 嵌套用例报 `NameError: not defined symbol: 'nested_val'`。名字解析（FindLoadedName）走 `codes_[frame.code].symbolIndexFlat.Find(internId)`，eval 合并把新全局名写进入口代码的编译侧 `symbolIndex`，但扁平表只有 intern 过程才会重建；合并后无人重建，后续 exec 解析不到新名。parked-regime 同步路径只在值穿越场景触发，覆盖不了普通合并。修复：合并后调用 `InternCodeSymbols(0)`——stamp 判定保证只在符号池真正增长时重建，无新增名的 eval 对入口代码零改动；重建改为增量追加（不再 Clear），并在插入前按目标表整体规模 Reserve——DoInsert 只在桶数组全满时 rehash，预留容量后增长过程只写空槽与既有值，老名字的桶在读者眼中不变。`symInternIds` 的运行期读者全部落在 class 代码（符号池编译期固定，不增长）与错误路径，追加时的 vector 扩容不构成可达读者风险。
6. 2026-12-16 补遗三：同批 TSan 轮还抓到 parser 全局 AST 池的竞争——eval 与 reload 两个编译路径并发时，`gExprPool`/`gStmtPool` 的 `emplace_back` 与 `ClearExprPool` 清空互相踩踏。编译是单线程活动，两个池改为 thread_local（每线程独立，Clear 只清本线程；thread_local 析构与既有退出清理兜底）。同批 Release 验证：全量门（含二进制替换窗口说明）后聚焦 basic/module/jit 双轮 449+203 全通过，test_eval_complex 34/34；TSan 验证：eval-only、reload-only、concurrent_import 10/10、race_family 5/5、eval_complex/eval 10/10 全部无报告。eval+reload 组合守卫在 TSan 构建下暴露约半数 SIGSEGV（DefineFunc 操作数被改写为不可能值，执行方越过已发布长度），二分排除本票全部修复项为根因，已立案 `reviews/issues/issue_486_eval_reload_tsan_definefunc_operand_20261216.md` 跟踪；本票 TSan 验收以该票闭环为准，Release 侧验收不受影响。
7. 2026-12-17 补遗四：上述组合守卫的 SIGSEGV 已由该票闭环——根因是 eval 发布块锁外的操作数重映射范围与并发追加写入方重叠（详见该票根因一节），修复后该守卫在 TSan 构建下连续 20/20 通过，concurrent_import、eval_complex、eval、race_family 各 5/5 无报告。本票的 TSan 验收前置已满足，待审计方复验。
8. 2026-12-17 补遗五：补遗三的池 thread_local 化在 Linux 上引入退出顺序缺陷（静态清理器的析构晚于主线程 thread_local 向量的析构，致命退出路径上遍历已释放缓冲）——已立案 `reviews/issues/issue_494_parser_pool_exit_order_uaf_20261217.md` 并修复：节点释放收归池对象自身析构，静态清理器删除。该缺陷属本票伴随改动的回归，修复记录同批落盘。

## 验收

ThreadSanitizer 构建下（macOS arm64，本地门补丁）：`tests/module/test_module_concurrent_import.al` 10/10、
新守卫 10/10、修复后复验 10/10；`test_co_module_race_family.al` 5/5 无报告。Release 构建的模块类目
聚焦回归与全量门由审计方执行。TSan 下三个取消窗口用例在未改动树上即超时失败（已知时序伪象，
docs/agents/tsan.md），不计入本票。
