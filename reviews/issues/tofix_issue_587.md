# tofix_issue_587 — 多赋值目标登记为匿名函数持有者（#587）

- **状态**: tofix（2027-01-02 审计方验收不通过，维持 tofix）
- **此前状态记录**: tofix（2026-12-30 开发方修复完成，待审计方验收）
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

## 审计方验收记录（2027-01-02）

验收不通过。修复对多赋值目标的直接字面量形态有效：macOS arm64 上守卫 `tests/error/test_anon_capture_ring_multi_target_leak_free.al`
在基线构建 `8bbf8df53` 判负，当前构建通过。匿名函数字面量被三目条件或短路运算包裹时（`a, b = [true ? function(){return a} : 0, 1]`、
`a, b = [true && function(){return a}, 1]`，以及单目标的同样两种形态）持有者名登记被绕过，每次创建滞留约 125 字节，
`gc.collect` 不回收。残留缺陷另立 #617，守卫 `tests/error/test_anon_capture_ring_wrapped_literal_leak_free.al`。

另：本单守卫原先要求各轮常驻内存完全相等，在 `AL_GC_MODE=cycle` 下 6 次运行中 3 次误判；审计方把判据改为预热后轮间增长不超过
512 KB，改后在 cycle、默认与 GC 压力三种环境下 6 次运行都没有误判。
