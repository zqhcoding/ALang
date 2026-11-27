# Issue #54: `for i : range(n)` 1 参特化路径活上界、元素即计数器——违反 §5.2.3 物化语义且与 2 参形态分叉

- **日期**: 2026-09-13
- **状态**: resolved（2026-09-15 审计方验收通过。见 `tofix_issue_54_resolved.md`）
- **严重度**: 中
- **类别**: 编译器正确性（range 特化 lowering）
- **发现途径**: 阶段 5 作用域/函数/控制流专项，实现审计假设 P0-4

## 现象

1 参 `for i : range(n)` 被特化成 while-lowering，产生两个与 SPEC 及 2 参形态矛盾的行为：

```
n = 3
cnt = 0
for i : range(n) { cnt += 1; n += 1 }
# 实测 cnt 跑飞（探针 21 次截断）——上界 n 每轮重估（活上界）
# 同程序 2 参形态 for j : range(0, n)：cnt == 3（快照，符合 SPEC）

steps = 0
for i : range(5) { steps += 1; i = 100 }
# 实测 steps == 1——元素赋值直接改写循环计数器，循环被静默截断（应 5 次）
```

## 根因

- `lang/c/compiler/compiler.cc:3327`：1 参 range 走 `CompileForRangeSingle` 特化；
- `lang/c/compiler/compiler.cc:3642-3782`（注释 3705-3711 自述）：lowering 为
  `elem = 0; while (elem < N) { body; elem += 1 }`。`N` 是每轮重读的表达式，这就是
  "活上界"，且增量直接写进元素槽本身，元素与计数器是同一变量；
- SPEC §5.2.3：`range(...)` 立即物化为 int 列表（§5.2.2 L1407 的说法相同），循环应
  遍历物化结果；§18.6 中 range 返回 list。

## 复现测试用例

- `tests/control_flow/test_range_single_form_semantics.al`（当前 FAIL：case 1 的
  活上界断言触发，case 2 的元素写截断断言触发，2 参对照通过）

## 风险等级与危害

中。两个后果：① 循环体内改写上界变量的程序，其行为随实现细节发散，且 1 参/2 参
互相矛盾；② 循环体内给 `i` 赋值（这是合法操作，通用 for-in 路径无此问题）会静默
截断迭代。两个后果都是静默的错误数据而非崩溃，难以定位。

## 修复方案建议（审计方仅建议，不合入）

lowering 前把 `N` 求值一次存入隐藏临时变量（对齐 `__for_iter_*` 的既有模式，
compiler.cc:3375-3396），循环条件读该临时变量。元素与计数器分离：计数器用隐藏
变量，每轮 store 到元素槽，与通用路径 `Inst_ForInAdvance` 的 elem 重存语义一致。
