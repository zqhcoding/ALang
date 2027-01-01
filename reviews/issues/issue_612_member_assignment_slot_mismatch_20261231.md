# issue_612: 初始化器内的成员赋值按赋值序号写入声明序的属性槽，不按属性名

- **类别**: 编译器 / 类成员存储（方法内 `this.attr = v` 与裸 `attr = v` 的槽位绑定）
- **风险**: 中（初始化器只给部分属性赋值时，值静默写入另一个属性，被赋值的属性保持声明默认值；没有编译错误，没有运行时错误）
- **日期**: 2026-12-31
- **状态**: open（守卫已写入仓库，修复前判负）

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
