# issue_612: 初始化器内的成员赋值按赋值序号写入声明序的属性槽，不按属性名

- **类别**: 编译器 / 类成员存储（方法内 `this.attr = v` 与裸 `attr = v` 的槽位绑定）
- **风险**: 中（初始化器只给部分属性赋值时，值静默写入另一个属性，被赋值的属性保持声明默认值；没有编译错误，没有运行时错误）
- **日期**: 2026-12-31
- **状态**: tofix（2027-01-01 开发方核查：: non-issue 确认。2027-01-02 审计方复核通过：SPEC §7.2 与 §7.2.3 规定构造时不调用任何方法、初始化器按声明顺序绑定位置参数，立案前提不成立。
- **原状态记录**: 立案前提不成立，守卫已按 SPEC 更正，待审计方验收；验收时建议处置为
  non-issue。原记录：open（守卫已写入仓库，修复前判负））

## 现象

类初始化器里的成员赋值写入的是**声明顺序中的第 n 个属性**，n 是这条赋值在初始化器中的序号，与赋值语句写的是哪个属性名无关。
初始化器按声明顺序给前几个属性赋值时，序号与名字重合，结果正确；一旦跳过了声明序中靠前的某个属性，其后的每条赋值都
写进前一个声明。

`this.attr = value` 与裸 `attr = value` 两种写法结果相同。

## 复现测试用例

`tests/class/test_member_assignment_slot_mismatch.al`（仅用内置 `assert` 与输出，无外部依赖）。修复前的输出：

```
prefix this-store: PASS
prefix bare store: PASS
skipped middle, this-store: shots=list ax=void extra=dict
[AL3001] tests/class/test_member_assignment_slot_mismatch.al:108:8: AssertionError: skipped middle this-store: ax must hold the dict
    assert(type(middleThis.ax).name == "dict", "skipped middle this-store: ax must hold the dict")
```

退出码 1。守卫在第一个判负分支中止，后面三个判负分支的事实由同一文件内的类单独运行取得，见下一节的表。

## 实测结果

每个类的初始化器都只含两条赋值，依次把列表 `[1, 2]` 存入 `shots`、把字典 `{"k": "v"}` 存入 `ax`。表中的值是构造后各属性
实际持有的类型（2026-12-31 本机构建）。

| 声明顺序 | 写法 | shots | ax | extra | 判定 |
|---|---|---|---|---|---|
| `[shots, ax, extra]` | `this.shots = x; this.ax = y` | list | dict | list（默认） | 正确 |
| `[shots, ax, extra]` | `shots = x; ax = y` | list | dict | list（默认） | 正确 |
| `[shots, extra, ax]` | `this.shots = x; this.ax = y` | list | void | **dict** | 错位 |
| `[shots, extra, ax]` | `shots = x; ax = y` | list | void | **dict** | 错位 |
| `[extra, shots, ax]` | `this.shots = x; this.ax = y` | **dict** | void | **list** | 错位 |
| `[extra, shots, ax]` | `shots = x; ax = y` | **dict** | void | **list** | 错位 |

第三、四行：第二条赋值写的是 `ax`，值却进了声明序第二位的 `extra`，`ax` 保持默认值 `void`。第五、六行：两条赋值各提前
一个槽位，`shots` 收到本应给 `ax` 的字典，`extra` 收到本应给 `shots` 的列表。六行结果都符合"第 n 条赋值写入第 n 个声明"。

## SPEC 依据

SPEC §7.5（类）规定方法内部读写属性时 `this.attr = v` 与裸 `attr = v` 等价，写的都是名为 `attr` 的属性；类属性支持隐式
`this.` 前缀，三种写法等价。属性写入应当按名字落到该属性，与初始化器给哪些属性赋值、按什么顺序赋值无关。

## 根因方向

方法体内成员存储的属性槽在编译期确定。按现象推断，编译器把初始化器中的成员存储按出现顺序编号，并用这个序号索引类的
属性表，而不是用属性名查表；两种写法走同一条编译路径，所以表现一致。未做源码级定位，以上推断需要对照编译器的成员
存储解析确认。

## 影响

任何"初始化器只初始化部分属性，且被初始化的属性不是声明序前缀"的类都会把值写错属性。消费方框架的测试桩在定义
`calls`、`shots`、`ax` 三个属性而初始化器只赋后两个时触发本问题，`shots` 持有了另一个属性的字典。初始化器给全部属性
按声明顺序赋值的类不受影响。

## 修复前的规避写法

初始化器按声明顺序从第一个属性开始连续赋值，或者让属性声明顺序与初始化器的赋值顺序一致。

## 验收标准

`tests/class/test_member_assignment_slot_mismatch.al` 六个分支全部通过，退出码 0；`tests/class` 类目全绿。

## 立案前提更正（2027-01-01 开发方）

编译器没有成员存储槽位错位的缺陷。上面实测表的六行结果全部来自位置初始化器按声明顺序绑定实参，`Init` 方法在六次构造中
都没有运行。上面的根因方向是按现象做出的推断，对照编译器与运行实测后不成立。

SPEC §7.2 规定构造过程不自动调用任何方法，ALang 没有构造方法，`function Init(...)` 只是普通方法，不会被自动调用。
SPEC §7.2.3 规定 `ClassName(val1, val2)` 按属性声明顺序逐个绑定实参。复现用例中的 `MiddleThis(listValue, dictValue)` 是
位置初始化器调用：列表绑定到第一个声明的 `shots`，字典绑定到第二个声明的 `extra`，`ax` 保持声明默认值 `void`。这与实测表
第三、四行一致。第五、六行的声明顺序是 `[extra, shots, ax]`，列表绑定到 `extra`，字典绑定到 `shots`，同样与实测表一致。
前两行的声明顺序是 `[shots, ax, extra]`，位置绑定的目标与 `Init` 方法体内两条赋值的目标恰好重合，所以结果符合预期。

实测（macOS arm64，release 构建，2027-01-01）。每个类的 `Init` 方法体第一行输出一行标记：

| 声明顺序 | 调用 | Init 是否运行 | shots | extra | ax |
|---|---|---|---|---|---|
| `[shots, extra, ax]`，定义 Init | `A(list, dict)` | 否，标记未出现 | list | dict | void |
| `[shots, extra, ax]`，不定义 Init | `B(list, dict)` | 没有这个方法 | list | dict | void |
| `[shots, extra, ax]`，定义 Init | `C()` 之后显式调用 `C.Init(list, dict)` | 是 | list | list（默认值） | dict |
| `[extra, shots, ax]`，裸写法 | `D()` 之后显式调用 `D.Fill(list, dict)` | 是 | list | list（默认值） | dict |
| `[shots, extra, ax]`，定义 Init | `E(shots=list, ax=dict)` | 否 | list | list（默认值） | dict |

显式调用方法时，`this.attr = v` 与裸 `attr = v` 两种写法都按属性名写入，被赋值的属性不是声明序前缀时同样成立。另外八种
形态（方法调用另一个方法后写入、方法内闭包写入、只给最后一个属性赋值、赋值顺序与声明顺序相反、继承属性与自有属性混合、
二十万次热循环内写入、复合赋值跳过中间声明、位置实参少于属性数）在解释执行与 JIT 两种模式下全部按属性名写入。

处置：守卫 `tests/class/test_member_assignment_slot_mismatch.al` 的断言以 `Init` 会被自动调用为前提，与 SPEC §7.2 相反。
守卫按 SPEC 更正并改名为 `tests/class/test_class_init_method_plain_positional_binding.al`：位置初始化器按声明顺序绑定且
不调用 `Init`（三种声明顺序），不定义 `Init` 的类绑定结果相同，命名初始化器按名字绑定，显式调用 `Init` 时两种写法在三种
声明顺序下都按属性名写入。更正后的守卫在解释执行与 JIT 模式下通过，退出码 0。没有改动编译器与运行时。
核查记录见 `reviews/issues/tofix_issue_612_resolved.md`。

下游的规避写法：需要 `Init` 方法体的赋值生效时显式调用它，或者改用命名初始化器 `ClassName(shots=x, ax=y)` 按名字传值。
