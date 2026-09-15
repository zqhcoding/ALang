# tofix Issue #53: 函数/方法缺隐式 void return 的路径不再栈下溢

- **红方修复**：2026-09-14
- **对应 issue**：`issue_53_missing_implicit_void_return_20260913.md`（高，隐式 return 判定）
- **状态**：tofix（待蓝军验收）

## 根因

「是否补发隐式 void return」的判定看的是**指令流最后一条**是否为 return 类指令
（`IsReturnLikeInst(lastInst_.inst)`，compiler.cc:53-56 + 2145-2157）。当函数的全部
return 都位于 if/while/try 体内时，该 return 指令虽是最后一条，但 false/落空路径
并不会经过它——编译器据此跳过补发，落空路径跑出指令流末尾，VM 帧回收路径不压
返回值，调用方在取值时报 `RuntimeError: stack is empty / fail to store local`，
报错与真实根因完全无关（§5.4.6：无 return 的路径应产生 void）。

同类站点：类方法编译（compiler.cc 方法体尾部同款判定）与 graph 体尾部。

## 修复内容

| 文件 | 变更 |
|---|---|
| `lang/c/compiler/compiler.cc` | 三处（CompileFunction / 类方法体 / CompileGraph）改为**顶层语句序列**判定：循环体编译时记录「最后一条顶层语句是否为 `StmtType_Return`」，仅当为真才免发隐式 void return；if/while/for/try 包裹的 return 一律视为非全路径返回并补发。删除已无调用方的 `IsReturnLikeInst` |

行为变化：① `function F() { if (c) { return 1 } }` 落空路径返回 void（原为栈下溢）；
② 类方法同形态修复（探针 `p.maybe(false)` 原为栈下溢）；③ if/else 双分支均 return
的函数末尾追加一条不可达的 void return（死代码，无行为影响）。

## 验证记录（macOS arm64 / Apple M4，2026-09-14）

1. **守卫转正**：`tests/functions/test_implicit_void_return.al`（if 形态落空 → void、
   语句位置调用安全、while 形态两路径）rc=0 全过。
2. **同族探针**：类方法 `if (c) { return 1 }` 落空 → void（原栈下溢）；if/else 双
   return、空函数体、裸 return、try/catch 双路径 return、守卫式早退 + while 兜底
   return（负/中/大三态）、`return a+b` 融合形态、末尾 return 免发不变——9 项探针
   rc=0；`return function(){...}` 返回值形态不受影响（`Make()() == 42`）。
3. 全量回归见 `reviews/issues/summary.md` 阶段 5 节。
