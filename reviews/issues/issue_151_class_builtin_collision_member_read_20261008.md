# Issue #151 — [class/编译器·高] 属性名与内置函数撞名时裸成员读取直接 NameError

- **分类**: 类成员解析（内置函数优先级 §7.5.8 × 成员读取形态）
- **风险**: **高**（运行时 NameError；属性完全不可达；§7.5.8 已记录裸**调用**的内置
  优先规则，本单证明普通**成员读取**同样受撞名影响且表现更差——既取不到属性值、
  也未干净地解析到内置函数，而是直接 NameError）
- **日期**: 2026-10-08
- **状态**: resolved（2026-10-10 蓝军验收通过（守卫 ×3 模式 + 类簇聚焦回归））

## 现象

类属性名与内置函数同名（如属性 `input` 与内置 `input(prompt)`）时：

- `this.input.SetPlaceholder(...)` —— 正常（显式接收者命中属性）✓
- `input.SetPlaceholder(...)` —— **运行时 `NameError: undefined module symbol 'input'`** ✗

即裸形态既没有按属性解析（实例槽位存在、初始化器已执行），也没有解析到内置函数值，
而是在名称解析阶段直接失败。对照组：不撞名的属性（`prompt`）裸读取完全正常。

| 形态（属性 `input = TextInput()`，方法内） | 实测 |
|---|---|
| `this.input.SetPlaceholder("x")` | ✓ |
| `input.SetPlaceholder("x")` | **NameError** |
| 对照：属性 `prompt`，`prompt.SetPlaceholder("x")` | ✓ |

下游实测补充：该方法所在类还有 `function Input() { return input }` 形态的裸读取
（访问器），同样在运行时 NameError——撞名对**读取位置无差别**。

## 复现

```bash
output/bin/al tests/class/test_class_builtin_name_collision_read.al
# NameError: undefined module symbol 'input'
```

## 复现用例

`tests/class/test_class_builtin_name_collision_read.al`（自包含）。最小形态：

```al
class TextInput { function Hide() { return "hidden" } }
class Collide {
    input = TextInput()          # 属性名与内置 input() 撞名
    function Setup() {
        input.SetPlaceholder("x")   # NameError
        return input.Hide()
    }
}
```

## 期望

两种合理语义任选其一并写入 SPEC：**(a)** 裸名读取按属性优先解析（实例槽位存在时
返回属性值，§7.5.7 属性读取等价性）；**(b)** 维持内置优先但解析到内置函数值
（读取返回函数对象，成员访问在其上失败但错误信息应指向类型不匹配而非 NameError）。
当前「直接 NameError、属性不可达」的形态与 §7.5.7 的读取等价性矛盾。

## 下游影响

下游 FreeAccess 的搜索面板属性 `input`（TextInput 实例）与内置 `input()` 撞名，
裸化改造后 7 处读取全部运行时 NameError，只能保留显式 `this.input` 前缀。
