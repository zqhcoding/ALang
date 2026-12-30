# tofix_issue_587 — 多赋值目标登记为匿名函数持有者（#587）

- **状态**: tofix（2026-12-30 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_587_multi_target_anon_capture_ring_leak_20261230.md`

## 根因

匿名函数字面量赋给单个名字时，编译器把该名字作为闭包的代码名（`pendingAnonHolderName_`），函数体对持有者名的读取因此表示
正在运行的闭包本身，而不是捕获外层绑定；持有者登记同时进入嵌套捕获环检测。多赋值语句 `a, b = [...]` 由
`CompileMultiAssign` 编译，整条右值一次性交给表达式编译器，没有按位置给出持有者名，`a` 位置的匿名函数因此捕获了外层的
`a`，形成每次创建都保留的自引用环。

## 修复内容

- `lang/c/compiler/expr_containers.cc` 新增 `CompileListWithHolders(expr, holders)`：列表字面量的第 i 个元素是匿名函数、且
  `holders[i]` 是简单名字时，把该名字作为持有者交给这个匿名函数。原 `CompileList(expr)` 以空持有者调用它。
- `CompileMultiAssign` 在右值是元素数与目标数相等的列表字面量时调用 `CompileListWithHolders(multi.value, multi.targets)`，
  其余右值保持原路径。

## 守卫

`tests/error/test_anon_capture_ring_multi_target_leak_free.al`；`tests/error/test_anon_capture_ring_leak_free.al`。

## 验证记录（macOS arm64，release 构建，2026-12-30）

守卫通过（常驻内存在 8 轮内出现重复）。聚焦回归：macOS arm64 release 构建，`tests/run.sh --fresh --only gc,functions,error,class,builtin,list,string,module,json,dict,set,array,cache,coroutine,jit --no-ut --no-mem` 七个模式轮全部通过（主轮、单 worker、强制并行各 865/865，stress 194/194，GC stress、cycle、full 三轮各 92/92）
