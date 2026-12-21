# Issue #485: [语言运行时/高] 可追踪容器：下标读取以外的交出路径不向子容器传播观察器

- **分类**: 语言运行时（容器观察 / SPEC §12.4「子容器」节）。实现与 SPEC 矛盾，属缺陷。
  与 #482 同一批验收探针发现：#482 修的是整数存储子列表的下标读取事件，本单是子容器
  没有拿到观察器的另外几条交出路径。
- **风险**: 高。依赖它的下游（AUI 响应式状态的依赖追踪）按迭代读取记录列表时拿不到
  任何深层事件，例如 `for row : state["rows"] { row["name"] }`：每一行都是经迭代交出的
  子容器，行内字段的读取与写入都不触发事件，界面更新静默失效。
- **日期**: 2026-12-16
- **状态**: resolved（2026-12-19 审计方验收通过，见 `reviews/issues/tofix_issue_485_resolved.md`）。原状态记录：tofix（2026-12-16 开发方修复，待审计方验收。修复记录见 `reviews/issues/tofix_issue_485.md`）

## 症状

SPEC §12.4「子容器」节规定"从已登记观察器的容器中读出一个子容器时，子容器获得同样的
观察器"。实测只有**下标读取**这一条交出路径执行了传播；其它读取形式照常触发父容器的
读取事件，但交出的子容器不带观察器，之后对子容器的元素读取与写入都不触发任何事件。

每个用例使用全新的父容器，观察器登记在父容器上，交出子容器后读取子容器的下标 0。
`@parent=` 表示事件的容器是否为父容器。下表每一种方式都单独探测过（部署二进制
15:23 构建）。

| 交出方式 | 实测事件序列 | 预期 |
|---|---|---|
| 字典下标 `d["items"]` | `[R:items@parent=true, R:0@parent=false]` | 同左，已正确 |
| 列表下标 `lst[0]` | `[R:0@parent=true, R:0@parent=false]` | 同左，已正确 |
| 字典点号读取 `d.items` | `[R:items@parent=true]` | 末尾多一个 `R:0@parent=false` |
| 字典 `d.get("items")` | `[R:items@parent=true]` | 同上 |
| 字典 `d.values()` 的每个值 | `[R:items@parent=true]` | 同上 |
| 字典 `d.items()` 的每个值 | `[R:items@parent=true]` | 同上 |
| 列表 `for v : lst`（元素是容器） | `[R:0@parent=true]` | 同上 |
| 列表 `lst.map(fn)`、`lst.filter(fn)`、`lst.reduce(fn)` 传给回调的元素 | `[R:0@parent=true]` | 同上 |
| 列表 `iter(lst)` 之后 `next(it)` | `[R:0@parent=true]` | 同上 |
| 列表 `reversed(lst)` 的迭代 | `[R:0@parent=true]` | 同上 |
| 列表 `lst.first()` | `[R:0@parent=true]` | 同上 |

点号读取交出后对子容器执行下标写，同样不触发写入事件。把子列表换成字符串列表
（`["a", "b"]`）结果相同，说明与整数存储无关。

仅作记录、本单不要求修改的两处：`pop()` 返回的子容器，以及切片结果里的子容器，同样
不带观察器。SPEC 对这两种情况没有明确要求。

## 对下游的实际影响

用 AUI 的响应式状态层（`aui/core/reactive.al`，开发中）在部署二进制上实测。状态是
`{"rows": [{"name": "a"}, {"name": "b"}]}`，两个作用域读取同一份状态，然后修改第一行的
`name`：

| 作用域的读取方式 | 修改前作用域收集到的值 | 修改后再收集到的值（应翻倍） |
|---|---|---|
| 按下标 `state["rows"][0]["name"]` | 1 | 2（正确，作用域重新执行） |
| 按迭代 `for row : state["rows"]` | 2 | 2（错误，作用域没有重新执行） |

按迭代读取的作用域只登记了根容器和列表下标的依赖，没有登记行内字段的依赖，所以行内
字段变化对它不可见。

## 环境上下文

- 复现命令：`al --bytecode-cache=disable tests/SPEC/12_set/4_trackable/test_observe_child_handout_propagation_spec.al`
  （部署二进制 `output/bin/al`，2026-12-16 15:23 构建，含 #482 修复之后的全部提交）。
- 现状断言输出：`AssertionError: dot-read hand-out: the child read raises its event,
  got [R:items@parent=true]`。
- 表中的事件序列以文件形式和代码串形式各探测过一遍，结果相同。

## 初步根因分析

`VM::PropagateObserversToChild`（`lang/c/vm/core/ops/attr.cc:206`）负责把父容器的观察器
登记到子容器。静态检索显示它的调用点只有下标读取相关路径（`attr.cc:102`、`:1399`、
`:1454`）和原生模块接口（`module_api.cc:910`）。点号读取、字典的 `get`/`values`、列表
迭代器与 `map` 等路径在触发父容器的读取事件后直接把子容器作为结果返回，没有调用传播。

修复方向：凡是可能把元素作为结果返回的读取形式，在结果是容器时统一调用
`PropagateObserversToChild`。适合把传播放进这些路径共用的元素读取入口，而不是逐个
路径补调用。`enumerate`、`zip` 等其余会返回元素的形式没有探测，建议按同一规则检查。
边界保持不变：切片等产生新容器的操作，新容器不带观察器。

## 复现用例

已随本单提交：`tests/SPEC/12_set/4_trackable/test_observe_child_handout_propagation_spec.al`
（自包含，仅内建容器观察，无第三方模块；断言失败即复现）。

## 开发方备注（2026-12-21）

修复记录里提到的遗留项（模块接口的迭代入口交出元素时不传播观察器）已由 #496 立单并修复，#496 等待审计方验收。
