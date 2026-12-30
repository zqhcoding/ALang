# tofix_issue_464 — 类定义 `__equals` 后实例按值比较（#464）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-21 开发方实现，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_464_structural_equality_protocol_20261210.md`

## 规格

已写入 SPEC §4.2、§7.10 和 §9.7.18（中英文同步）：

- 类可以定义 `__equals(other)`。定义后，该类的实例作为左操作数时，`==` 调用它，右操作数作为
  参数，方法的返回值是比较结果；`!=` 取其相反值。
- 两个引用指向同一个实例时直接判为相等，不调用方法。左操作数的类没有定义 `__equals` 时按
  身份比较，右操作数的方法不会被调用。
- `__equals` 必须返回 `bool`。返回其他类型（包括让出协程后留下的 `void`）抛出 `TypeError`；
  方法抛出的异常原样向外传播。
- 列表的 `unique()`、`contains()`、`index()`、`count()`、`remove()` 比较元素时使用与 `==`
  相同的规则。容器之间的 `==` 不变；字典和集合的键仍然按实例身份区分。`__hash` 与按值作键
  不在本次范围内。

## 实现

- `lang/c/vm/core/ops/attr.cc` 新增三个入口。`ObjectEquals` 是两个实例相等规则的实现：同一个
  实例为真；左操作数的类解析出 `__equals` 时，经 `CallFunctionAndReturn` 以左操作数为接收者、
  右操作数为参数调用，返回值不是 `bool` 时抛出 `TypeError`；其余情况按身份比较。
  `ValuesEqual` 是 `==` 的统一入口，`CompareValues` 在 `==` 和 `!=` 上应用对象规则，其余运算符
  交给 `CompareSlots`。
- `__equals` 的解析复用 `ResolveFinalizer`，该函数增加一个缓存槽位参数，默认值仍是终结方法的
  槽位。`Code` 新增 `equalsMethodIndex_`，按类缓存解析结果；没有定义 `__equals` 的类每次比较
  只增加一次缓存读取。
- 解释器里做相等比较的位置改为调用新的入口：`InstCompare`、融合比较跳转的兜底分支、
  `InstCompareLocalLocalJumpFalse`，以及协程切片里的热路径副本。与常量比较的指令不涉及两个
  实例，没有改动。JIT 的录制器遇到对象比较即中止记录，编译后的代码里没有对象比较，JIT 不需要
  改动。
- `list.unique()`：列表中存在所属类定义了 `__equals` 的实例时，逐个比较元素并保留每组相等元素
  中第一个出现的元素；其余情况维持哈希集合的快速路径。

## 守卫

- `tests/class/test_class_equals_operator.al`：值相等、身份比较、同一个实例不调用方法、只有
  左操作数的方法被调用、热循环、异常传播、非 `bool` 返回值、让出的方法。
- `tests/list/test_list_equals_methods.al`：`unique()`、`contains()`、`index()`、`count()`、
  `remove()` 对定义了 `__equals` 的实例生效，没有这类元素时维持原行为。
- `tests/SPEC/4_operators/4_comparison/1_eq/test_instance_equals.al`、
  `tests/SPEC/9_list/7_methods/18_unique/test_equals_unique.al`、
  `tests/SPEC/7_class/10_private/test_equals_convention.al`：SPEC 的薄测试。
- 守卫里的 `__equals` 读取另一个实例的私有成员，同时验证 #468。

## 验证记录（macOS arm64，release 构建，2026-12-21）

- 两个守卫在 JIT 开启和 `--jit=disable` 两种模式下都通过。
- 聚焦套件 `bash tests/run.sh --only gc,array,jit,class,list,operators,time,codec,digest,uuid,random --spec --fresh`：
  七轮（默认、单执行器、强制并行、调度压力、GC 压力、GC 环收集、GC 全量取证）中，与本次改动有关的
  类目全部通过；SPEC 套件 460 项在 gc 的各轮里通过。失败只有两项，都与本次改动无关：`codec.names()`
  的两个既有测试需要随 #474 更新（已更新），以及 #529 的 `fs.walk` 泄漏守卫。
- 基准对照（`bash benchmark/run.sh --al-only --c-only`，同一台 macOS arm64 机器，修复前后的
  二进制各跑一次，前一个数是修复前）：对象比较所在的热点项没有变慢。`loop/for_range_n`
  7 毫秒对 5 毫秒，`func/recursive_local` 1979 毫秒对 999 毫秒，`list_index` 65 毫秒对 65 毫秒，
  `class_instantiate` 388 毫秒对 388 毫秒。

## 审计方验收记录（2026-12-30）

守卫 `tests/class/test_class_equals_operator.al`、`tests/list/test_list_equals_methods.al` 直跑通过；比较位点收敛到同一实现，中英文 SPEC §4.2 同步。
