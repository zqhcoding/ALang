# Issue #216: [语言语法/低] 函数默认参值支持字面 dict/set/list

- **分类**: 语言语法（函数文法 / 默认参数，SPEC §6.2.1）。这是一张能力演进需求单，不是缺陷。
- **风险**: 低。现行为与当前 SPEC 一致；扩展为纯能力增强，需要同步修改 §6.2.1
- **日期**: 2026-10-27
- **状态**: resolved（2026-10-29 审计方验收通过：`85b08f46` 实现三测试 + SPEC 同步；状态行 2026-11-16 审计对齐）

## 需求（目标语义）

函数默认参数值在现有 int/float/bool/str/fstr 字面量之外，还应接受容器字面量：

```al
function Collect(acc = {}, extra = [1, 2], tags = {"x"}) {
    return acc
}
```

省略实参时按调用取新值（每次调用得到独立容器），显式传参照常覆盖。语义决策由
ALang 侧定夺，二选一：

1. 逐调用新值（建议）：与既有属性初始化器先例走同一机制。SPEC §"属性初始化器的
   继承规则"已允许 `items = []` 类容器字面量初始化器，并在实例化时逐实例求值取新值；
   函数默认参沿用同一机制即可，还能天然规避 Python 共享可变默认值的经典陷阱；
2. 定义期求值一次、全调用共享同一常量容器（Python 语义）。这一选项需要额外的文档警示。

另外注意到一处相邻缺口，可一并评估：`= void` 作默认值同样被 `invalid function
parameters` 拒绝（当前只能以空串等哨兵代替，SPEC §6.2.1 已记载哨兵模式）。

## 背景与动机（实测）

下游（FreeAccess `fa/config.al` `NormalizeConfig`）需要"可选 dict 参数"形态
（hostDefaults）。因容器字面量默认值不被支持，只能采用空串哨兵：

```al
function NormalizeConfig(currentText, appName, groupOrder = "", hostDefaults = "") {
    if hostDefaults == "" {
        hostDefaults = {}
    }
    ...
}
```

API 的参数类型无法自描述：从签名读不出 dict 形态。调用点的缺省行为只能依赖函数体内
的约定，与"同函数其他参数是类型化字面量默认值"的既有风格不一致。

实测证据（部署版 al，2026-10-27）：

```al
# /tmp/altest/dict.al
function F(x, d = {}) {
    return d
}
println(F(1))
```

```
/private/tmp/altest/dict.al:5:10: invalid function parameters.
    function F(x, d = {}) {
             ^
```

`= void` 默认值同样报 `invalid function parameters`。多行参数表（括号内换行）与
`= {}`/`= void` 的组合均被拒绝；`= ""` 哨兵单行可编译。失败点定位在默认值字面量的
类别检查，与参数表换行无关。

## 影响分析

- 改动的范围：前端解析、编译期常量求值、默认值的装载路径。属性初始化器已有容器字面量
  求值与逐实例新值机制，可复用。
- SPEC 变更点：§6.2.1 支持类型清单增补 dict/set/list 字面量，并补充语义条款
  （缺省读取的新值保证或共享语义，按设计决策写入文档）。

## 验收建议

`tests/<语法模块>/test_default_container_literals.al`：

1. dict/set/list 三形态缺省省略 → 每次调用取得新值（两次调用互不影响）；
2. 显式传参覆盖缺省；
3. 与多默认参数、位置传参、混合必需参数组合正确；
4. 非常量表达式默认值（如 `d = f()`）维持编译期拒绝；
5. 既有哨兵模式代码回归不受影响。
