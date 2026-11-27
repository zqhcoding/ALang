# tofix Issue #53: 函数/方法缺隐式 void return 的路径不再栈下溢

- 开发方修复：2026-09-14
- 对应 issue：`issue_53_missing_implicit_void_return_20260913.md`（高，隐式 return 判定）
- 状态：tofix（待审计方验收）

## 根因

原来「是否补发隐式 void return」的判定看的是指令流的最后一条是不是 return 类指令
（`IsReturnLikeInst(lastInst_.inst)`，compiler.cc:53-56 + 2145-2157）。当函数的全部
return 都在 if/while/try 体内时，这条 return 指令虽然排在最后，但 false 分支和走到
函数末尾的路径并不经过它。编译器据此跳过补发，这些路径跑到指令流末尾，VM 帧回收时不压
返回值，调用方在取值时报 `RuntimeError: stack is empty / fail to store local`，
这个报错与真实根因完全无关（§5.4.6：没有 return 的路径应产生 void）。

同类位置：类方法编译（compiler.cc 方法体尾部同款判定）与 graph 体尾部。

## 修复内容

| 文件 | 变更 |
|---|---|
| `lang/c/compiler/compiler.cc` | 三处（CompileFunction / 类方法体 / CompileGraph）改为按顶层语句序列判定：循环体编译时记录「最后一条顶层语句是否为 `StmtType_Return`」，只有为真才不补发隐式 void return；if/while/for/try 包裹的 return 一律视为非全路径返回并补发。删除已无调用方的 `IsReturnLikeInst` |

行为变化：① `function F() { if (c) { return 1 } }` 的末尾路径返回 void（原来是栈下溢）；
② 类方法的同形态一并修复（探针 `p.maybe(false)` 原来是栈下溢）；③ if/else 双分支都 return
的函数，末尾追加一条不可达的 void return（死代码，对行为没有影响）。

## 验证记录（macOS arm64 / Apple M4，2026-09-14）

1. 守卫转为通过：`tests/functions/test_implicit_void_return.al`（if 形态走到末尾 → void、
   语句位置调用安全、while 形态两条路径）rc=0 全过。
2. 同类探针：类方法 `if (c) { return 1 }` 走到末尾 → void（原来是栈下溢）；if/else 双
   return、空函数体、裸 return、try/catch 双路径 return、先 return 提前退出的守卫写法加
   while 之后的 return（负/中/大三种情况）、`return a+b` 融合形态、末尾就是 return 时不补发
   的情况不变——9 项探针 rc=0；`return function(){...}` 返回值形态不受影响（`Make()() == 42`）。
3. 全量回归见 `reviews/issues/summary.md` 阶段 5 节。
