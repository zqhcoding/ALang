# Issue #144 — [class/编译器·高] 类方法内类实例化调用的首实参为裸收者调用时整个实参表被丢弃

- **分类**: 类方法内调用编译（NewObject 首实参求值路径 × 名称解析）
- **风险**: **高**（静默产出错误值：对象以默认值构造、全部实参被丢弃，不报错；与 SPEC
  §7.5.7「`Add(x)` 等价于 `this.Add(x)`」矛盾；阻塞下游仓库对冗余 `this.` 前缀的规范清理）
- **日期**: 2026-10-08
- **状态**: resolved（2026-10-10 蓝军验收通过（守卫 ×3 模式 + 类簇聚焦回归））

## 现象（完整定界矩阵）

**作用域：仅类方法内部。** 模块级函数中的同型调用完全正常。

**破坏形态：类实例化（NewObject）调用的第一个实参本身是一个调用、且其被调者为裸
标识符（无 `this.` 前缀、无接收者）时，整个实参表被丢弃——对象以属性默认值构造，
不报错。** 被调者种类无关：方法表方法、模块级函数、内置函数、嵌套类实例化全部中招；
与实参内容无关（纯字面量实参同样触发）。

**非首实参不受影响**：同一裸调用出现在第 2 个及之后的实参位时求值正确
（`Inner(0, Get())` → w=7、`Inner(0, gid(7))` → w=7、`Inner(0, Inner2())` → w=对象、
`Inner(0, str(7))` → w=7 均实测通过）。

| NewObject 首实参形态（类方法内） | 实测 | 期望 |
|---|---|---|
| `Inner(Get())` —— 裸方法 | **v=0（实参表丢弃）** | v=7 |
| `Inner(gid(base))` —— 模块级函数 | **v=0** | v=7 |
| `Inner(str(base))` —— 内置函数 | **v=0** | v=7 |
| `Inner(Id(5))` / `Inner(K(5))` —— 裸方法+字面量实参 | **v=0** | v=5 / v=99 |
| `Inner(f(base))` —— 局部持有可调用 | **v=0** | v=7 |
| `Inner(Inner2())` —— 嵌套类实例化 | **v=0** | v=对象 |
| `Inner(this.Get())` —— 显式 this. 方法 | v=7 ✓ | v=7 |
| `Inner(Taker().Take(base))` —— 接收者调用 | v=7 ✓ | v=7 |
| `Inner(h(7))` —— 属性持有可调用裸调用 | v=8 ✓ | v=8 |
| `Inner(Get() + 1)` —— 算术包裹的裸调用 | v=8 ✓ | v=8 |
| `Inner(this.Get(), Get())` —— 首实参显式 + 次实参裸方法 | v=7, w=7 ✓ | 7/7 |

**不受影响的容器**（实参求值全部正常）：裸方法调用、`this.method`、接收者调用、
模块级函数调用、内置函数调用——无论容器处于方法内任何位置（含 return 直接表达式）。

**无效的规避形态**：括号包裹 `Inner((Get()))` → 仍丢弃；`Inner((gid(base)))` → 同样。

关键对照：`return Id(Get())` 在方法内直接返回位置完全正常（7）——破坏只与
「NewObject 首实参」这一位置相关。多实参场景 `Point(Right(), Bottom())` 首实参中招后
**全部实参丢失**（x、y 均为默认值 0），次实参本身并无问题。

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

按 SPEC §7.5.7，裸调用 `Get()` 在一切表达式位置（包括 NewObject 首实参）都应等价于
`this.Get()`。修复后复现用例转绿，且上表所有「实测 0」行应得到期望值。

## 对下游的影响与可行规避（修复前）

下游 ATUI 正在做「无局部重名即省略 `this.`」的规范清理（§7.5.7 推荐写法），约 4800 处
`this.` 中绝大多数可安全去除。修复前必须保留前缀的位置仅有这一类：**类方法内
NewObject 调用的首实参中的裸收者调用**——方法实参补 `this.` 即可修复（次实参无需处理）；
内置函数/模块级函数/嵌套实例化作首实参时无前缀可用，只能引入临时局部变量承载求值
结果。属性持有可调用的裸调用不受影响，无需处理。
