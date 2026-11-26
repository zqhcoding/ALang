# Issue #144 — [class/编译器·高] 类方法内 NewObject 调用的第一个实参是裸接收者调用时，整个实参表被丢弃

- **分类**: 类方法内的调用编译（NewObject 第一个实参的求值路径 × 名称解析）
- **风险**: 高。编译器静默产出错误值：对象按属性默认值构造，全部实参被丢弃，且不报错。这与
  SPEC §7.5.7「`Add(x)` 等价于 `this.Add(x)`」矛盾，并阻塞下游仓库去掉冗余 `this.` 前缀的规范清理
- **日期**: 2026-10-08
- **状态**: resolved（2026-10-10 蓝军验收通过，覆盖守卫 ×3 模式和类相关聚焦回归）

## 现象（完整触发条件矩阵）

触发范围只有类方法内部。模块级函数中的同类调用完全正常。

当类实例化（NewObject）调用的第一个实参本身是一个调用，且这个被调者是不带 `this.`
前缀、不带接收者的裸标识符时，整个实参表被丢弃：对象按属性默认值构造，不报错。
被调者的种类无关紧要，方法表方法、模块级函数、内置函数、嵌套类实例化都会触发；
实参内容也无关紧要，纯字面量实参同样触发。

第 2 个及之后的实参位不受影响：同一裸调用出现在这些位置时求值正确
（`Inner(0, Get())` → w=7、`Inner(0, gid(7))` → w=7、`Inner(0, Inner2())` → w=对象、
`Inner(0, str(7))` → w=7 均实测通过）。

| NewObject 第一个实参的形态（类方法内） | 实测 | 期望 |
|---|---|---|
| `Inner(Get())`，裸方法调用 | v=0，实参表被丢弃 | v=7 |
| `Inner(gid(base))`，模块级函数 | v=0 | v=7 |
| `Inner(str(base))`，内置函数 | v=0 | v=7 |
| `Inner(Id(5))` / `Inner(K(5))`，裸方法加字面量实参 | v=0 | v=5 / v=99 |
| `Inner(f(base))`，局部变量持有的可调用对象 | v=0 | v=7 |
| `Inner(Inner2())`，嵌套类实例化 | v=0 | v=对象 |
| `Inner(this.Get())`，带显式 this. 前缀的方法 | v=7 ✓ | v=7 |
| `Inner(Taker().Take(base))`，带接收者的调用 | v=7 ✓ | v=7 |
| `Inner(h(7))`，属性持有的可调用对象的裸调用 | v=8 ✓ | v=8 |
| `Inner(Get() + 1)`，裸调用包在算术表达式里 | v=8 ✓ | v=8 |
| `Inner(this.Get(), Get())`，第一个实参显式、第二个是裸方法 | v=7, w=7 ✓ | 7/7 |

实参求值全部正常的容器有：裸方法调用、`this.method`、带接收者的调用、模块级函数调用、
内置函数调用。无论这些调用处于方法内的哪个位置（包括 return 后的直接表达式），求值都正常。

括号包裹不是有效的规避：`Inner((Get()))` 仍然丢弃实参表，`Inner((gid(base)))` 同样。

关键对照：`return Id(Get())` 在方法内的直接返回位置完全正常（7）。破坏只与
「NewObject 的第一个实参」这一位置有关。多实参场景 `Point(Right(), Bottom())` 中
第一个实参触发缺陷后，全部实参都会丢失（x、y 均为默认值 0），第二个实参本身没有问题。

## 复现

```bash
output/bin/al tests/class/test_class_barename_method_call_direct_arg.al
# AssertionError: bare method call as NewObject arg: expected 7, got 0
```

## 复现用例

`tests/class/test_class_barename_method_call_direct_arg.al`（自包含，仅用内置 assert）。
最小触发形态：

```al
class Inner { v = 0 }
class Outer {
    base = 7
    function Get() { return base }
    function Mk() { return Inner(Get()) }   # 实参表整体丢弃，v 为默认值 0
}
```

## 期望

按 SPEC §7.5.7，裸调用 `Get()` 在任何表达式位置（包括 NewObject 的第一个实参）都应等价于
`this.Get()`。修复后复现用例应转绿，上表所有「实测 v=0」的行应得到期望值。

## 对下游的影响与可行规避（修复前）

下游 ATUI 正在做「没有局部同名变量时省略 `this.`」的规范清理，这是 §7.5.7 推荐的写法；
约 4800 处 `this.` 中绝大多数可以安全去除。修复前必须保留前缀的位置只有这一类：类方法内
NewObject 调用的第一个实参中的裸接收者调用。方法实参补上 `this.` 即可规避（第二个及以后的
实参无需处理）；内置函数、模块级函数、嵌套类实例化作为第一个实参时没有前缀可补，只能引入
临时局部变量来承载求值结果。属性持有的可调用对象的裸调用不受影响，无需处理。
