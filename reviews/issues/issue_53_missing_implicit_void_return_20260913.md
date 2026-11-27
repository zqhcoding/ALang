# Issue #53: 全部 return 路径位于 if 内（无尾部 return）的函数缺隐式 void return——调用方栈下溢

- **日期**: 2026-09-13
- **状态**: resolved（2026-09-15 审计方验收通过；见 `tofix_issue_53_resolved.md`）
- **严重度**: 高
- **类别**: 编译器正确性（隐式 return 判定）
- **发现途径**: 阶段 5 作用域/函数/控制流专项，实现审计假设 P0-3

## 现象

函数的所有 `return` 都在 `if` 体内、函数尾部没有保底 return 时，false 路径会「跑出」
指令流末尾，帧回收路径不压返回值，调用方在赋值/取值时报栈下溢：

```
function MaybeOne(c) {
    if (c) { return 1 }
}
a = MaybeOne(true)    # 正常：a=1
b = MaybeOne(false)   # rc=1  RuntimeError: stack is empty. fail to store local.
```

`while` 体 return 的变体（`function WhileOnly(n) { while (n > 0) { return "hit" } }`）
同因受影响。

## 根因

- `lang/c/compiler/compiler.cc:53-56`：`IsReturnLikeInst` 只看**最后一条指令**是否为
  ReturnVal/LoadLocalReturn/BinaryAddReturn；
- `lang/c/compiler/compiler.cc:2145-2157`：`CompileFunction` 尾部据此跳过补发隐式
  `Inst_ReturnVal(void)`。但该「最后一条 return 指令」位于 if 体内部，false 路径
  并不会经过它；
- `lang/c/vm/vm.cc:15989-16005` 附近：ip 越过 `instsCount` 的帧回收路径弹帧，但不压
  任何返回值，调用方 `Inst_StoreLocal` 因此读到空栈。

## SPEC 引用

- §5.4.6 空返回：裸 `return` 与**无 return 语句**的函数均合法（隐式 void）；
  §18.2 void 全语义。现状使「部分路径 return」的函数在未 return 路径上致命崩溃，
  而非返回 void。

## 复现测试用例

- `tests/functions/test_implicit_void_return.al`（当前 FAIL：`b = MaybeOne(false)`
  栈下溢；期望 false 路径返回 void，`type(b).name == "void"`）

## 风险等级与危害

高。「早退守卫 + 主逻辑无 return」是常见函数形态（守卫式编程），条件一次不满足
就会在生产环境崩溃。报错（stack is empty / fail to store local）与真实根因（缺
隐式 return）完全无关。

## 修复方案建议（审计方仅建议，不合入）

`IsReturnLikeInst` 的判定需确认该 return 指令位于函数体顶层语句序列的末尾。例如
编译函数体时记录「顶层最后一条语句是否为 return 类语句」，而不是看指令流末字节。
对 if/while/for 包裹的 return 一律视为「非全路径返回」，补发隐式 void return。
