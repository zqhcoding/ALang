# Issue #278: [编译器/表达式·高·resolved] 括号三元表达式作为二元算术运算符的右操作数时编译产物错误

- **分类**: 编译器（表达式编译 / 三元运算符，SPEC §4.9 + §15 运算符）
- **风险**: 高。静默错误值与虚假运行时错误并存，症状随条件形态漂移；下游 AUI 布局计算已实际踩中
- **日期**: 2026-11-10
- **状态**: resolved（2026-11-10 审计方验收通过，见 `reviews/issues/tofix_issue_278_resolved.md`）。原状态记录：tofix（2026-11-10 开发方修复已提交进仓库，待验收。真正的根因是 BinaryConstFusionPass
  跨基本块融合：在 `LoadConst 3 + BinarySub` 的融合处，BinarySub 恰好是真分支 Jump 的落点，
  真分支到达时栈顶是三元表达式的真值而不是待融合的常量，于是算出 `2-3=-1`，且左操作数残留在
  栈上。修复方式是融合 pass 族统一引入分支落点位图守卫（仅守卫重入不等价下标，窗口起点豁免保
  热路径），提交 `c89f01e9`；守卫转绿、forms 新守卫、全量六轮 1299/1299 全绿、benchmark
  无回归。注：单内「条件为局部变量正确」的对照不准确，本机复验同形态同样损坏；详见
  `tofix_issue_278.md`）
- **验收（2026-11-10 审计方）**: 守卫 `test_ternary_paren_operand.al` 转绿（清
  `.alc` 后 rc=0），开发者增补的形态守卫 `test_ternary_paren_operand_forms.al`
  全绿。验收注记：编译器升级后需要清理下游 `.alc`。旧编译器编出的缓存字节码不会
  自动失效，在正式版引入版本戳之前，升级后清缓存是规程。下游 AUI 原生菜单行
  回收特性随即恢复。

## 现象（实测走解释器路径，JIT 关闭时同样复现，所以问题在编译器侧而非 JIT）

### 形态 1：虚假 `type()` 调用（条件为参数/字面量/全局变量）

```al
f = function (flag) {
    print("B1", 36 - (flag ? 2 : 3))
    return void
}
f(true)
# TypeError: type() requires exactly 1 argument
```

表达式里根本没有 `type`，编译产物却错误地引用了内建 `type()`（参数个数还不对）。
顶层语句、函数体、`-j=disable`（解释器）全部复现。

### 形态 2：`invalid intrinsic`（条件为表达式）

```al
f = function (flag) {
    print("C2", 36 - ((flag == true) ? 2 : 3))
    return void
}
f(true)
# RuntimeError: invalid intrinsic
```

### 形态 3：静默错误值（赋值右值上下文，条件为参数）

```al
f = function (nativeMenu) {
    H = 36
    return H - (nativeMenu ? 2 : 3)
}
print(f(true))    # -1（期望 34）；f(false) = 33 正确 —— 仅 true 分支产物错误
```

对照（同函数内先拆出再运算，全部正确）：

```al
x = (nativeMenu ? 2 : 3)   # 2，正确
y = H - x                  # 34，正确
```

### 控制组（全部正确）

- 局部变量条件：`flag = true; 36 - (flag ? 2 : 3)` = 34 ✓
- 加法形状：`1 + (b ? 2 : 3)` = 5 ✓（局部条件）
- 三元作为赋值右值（括号包裹）：`x = (flag ? 2 : 3)` = 2 ✓

## 共性

「括号包裹的三元表达式」出现在二元算术运算符的右操作数位置，且条件不是简单局部
变量（参数 / 字面量 / 全局变量 / 表达式）时，编译产物必然损坏。症状随条件形态与
上下文漂移：虚假 `type()` 调用、`invalid intrinsic`、或静默错误值。条件为局部变量
时完全正确；常量折叠 / 操作数编译路径没有正确处理「括号三元 + 非局部条件」这一组合。

## 根因方向（供开发者核对）

`lang/c/compiler/compiler.cc` 的二元运算右操作数编译路径（CompileBinary）：
括号三元折叠为常量/节点的处理，在条件非局部变量时 emit 了内部类型检查节点，
并错接到 `type` 内建（参数个数错误）或无效 intrinsic 槽位；赋值右值路径走的是
另一条 emit（没有该节点），但产物仍有坏操作数（-1）。建议从 `-p` AST（结构正确）
对比字节码入手：核对 `36 - (...)` 的 BINARY_OP 操作数寄存器/常量池索引，以及三元
跳转 patch 的落点。

## 风险

任何 `算术表达式 -/+ (条件 ? a : b)` 形状的用户代码都会踩中，且症状随上下文
漂移：轻则静默错误值（无诊断），重则虚假运行时错误指向完全无关的 `type()`。
下游 AUI 实踩：`fa/panes.al` 布局计算 `contentH = H - (nativeMenu ? 2 : 3)`
（nativeMenu 为函数参数），FA/TIDE GUI 启动即抛异常，特性被迫延后。

## 修复建议

CompileBinary 的右操作数为括号三元时，应与赋值右值路径对齐（复用同一节点编译入
口），禁止走常量折叠捷径。回归守卫见下方测试用例：含 - / + 两种运算符、参数 /
字面量/全局/表达式四种条件形态、以及赋值右值对照。

## 测试用例路径

`tests/operators/test_ternary_paren_operand.al`（RED：首断言
`SubParenParam(true) = -1 (expected 34)`，rc=1）

## 下游影响记录

下游 AUI（仓库 `<aui-checkout>`）的菜单布局回收特性因本缺陷延后：ComputeLayout 的
`contentH = H - (nativeMenu ? 2 : 3)` 触发形态 1/3；该处已回退为原布局
（原生菜单启用期间第 0 行暂时留空），待本缺陷修复后重新启用该特性。
