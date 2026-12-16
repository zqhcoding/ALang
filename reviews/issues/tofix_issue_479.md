# 479 — 并发导入模块时 FrameCodeSane 不加锁读取代码表长度

状态为 tofix。开发方完成修复，待审计方按发现单验收（`reviews/issues/issue_479_concurrent_import_code_table_race_20261213.md`）。

## 根因

代码表 `StableVector<Code> codes_` 的长度是一个普通 `size_t`：追加方在模块导入互斥锁下 `push_back`（先构造元素再 `++size_`），而读取方（`FrameCodeSane` 只是其中之一）在切片路径上不加锁读长度。实际读取点超过一百处（切片起始诊断、属性与方法处理器、异常栈渲染、GC 根遍历等）。另外代码表还有第二个写入方：`EvalOrExec` 在 `lazyCacheMutex_` 下追加 eval 编译产物，与并发 import 的追加之间没有任何公共锁。

## 修复

1. `lang/common/stable_vector.h`：长度改为 `std::atomic<size_t>`，追加方以 release 存储发布新长度（元素构造先于发布），读取方以 acquire 读取；`size()`、`empty()`、`back()`、迭代器 `end()` 与拷贝/移动构造全部随行。`GrowPtrs` 不再释放退役的指针数组（读取方可能仍持有旧数组下标，泄漏量以几何增长为界，可忽略），并在类注释中写明并发契约：变更器仍需外部串行化，读取方可无锁。
2. `lang/c/vm/vm.h` 新增叶锁 `codesAppendMutex_`：`LoadModuleCodes`（覆盖 import、reload 与 CLI 预载路径）与 `EvalOrExec` 的基址读取加追加循环都在这把锁内，两个写入方串行化。锁只覆盖追加段（InternCodeSymbols 会取 lazyCacheMutex_，必须跑在锁外），不做任何嵌套，避免与既有锁序形成环。
3. 新增守卫 `tests/module/test_module_eval_reload_code_append.al`：两个协程并发执行 eval（每轮追加新代码）与 reload（每轮追加整代代码），在 TSan 构建下必须无竞争报告，任何构建下断言两条写入路径结果正确。

## 验收

ThreadSanitizer 构建下 `tests/module/test_module_concurrent_import.al` 与新守卫各 10 次无报告（`TSAN_OPTIONS=halt_on_error=0` 枚举全部竞争点）；Release 构建 `bash tests/run.sh --only module` 通过。
