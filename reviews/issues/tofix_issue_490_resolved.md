# tofix_issue_490 — 生成器调用族：闭包锚定、关键字调用栈下溢、自调用内联执行

- **状态**: tofix（2026-12-16 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_490_generator_call_family_defects_20261216.md`

## 修复

统一契约：生成器调用构建生成器对象，生成器帧持有闭包槽到生成器结束，任何入口都不得内联执行
生成器函数体。

- `MakeGeneratorFromCall` 增加 `closureAnchor` 参数，把被调闭包槽移入生成器帧的
  `retainedCallable`。帧随生成器对象销毁，闭包与 upvalue 数组的生命周期随之覆盖整个挂起期。
- `CallCode` 增加 `closureAnchor` 参数（指针形参区分两种栈形态）：调用方已弹出函数槽的关键字
  调用、按名分发与直接自调用回退路径传闭包槽，生成器分支只弹实参；函数槽仍在栈上的位置参数
  调用传空指针，生成器分支从栈上取函数槽并弹出。两种形态都不再多弹。
- 编译器排除生成器代码的三个内联形态：自调用不再发 `CallDirect` /
  `CallDirectLocalConstSub`（`expr_call.cc`），尾自调用融合 pass 跳过生成器代码（`TailCallOptimizationPass`）。
  自调用回落到普通调用序列，经 `CallCode` 的生成器分支构建生成器对象。
- 运行时防御：`InstCallDirect` 快速路径加生成器判断；`InstTailCallSelf` 遇到生成器代码报错
  （只可能来自旧字节码缓存）；`InstCallDirectLocalConstSub` 遇到生成器代码改推 `CallCode`。
- `InstCallDirect` 与 `InstCallDirectLocalConstSub` 的推帧回退路径改为继承调用方的 upvalue
  数组与闭包身份（此前传空，被调帧无法读捕获变量）。两个指令只服务于自调用，被调代码就是
  调用方代码，继承总是正确。
- `CallFunctionAndReturn` 增加 `closureAnchor` 参数并贯穿全部调用方（list/dict/set 的
  map/filter/reduce、模块 API 的 `CallFunction`、调试钩子、JIT 方法回退、延迟方法终结器），
  临时回调生成的生成器同样被锚定。锚定槽持有独立引用，非生成器目标在调用结束时释放。
- 带捕获的生成器方法按名分发路径锚定方法闭包（`FindMethodClosureWithUpvalues` 的结果加独立
  引用后交给生成器帧）。

## 守卫

`tests/coroutine/test_co_generator_temp_closure.al`（新增）：三段断言覆盖三个缺陷形态。

1. 临时闭包生成器在创建与首次步进之间经历 2 万次无关闭包与帧复用后，`next()` 仍返回捕获值。
2. 关键字参数调用的生成器正确绑定实参，且后续指令的操作数栈不错位。
3. 递归生成器自调用后，外层生成器的第二次 `next()` 抛 `StopIteration`，返回值携带新生成的
   生成器对象。

## 验证记录（macOS arm64，ASan 构建，2026-12-16）

- 修复前：三个探针分别报 heap-use-after-free（`InstLoadUpvalue` 读已释放数组）、
  allocation-size-too-big（`SlotStack::Grow`）、第二次 `next()` 内联返回 0。
- 修复后：三个探针全部按正确语义通过，ASan 无报告；新增守卫通过。
- 聚焦回归：`bash tests/run.sh --only coroutine,list,dict,set,jit`（结果见提交）。
