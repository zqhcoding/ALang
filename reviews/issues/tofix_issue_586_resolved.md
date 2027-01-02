# tofix_issue_586 — 类方法体编译后执行嵌套捕获环检测（#586）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-30 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_586_class_method_nested_capture_ring_unrejected_20261230.md`

## 根因

`RejectNestedCaptureCycles` 只在普通函数体的编译循环结束处调用（`lang/c/compiler/stmt_assign.cc`）。类方法体由
`lang/c/compiler/stmt_class.cc` 的方法编译循环单独编译，没有调用该检测。

## 修复内容

`stmt_class.cc` 的方法体编译循环在每条方法语句编译完成后、弹出方法作用域记录之前调用 `RejectNestedCaptureCycles`，与普通函数体一致。

## 守卫

`tests/error/test_class_method_nested_capture_cycle_reject.al`（与同名 `.expected` 文件）；`tests/error/test_capture_ring_acceptance.al`。

## 验证记录（macOS arm64，release 构建，2026-12-30）

- 守卫退出码 1，错误消息为 `nested function closures capture each other (A -> B -> A)`，与 `.expected` 一致。
- 合法形状的守卫继续编译通过。聚焦回归：macOS arm64 release 构建，`tests/run.sh --fresh --only gc,functions,error,class,builtin,list,string,module,json,dict,set,array,cache,coroutine,jit --no-ut --no-mem` 七个模式轮全部通过（主轮、单 worker、强制并行各 865/865，stress 194/194，GC stress、cycle、full 三轮各 92/92）

## 审计方验收记录（2027-01-02）

macOS arm64 修复前后对照：基线构建 `8bbf8df53` 上 `tests/error/test_class_method_nested_capture_cycle_reject.al` 的类方法体嵌套捕获环
被编译并运行（退出码 0），与 `.expected` 要求的退出码 1 不符；当前构建按预期拒绝。`tests/error/test_capture_ring_acceptance.al`
通过。修复单要求的以调试日志替换 `(void)` 转换已确认。
