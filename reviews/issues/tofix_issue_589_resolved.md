# tofix_issue_589 — 未捕获的失败导入撤销模块体的退出处理器（#589）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-30 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_589_uncaught_failed_import_exit_handler_fires_20261230.md`

## 根因

失败导入的退出处理器撤销位于 `PopFrame(unwinding = true)` 的模块帧展开分支，只有异常被捕获、帧被逐层弹出时才经过。未捕获
的异常不经过逐帧展开：协程栈被整体冻结到协程帧里，导入模块帧一直留到进程结束，处理器留在表中，在 `RunExitHandlers` 时运行。

## 修复内容

`lang/c/vm/core/coro/slice.cc` 的未捕获异常分支：对栈上每个普通导入模块帧（`returnModuleToCaller` 且非热重载帧）调用
`RevokeExitHandlersForNs` 并清除其代际记录，与捕获形态的撤销一致。热重载帧不走此分支。

## 守卫

`tests/module/test_import_failed_exit_handler_uncaught.al`；`tests/module/test_import_failed_exit_handler.al`（捕获形态）。

## 验证记录（macOS arm64，release 构建，2026-12-30）

两个守卫通过。聚焦回归：macOS arm64 release 构建，`tests/run.sh --fresh --only gc,functions,error,class,builtin,list,string,module,json,dict,set,array,cache,coroutine,jit --no-ut --no-mem` 七个模式轮全部通过（主轮、单 worker、强制并行各 865/865，stress 194/194，GC stress、cycle、full 三轮各 92/92）

## 审计方验收记录（2027-01-02）

macOS arm64 修复前后对照：`tests/module/test_import_failed_exit_handler_uncaught.al` 在基线构建 `8bbf8df53` 判负，当前构建通过；
`test_import_failed_exit_handler.al` 通过。Linux x86_64 ASan 构建上四种环境都没有 sanitizer 报告；两个守卫在三平台套件运行的每一轮
通过。观察见审计报告：SPEC 没有写明未捕获的失败导入撤销模块体退出处理器这条规则。
