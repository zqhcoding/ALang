# Issue #64 — 增强赋值以下标为目标时静默丢弃计算结果

- **分类**: 编译器 / 语义正确性
- **日期**: 2026-09-17
- **状态**: **resolved**（2026-09-18 红方修复合入 49d2b81f；2026-09-19 蓝军验收通过，守卫转正，见 tofix_issue_64_resolved.md）
- **风险等级**: 高

## 现象

`a[0] += 5`、`a[i] *= 10`、`d["x"] += 2`、`d[k] += 7` 全部正常编译、正常执行（rc=0），
但计算结果被丢弃、目标**没有任何更新**——程序逻辑被静默破坏，无任何诊断。

## 复现测试用例

- `tests/operators/test_augassign_subscript.al`（当前 RED，预期失败守卫）
  断言 `a[0] += 5` 后 `a[0] == 6`，实测仍为 1。

最小复现：

```al
a = [1, 2, 3]
a[0] += 5
<: a          # [1, 2, 3]  —— 未更新，无报错
d = {"x": 1}
d["x"] += 2
<: d["x"]     # 1          —— 未更新，无报错
```

## SPEC 引用

- §4.6.2（A_LANG_SPECIFICATION.md:846）定义 `+=` `*=` 等十个增强赋值运算符，未排除下标目标；
- §16.6（12230–12245）给出展开式 `x += 5` 等价于 `x = x + 5`；
- §8.4（3438）定义 `arr[0] = 10` 元素赋值；
- §10.2 定义 `d[key] = value`。

## 源码证据

- `lang/c/compiler/compiler.cc:1541–1779`（`CompileAugAssign`）：仅处理
  `ExprType_Name`（1647–1743）与 `ExprType_Attribute`（1744–1776）两类目标；
  `ExprType_Subscript` 无分支，落到函数尾部 `return true`（1778）——
  RHS 二元运算结果留在操作数栈上被后续 PopBack 丢弃，无 store 指令发射。

## 危害

任何依赖 `arr[i] += x` / `dict[k] += x` 的累加/计数逻辑静默失效且无编译或运行
诊断，属于语义正确性缺陷中最危险的一类（与阶段 5 issue #51 的静默破坏同级）。

## 修复方案建议

在 `CompileAugAssign` 增加 `ExprType_Subscript` 分支：按下标求值顺序发射
`LoadSubscript`（dup 实体与下标）→ 复用现有二元指令 → `StoreSubscript`。
或最小收敛方案：目标为下标时编译期报错（与切片赋值一致），消除静默语义。
