# Issue #150: [class/编译器·高] 方法内出现同名成员读取后，裸属性写静默失效

- **分类**: 类属性写入（§6.7 局部推断 × 成员同名读取）
- **风险**: **高**。属性更新被静默丢失，没有任何报错，赋值后连局部读取都取不到值，
  破坏 SPEC §7.5.7 的属性隐式写入等价性 `value = x`
- **日期**: 2026-10-08
- **状态**: resolved（2026-10-10 审计方验收通过：守卫覆盖 3 种模式，并做类簇聚焦回归）

## 现象

类方法内，若名字 X 在赋值完成之前被当作成员读取出现过，裸属性写 `X = ...` 就不再写入属性。
成员读取也包括出现在赋值语句自身的右值中，例如 `X = recv.X`（右值先求值）：

- 属性保持原值（实测保持 void）；
- 赋值后连裸读取都取不到刚赋的值（`fm = t; return fm` 实测返回 void）；
- 无任何编译错误或运行时异常。

触发条件实测矩阵（属性 `fm`，host 属性持有 `H` 实例、其属性 `fm = "from-host"`）：

| 方法体形态 | 裸写是否落到属性 |
|---|---|
| `fm = "lit"`（无成员读取） | ✓ |
| `fm = src`（参数右值） | ✓ |
| `fm = gsrc()`（调用右值） | ✓ |
| `t = "x"` 后 `fm = t`（局部右值，无成员读取） | ✓ |
| `host = H()` 后 `fm = host.fm`（同名成员读取在右值） | **✗** |
| `t = host.fm` 后 `fm = t`（同名成员读取在前） | **✗** |
| `if host.fm == "q" {}` 后 `fm = "y"`（同名成员读取在条件） | **✗** |
| `fm = "x"` 后 `t = host.fm`（成员读取在写之后） | ✓ |
| `t = host.other` 后 `fm = t`（成员读取的是其他名字） | ✓ |
| `this.fm = t`（显式 LHS，同方法内有同名成员读取） | ✓ |

也就是说，§6.7 的「外层名字先读后写则创建局部」推断把 `.X` 成员读取也计入了 X 的"先读"。
推断生效后，赋值行为更加异常：连局部读取也取不到值。若写之前只有裸读取 X（非成员形态），
则不会触发。

## 复现

```bash
output/bin/al tests/class/test_class_bare_write_member_read_shadow.al
# AssertionError: Run should return the host value, got void
```

## 复现用例

`tests/class/test_class_bare_write_member_read_shadow.al`（自包含）。最小形态：

```al
class H { fm = "from-host" }
class A {
    fm = void
    host = void
    function Setup() { host = H() }
    function Run() {
        t = host.fm
        fm = t            # 静默失效：属性 fm 仍是 void
        return fm         # 实测返回 void
    }
}
```

## 期望

按 SPEC §7.5.7（`value = x` 为属性写入）与 §6.7（成员读取不属于「外层名字先读」），
`fm = t` 应写入属性：`a.fm == "from-host"`，`Run()` 返回 "from-host"。

## 下游影响

下游 ATUI 的初始化与回填代码中大量存在 `attr = recv.attr` 形态，这些位置的裸写全部
静默失效，只能继续保留显式 `this.attr = ...` 前缀。
