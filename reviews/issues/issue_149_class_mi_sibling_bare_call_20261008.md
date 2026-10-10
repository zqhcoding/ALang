# Issue #149 — [class/编译器·高] 多继承下裸方法调用不沿兄弟分支解析（NameError）

- **分类**: 类方法表解析（裸调用静态解析范围 × 多继承）
- **风险**: **高**（运行时 NameError 直接崩溃；与 SPEC §7.5.7「`Add(x)` 等价于
  `this.Add(x)`」矛盾——显式 `this.` 能动态派发到实例上存在的方法，裸调用却失败）
- **日期**: 2026-10-08
- **状态**: resolved（2026-10-10 蓝军验收通过（守卫 ×3 模式 + 类簇聚焦回归））

## 现象

类方法内的裸方法调用（隐式 `this.`）只对**包围类自身的祖先链**做解析。当包围类作为
某个多继承子类的一个父类使用、被调方法经**兄弟父类**到达实例时，裸调用解析不到方法表，
编译器回落到模块符号并抛 `NameError: undefined module symbol`；而同一调用的显式
`this.` 形态走实例动态派发、完全正常。

实测矩阵（`class Thing(Mixin, WidgetBase)`，`Invalidate` 定义在 WidgetBase）：

| 调用形态（Mixin 方法内） | 实测 |
|---|---|
| `this.Invalidate()` | "invalidated" ✓ |
| `Invalidate()` | **NameError** ✗ |

单继承链不受影响：子类方法内裸调用父类方法正常（优先级 #4 沿单链可达）。只有
**多继承兄弟分支**的方法对裸调用不可见。

## 复现

```bash
output/bin/al tests/class/test_class_mi_sibling_bare_call.al
# NameError: undefined module symbol 'Invalidate'
```

## 复现用例

`tests/class/test_class_mi_sibling_bare_call.al`（自包含）。最小形态：

```al
class WidgetBase { function Invalidate() { return "invalidated" } }
class Mixin {
    function ScrollTo() { return Invalidate() }
}
class Thing(Mixin, WidgetBase) {}
```

## 期望

按 SPEC §7.5.7，裸调用应等价于 `this.` 形态：对运行时实例的方法表做动态查找，
兄弟分支继承的方法应当可见，`th.ScrollTo()` 返回 "invalidated"。

## 下游影响

下游 ATUI 的 Mixin 类（ScrollableMixin/HoverableMixin）方法内调用 Widget 侧方法
（如 Invalidate）只能写显式 `this.`，无法享受隐式写法。
