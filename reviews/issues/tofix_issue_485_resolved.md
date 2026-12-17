# tofix_issue_485 — 交出子容器的各条读取路径统一向子容器传播观察器

- **状态**: tofix（2026-12-16 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_485_trackable_child_handout_propagation_20261216.md`

## 根因

向子容器传播观察器的调用只写在下标读取路径里：`VM::InstLoadSubscript` 的字典分支与列表分支，以及
模块 API 的 `ApiListGet`。其余读取方式各自调用 `NotifyContainerRead` 发出父容器的读取事件，然后把
元素直接作为结果返回，没有调用 `PropagateObserversToChild`。传播没有一个统一的入口，每一条把元素
交给用户代码的路径都要单独记得调用它，#457 最初只在下标读取路径上写了这一步。

## 修复

- 新增 `VM::NotifyContainerElementRead(container, key, element)`。它先发出读取事件，元素是列表、字典
  或集合时，再把容器的观察器登记到这个元素上。规则是：把元素交给用户代码的读取路径（方法返回值、
  回调实参、循环变量、迭代器产出）调用这个函数；只在内部消费元素的读取路径（扫描、渲染、批量拷贝）
  继续调用 `NotifyContainerRead`，只发事件。
- 改为调用新函数的路径：字典的点号读取和下标读取；列表的下标读取、`for-in`、`first`、`last`，
  `map`、`filter`、`reduce` 传给回调的元素；字典的 `get`（含解释器里的两条快速路径）、`values`、
  `items`，以及   `map`、`filter`、`reduce` 传给回调的值；`AdvanceIterator` 的列表迭代与反向迭代，
  `iter`/`next`、`reversed`、`enumerate`、`zip`、内建 `map`/`filter` 都经由它取值。
- `get` 遇到不存在的键时只发出读取事件。默认值不是字典的元素，容器类型的默认值不获得观察器。
- `for-in` 与两个列表迭代器改为在读取事件之前拷贝元素。交给循环或调用方的值就是得到观察器的那个值。
- 写入路径和下标读取路径里三处手写的"值是容器才传播"判断并入 `PropagateObserversToChild` 新增的
  按值重载，行为不变。
- 字典 `reduce` 不带初值时，第一个条目的值直接成为累加器，原先对这个条目不发读取事件，也不传播
  观察器。现在它与其余条目一样调用新函数，与列表 `reduce` 的行为一致。这是修复过程中由新增守卫
  发现的，`tests/dict/test_container_observe_child_handout.al` 中不带初值的 `reduce` 一处断言在补上
  之前失败，事件列表为空。
- 行为不变的部分：切片、`copy`、`merge` 的源侧、`min`/`max`、`contains`/`index`/`count` 扫描、
  `join`/`toString`/`flatten` 仍然只发读取事件，不向子容器传播；切片等操作产生的新容器不带观察器。
- 当时没有处理的部分：模块 API 的 `ApiListIter` 和 `ApiDictIter` 交给原生回调的元素不传播观察器。这部分另记为
  `reviews/issues/issue_496_module_api_iter_handout_unobserved_20261217.md`，已随该单修复。
- SPEC 不需要修改，实现向"子容器"一节的现行条文对齐。

## 守卫

- `tests/SPEC/12_set/4_trackable/test_observe_child_handout_propagation_spec.al`：缺陷单的复现用例，
  由审计方提交，未作修改。修复前在点号读取一处断言失败，修复后通过。
- `tests/list/test_container_observe_child_handout.al`（新增）：`for-in`、`map`、`filter`、带初值与不带
  初值的 `reduce`、`iter`/`next`、`reversed`、`first`、`last`、`enumerate`、`zip`、内建 `map`/`filter`
  的交出；交出后对子容器的写入；字符串子列表；两层嵌套的遍历。另有两个对照：子容器自带的观察器
  不被覆盖；移除父容器的观察器之后，子容器的观察器继续生效。
- `tests/dict/test_container_observe_child_handout.al`（新增）：点号读取、`get`（含键不存在时返回默认
  值）、`values`、`items`、带初值与不带初值的 `map`/`filter`/`reduce`；交出后对子容器的写入；两层
  嵌套的遍历与行内字段的写入；对照同上。

## 验证记录（macOS arm64，2026-12-16）

- 修复前复现用例失败，输出为
  `AssertionError: dot-read hand-out: the child read raises its event, got [R:items@parent=true]`。
  修复后通过。
- `bash tests/run.sh --fresh --only list,dict,jit --spec`：主轮 133/133，SPEC 套件 449/449；单 worker
  轮 133/133，SPEC 套件 449/449；强制并行轮 132/132。
- `bash tests/run.sh --fresh --only array,control_flow,functions,native_module,set,json`：主轮 179/179，
  单 worker 轮 179/179，强制并行轮 179/179，压力轮 25/25。
- 最后补上"`get` 的键不存在时默认值不传播"之后重跑：`bash tests/run.sh --fresh --only dict,list` 三轮
  各 47/47；上面三个守卫用 `output/bin/al --bytecode-cache=disable` 直接运行通过。
