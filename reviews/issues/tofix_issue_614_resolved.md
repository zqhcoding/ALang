# tofix_issue_614 — 括号三目表达式后的成员调用以 else 分支的值为接收者（#614）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2027-01-01 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_614_ternary_receiver_member_call_20270101.md`

## 根因

缺陷在字节码优化 pass `CallMethodImmFusionPass`（`lang/c/compiler/pass/bytecode_passes.cc`），不在解析器。解析器生成的抽象语法树
是正确的：`Call(Attribute(Ternary(cond, a, b), Add), [10])`。

编译器为 `(cond ? a : b).Add(x)` 生成的指令序列是：求值条件；`JumpFalse` 跳到 else 分支；then 分支 `LoadLocal a`；`Jump` 跳到
参数装载；else 分支 `LoadLocal b`；装载参数 `x`；`CallMethodImm`。融合 pass 从 `CallMethodImm` 按栈效果回溯，跳过参数装载，
找到紧挨着的 `LoadLocal b`，把两者融合成 `LoadLocalCallMethodImm`：接收者不再经过栈，由融合指令直接读取局部变量 `b`。回溯在
`LoadLocal b` 处停止，没有看到它之前的跳转指令。

then 分支的 `Jump` 原本落在参数装载上，也就是融合窗口的内部。融合把窗口替换为"参数装载加融合指令"，跳转目标被重映射到窗口
起点，于是两条分支都跳过了接收者装载，由融合指令固定读取 `b`。then 分支压进栈里的 `a` 没有被消费，留在栈上。这解释了两种
现象：接收者错误；实参是局部变量时，留在栈上的值使后面的调用读到错位的实参。

同文件的其他融合 pass 都用 `CollectBranchTargets` 检查窗口内是否有跳转目标，只有这个 pass 没有检查。

## 修复内容

`CallMethodImmFusionPass` 选定候选后，检查 `LoadLocal` 之后到 `CallMethodImm` 为止的每条指令是否是跳转目标，有跳转目标就不
融合。跳转到 `LoadLocal` 本身的路径会执行完整的窗口，不受影响。没有跳转进入窗口的调用照常融合。

## 守卫

- `tests/operators/test_ternary_receiver_method.al`（发现单的守卫，没有改动）。
- `tests/operators/test_ternary_receiver_method_shapes.al`（开发方补充）：实参是局部变量、无实参、两个局部变量实参、then 分支内
  嵌套三目表达式、调用前后操作数栈保持配平、同一表达式里两次调用选择不同的接收者。

## 验证记录（macOS arm64，release 构建，2027-01-01）

- 修复前（临时移除修复后重新构建，再恢复修复）：发现单的守卫退出码 1，输出 `(true ? a : b).Add(10) = 12, expected 11`；
  补充守卫退出码 1，第一条断言处报 `TypeError: type() requires exactly 1 argument`。
- 修复后：两个守卫都通过，退出码 0。`al -c` 输出的指令序列是 `JumpFalse 20`、`LoadLocal a`、`Jump 21`、`LoadLocal b`、
  `LoadConst 10`、`CallMethodImm`，两条分支各自装载接收者。最小用例在解释执行与 `-j` 模式下都输出 11。
- 聚焦回归：`bash tests/run.sh --only operators,jit,class,functions --fresh` 主轮、单 worker 轮、强制并行轮各 277/277，
  两个守卫在三轮中都实际执行并通过。
- 没有跳转进入窗口的调用照常融合：`b.Add(n)` 与 `b.Add(n + 1)` 仍编译为 `LoadLocalCallMethodImm`。
- Linux 构建主机与 Windows 构建主机：在提交后的树上增量构建，运行同一组类目（Windows 用 `tests\run.ps1 -only
  operators,jit,class,functions -fresh`），两个平台都是三轮各 277/277，两个守卫在三轮中都实际执行并通过。

## 审计方验收记录（2027-01-02）

macOS arm64 修复前后对照：`tests/operators/test_ternary_receiver_method.al` 与 `test_ternary_receiver_method_shapes.al` 在基线构建
`8bbf8df53` 都判负，当前构建通过。字节码缓存带有编译器源指纹，修复前的缓存在修复后失效：`(c ? a : b).Add(10)` 的结果为 11，
反汇编可见两次独立的接收者加载。同一文件里的其余融合经审读与探针没有发现同类问题。
