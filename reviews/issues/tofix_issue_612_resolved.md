# tofix_issue_612 — 类成员赋值槽位错位：立案前提更正，初始化器调用不运行 Init 方法（#612）

- **状态**: non-issue 确认。2027-01-02 审计方复核通过：SPEC §7.2 与 §7.2.3 规定构造时不调用任何方法、初始化器按声明顺序绑定位置参数，立案前提不成立。
- **原状态记录**: tofix（2027-01-01 开发方核查完成并按 SPEC 更正守卫，待审计方验收；验收时建议处置为 non-issue）
- **对应缺陷单**: `reviews/issues/issue_612_member_assignment_slot_mismatch_20261231.md`

## 核查结论

编译器没有成员存储槽位错位的缺陷。发现单实测表的六行结果全部来自位置初始化器按声明顺序绑定实参，
`Init` 方法在六次构造中都没有运行。发现单的根因方向是按现象做出的推断，发现单本身注明没有做源码级定位。

SPEC §7.2 规定构造过程不自动调用任何方法，ALang 没有构造方法，`function Init(...)` 只是普通方法，不会被自动调用。
SPEC §7.2.3 规定 `ClassName(val1, val2)` 按属性声明顺序逐个绑定实参。发现单的复现用例以 `ClassName(list, dict)`
构造对象，列表绑定到第一个声明的属性，字典绑定到第二个声明的属性，没有被实参覆盖的属性保持声明默认值。

发现单实测表与位置绑定的对应关系：

| 声明顺序 | 实参 | 位置绑定的结果 | 发现单的记录 |
|---|---|---|---|
| `[shots, ax, extra]` | 列表、字典 | shots=list，ax=dict，extra=list | 一致，发现单记为正确 |
| `[shots, extra, ax]` | 列表、字典 | shots=list，extra=dict，ax=void | 一致，发现单记为错位 |
| `[extra, shots, ax]` | 列表、字典 | extra=list，shots=dict，ax=void | 一致，发现单记为错位 |

第一种声明顺序下位置绑定与 `Init` 方法体内两条赋值的目标恰好重合，所以结果与发现单的预期一致。发现单把这个巧合
当成了对照分支，把另外两种声明顺序当成了槽位错位。`this.attr = v` 与裸 `attr = v` 两种写法结果相同，是因为两种写法
的 `Init` 方法体都没有执行，结果与写法无关。

## 实测证据

macOS arm64，release 构建，2027-01-01。每个类的 `Init` 方法体第一行输出一行标记，标记没有出现即方法没有运行。

| 类的声明顺序 | 调用 | Init 是否运行 | shots | extra | ax |
|---|---|---|---|---|---|
| `[shots, extra, ax]`，定义 Init | `A(list, dict)` | 否 | list | dict | void |
| `[shots, extra, ax]`，不定义 Init | `B(list, dict)` | 没有这个方法 | list | dict | void |
| `[shots, extra, ax]`，定义 Init | `C()` 之后显式调用 `C.Init(list, dict)` | 是 | list | list（默认值） | dict |
| `[extra, shots, ax]`，裸写法的 Init | `D()` 之后显式调用 `D.Fill(list, dict)` | 是 | list | list（默认值） | dict |
| `[shots, extra, ax]`，定义 Init | `E(shots=list, ax=dict)` | 否 | list | list（默认值） | dict |

第一行与第二行的结果相同，`Init` 方法是否存在不影响构造结果。第三、四行是显式调用方法的结果，两种写法都按属性名写入，
声明顺序中靠前的 `extra` 没有被赋值，保持默认值。第五行是命名初始化器，按名字绑定。

发现单的六行实测用同样的六个类逐行重跑，输出与发现单的表逐项一致，六个 `Init` 方法体的标记都没有出现。

方法内的成员存储另外在八种形态下按属性名写入，解释执行与 JIT 两种模式的结果相同：方法调用另一个方法后由后者写入；
方法内定义的闭包写入；三个属性只给最后一个赋值；赋值顺序与声明顺序相反；写入继承属性与自有属性并跳过其间的声明；
二十万次热循环内写入两个属性；复合赋值跳过中间的声明；位置实参少于属性数。

## 处置内容

守卫 `tests/class/test_member_assignment_slot_mismatch.al` 的断言以 `Init` 会被构造调用自动执行为前提，与 SPEC §7.2 相反。
按 SPEC 更正守卫，并用 `git mv` 改名为 `tests/class/test_class_init_method_plain_positional_binding.al`，原名描述的缺陷不存在。
没有改动编译器与运行时。

更正后的守卫断言以下契约：

- 位置初始化器调用按声明顺序绑定实参，不调用 `Init`，覆盖 `[shots, ax, extra]`、`[shots, extra, ax]`、`[extra, shots, ax]`
  三种声明顺序。
- 不定义 `Init` 的类做同样的位置初始化器调用，绑定结果相同。
- 命名初始化器按名字绑定，不调用 `Init`。
- 显式调用 `Init` 时，`this.attr = v` 与裸 `attr = v` 两种写法在三种声明顺序下都按属性名写入，未赋值的属性保持默认值，
  `Init` 恰好运行一次。

## 验证记录（macOS arm64，release 构建，2027-01-01）

- 原守卫 `tests/class/test_member_assignment_slot_mismatch.al` 在更名前直跑，退出码 1。前两个分支通过，第三个分支输出
  `shots=list ax=void extra=dict`，与位置绑定一致。
- 更正后的守卫 `tests/class/test_class_init_method_plain_positional_binding.al` 直跑通过，退出码 0；`-j` 模式直跑通过，退出码 0。
- `bash tests/run.sh --only class,module,functions --fresh`：主轮、单 worker 轮、强制并行轮各 204/204，更正后的守卫与
  #431 的守卫 `tests/class/test_class_inherit_cross_module_hasattr.al` 在三轮中都实际执行并通过。
- Linux 构建主机与 Windows 构建主机各自在提交后的树上增量构建，运行同一组类目（Windows 用 `tests\run.ps1 -only
  class,module,functions -fresh`），同样三轮各 204/204，两个守卫在三轮中都实际执行并通过。

## 审计方验收记录（2027-01-02）

立案前提不成立。`SPEC_zh.md` 第 2978 行（§7.2）写明构造对象时不调用任何方法，第 3035 行（§7.2.3）写明初始化器按声明顺序绑定位置
参数；成员赋值不调用 `Init` 是规定行为。按更正后的前提写出的守卫 `tests/class/test_class_init_method_plain_positional_binding.al`
在三平台套件运行的每一轮通过。
