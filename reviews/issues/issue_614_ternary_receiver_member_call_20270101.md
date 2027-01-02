# issue_614: 括号三目表达式后的成员调用以 else 分支的值为接收者，条件不参与接收者的选择

- **类别**: 编译器 / 表达式（括号三目表达式作为成员调用的接收者）
- **风险**: 中（条件为真时方法仍然作用在 else 分支的对象上，返回值静默错误；没有编译错误，没有运行时错误）
- **日期**: 2027-01-01
- **状态**: tofix（2027-01-01 开发方修复完成，待审计方验收；原记录：: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: 守卫已写入仓库，修复前判负）

## 现象

`(condition ? a : b).Method(args)` 这种写法里，`Method` 的接收者总是 `b`，与 `condition` 的值无关。条件本身会被求值，但求值
结果不影响接收者。同一个三目表达式不加成员调用、或者先赋给变量再调用，结果都正确。

## 复现测试用例

`tests/operators/test_ternary_receiver_method.al`（仅用内置 `assert` 与输出，无外部依赖）。修复前的输出：

```
(true ? a : b).Add(10) = 12, expected 11
[AL3001] tests/operators/test_ternary_receiver_method.al:38:8: AssertionError: assertion failed, got false
    assert(direct == 11)
```

退出码 1。

## 实测结果

两个 `Box` 对象，`a.v = 1`、`b.v = 2`，`Add(n)` 返回 `v + n`。表中的值是各写法的返回值（2027-01-01 本机构建）。

| 写法 | 期望 | 实测 | 判定 |
|---|---|---|---|
| `picked = true ? a : b`，再 `picked.Add(10)` | 11 | 11 | 正确 |
| `(true ? a : b).Add(10)` | 11 | 12 | 错误 |
| `(cond ? a : b).Add(10)`，`cond = true` | 11 | 12 | 错误 |
| `(false ? a : b).Add(10)` | 12 | 12 | 正确（与错误接收者重合） |
| `(i == cur ? curSt : matchSt).InheritFrom(base)`，`i == cur` 成立 | then 分支的样式 | else 分支的样式 | 错误 |

## SPEC 依据

SPEC §4.9（三目条件运算符）规定 `condition ? expr1 : expr2` 在条件为真时产生 expr1 的值，否则产生 expr2 的值，并且该运算符
可以出现在任何需要值的位置。括号里的三目表达式是一个值，其后的成员调用必须作用在这个值上。

## 根因方向

按现象推断，编译器把括号三目表达式后面的成员调用绑定到了三目表达式的 else 分支表达式上，接收者没有取三目表达式求值后的
结果；条件表达式仍然被编译执行，所以没有语法错误。未做源码级定位，以上推断需要对照编译器对括号表达式后成员调用的解析确认。

## 影响

任何以 `(条件 ? 甲 : 乙).方法(参数)` 选择对象再调用方法的代码都静默地作用在乙上。消费方框架的 Markdown 编辑器用这种写法
在查找匹配项的两种高亮样式之间选择，当前匹配项的高亮带因此永远画成普通匹配项的颜色。

## 修复前的规避写法

先把三目表达式赋给一个局部变量，再对变量调用方法。

## 验收标准

`tests/operators/test_ternary_receiver_method.al` 全部断言通过，退出码 0；`tests/operators` 类目全绿。

## 根因定位与修复记录（2027-01-01 开发方）

缺陷在字节码优化 pass `CallMethodImmFusionPass`，不在解析器。pass 把 else 分支的 `LoadLocal b` 与 `CallMethodImm` 融合成
`LoadLocalCallMethodImm`，没有检查两者之间是否有跳转目标；then 分支的 `Jump` 正落在融合窗口内部，融合后两条分支都跳过了接收者
装载，由融合指令固定读取 `b`，then 分支压入的 `a` 留在栈上。修复为融合前检查窗口内是否有跳转目标。两个守卫修复后通过。
修复记录见 `reviews/issues/tofix_issue_614_resolved.md`。
