# Issue #160 — [parser/class/低] `class A { class B {} }` 嵌套类定义静默丢弃

- **分类**: 解析/类语义（类体内嵌类定义 × 静默丢弃畸形语法）
- **风险**: 低（SPEC 未定义嵌套类；当前行为是静默丢弃而非报错。若 SPEC 定案
  「不支持」应显式拒绝，若定案「支持」则属性缺失）。修复时注意与 #153
  （空类名崩溃）同文件
- **日期**: 2026-10-09
- **状态**: closed（2026-10-09，invalid。这是误诊：SPEC §7.5.6 明确支持嵌套类，且
  `hasattr(A, "B")` 为 false 是设计行为而非丢弃）

## 现象（原记录）

```al
class A { class B {} }
print(hasattr(A, "B"))   # false —— B 整个消失，无警告无错误
```

类体内的 `class` 语句既没有被解析为嵌套类（hasattr false、`A.B()` NameError），
也没有报「类体内不允许嵌套类」类错误，语句被静默丢弃。对照：类体内的
`function` 正常成为方法，说明类体语句分发覆盖 function 而（有意或无意地）跳过 class。

## 核查结论（2026-10-09）

**误诊。** 嵌套类自 2026-05 起即为受支持特性，并有完备的测试覆盖：

- SPEC §7.5.6「嵌套类」明确定义语义：嵌套类在外层类的词法作用域内可见，具体形态包括
  类方法内 `Product()` 直接实例化、属性初始化位置 `inner = Inner()` 实例化、
  多层嵌套（Level1/2/3）、嵌套类方法构造外层类、兄弟嵌套类的编译期限制
  （`class 'X' is still being compiled ...`）；
- 既有测试 `tests/class/test_class_nested.al`、`test_nested_class_basic.al`、
  `test_cls_nested.al`、`test_class_deeply_nested.al` 全绿（上述全部形态）；
- 编译器 `CompileClass` 有完整嵌套路径（`isNestedClass`、nestedClassNames 收集、
  父类符号池预注册、三遍编译次序，compiler.cc:2598/2828-2956）。

原报告的探针选错了观察目标：嵌套类不是类属性。`hasattr(A, "B")` 为 false 是
SPEC 语义（词法作用域成员，不进 classAttrNames）；`A.B` 这种形态本来就不被语言
支持。真正的可用性验证应从方法/属性初始化位置观察：

```al
class A { class B { x = 5 }
  b = B()                    # 属性初始化位置实例化嵌套类
  function MakeB() { return B() }  # 方法体内实例化
}
a = A()
print(a.b.x)        # 5 —— B 编译且可用
print(a.MakeB().x)  # 5
print(type(a.MakeB()))  # B
```

`class A { class B {} }`（空体）同样编译正常（rc=0，`Bare()` 可实例化）。
「静默丢弃」的现象不存在。

## 定案

按 SPEC §7.5.6 关闭为 invalid。原修复候选 (a)（拒绝嵌套类）不可行：会破坏
既有 SPEC 契约与测试覆盖；(b)（支持为类属性）属语言设计变更，如需要应走 SPEC
提案流程（另行立项），不在本单范围。

## 复现测试用例（守卫转正）

`tests/fuzz/test_nested_class_silent_drop.al`（GREEN 守卫：固定 §7.5.6 的实际语义，即
属性初始化/方法实例化嵌套类、`type()` 名保持、`hasattr(A, "B")` 按设计为 false、
空体嵌套类可用；`--only fuzz` PASS，RED 断言 `assert(false, ...)` 移除）。

## 下游影响（原记录，基于误诊前提，保留存档）

从其他语言（Python/Java）迁移的代码期望嵌套类可用；静默丢弃导致后续 `A.B` 引用
报 NameError 时，错误位置远离真正的出错源头（定义处无任何提示）。fuzzer 变异
（类体插 `class` 关键字）命中该形态即假绿。核查后的结论：迁移代码应使用方法内
实例化形态；与 Python 的类属性形态不同，这属于预期的语言差异。
