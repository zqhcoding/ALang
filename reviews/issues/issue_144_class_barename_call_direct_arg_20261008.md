# Issue #144 — [class/编译器·高] 类方法内类实例化调用的整体实参为裸收者调用时求值为 0

- **分类**: 类方法内调用编译（NewObject 实参求值路径 × 名称解析）
- **风险**: **高**（静默产出错误值 0，不报错；与 SPEC §7.5.7「`Add(x)` 等价于 `this.Add(x)`」
  矛盾；阻塞下游仓库对冗余 `this.` 前缀的规范清理）
- **日期**: 2026-10-08
- **状态**: open

## 现象（完整定界矩阵）

**作用域：仅类方法内部。** 模块级函数中的同型调用完全正常（对照组 MakeBad/MakeGood）。

**破坏形态：类实例化（NewObject）调用的实参表中，某个整体实参本身是一个调用，且其
被调者为裸标识符（无 `this.` 前缀、无接收者）时，该整体实参静默求值为 `0`。**
被调者种类无关：方法表方法、模块级函数、内置函数、局部/参数持有的可调用值全部中招；
与实参内容无关（纯字面量实参同样触发）。

| NewObject 整体实参形态（类方法内） | 实测 | 期望 |
|---|---|---|
| `Inner(Get())` —— 裸方法 | **0** | 7 |
| `Inner(gid(base))` —— 模块级函数 | **0** | 7 |
| `Inner(str(base))` —— 内置函数 | **0** | 7 |
| `Inner(Id(5))` / `Inner(K(5))` —— 裸方法+字面量实参 | **0** | 5 / 99 |
| `Inner(f(base))` —— 局部持有可调用 | **0** | 7 |
| `Inner(this.Get())` —— 显式 this. 方法 | 7 ✓ | 7 |
| `Inner(Taker().Take(base))` —— 接收者调用 | 7 ✓ | 7 |
| `Inner(h(7))` —— 属性持有可调用裸调用 | 8 ✓ | 8 |
| `Inner(Get() + 1)` —— 算术包裹的裸调用 | 8 ✓ | 8 |

**不受影响的容器**（实参求值全部正常）：裸方法调用、`this.method`、接收者调用、
模块级函数调用、内置函数调用——无论容器处于方法内任何位置（含 return 直接表达式）。

**无效的规避形态**：括号包裹 `Inner((Get()))` → 仍为 0；`Inner((gid(base)))` → 仍为 0。

关键对照：`return Id(Get())` 在方法内直接返回位置完全正常（7），同样的 `Id(Get())`
放入 `Inner(...)` 实参位即整体变 0——破坏只与「NewObject 整体实参」这一位置相关。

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
    function Mk() { return Inner(Get()) }   # Get() 整体实参被求值为 0
}
```

## 期望

按 SPEC §7.5.7，裸调用 `Get()` 在一切表达式位置（包括 NewObject 实参）都应等价于
`this.Get()`。修复后复现用例转绿，且上表所有「实测 0」行应得到期望值。

## 对下游的影响与可行规避（修复前）

下游 ATUI 正在做「无局部重名即省略 `this.`」的规范清理（§7.5.7 推荐写法），约 4800 处
`this.` 中绝大多数可安全去除。修复前必须保留前缀的位置仅有这一类：**类方法内
NewObject 调用的整体实参中的裸收者调用**——方法实参补 `this.` 即可修复；
内置函数/模块级函数/局部持有可调用作实参时无前缀可用，只能引入临时局部变量承载求值
结果。属性持有可调用的裸调用不受影响，无需处理。
