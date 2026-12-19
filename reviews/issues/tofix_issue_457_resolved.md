# tofix_issue_457 — 可追踪容器（读写观察）落地

- **状态**: open（2026-12-10 开发方实现；2026-12-12 按审计意见修订；2026-12-14 需求方验收退回：原生实现的读取不触发读取事件，见需求单"验收意见"一节；2026-12-14 开发方补齐原生读取路径，待需求方复验；2026-12-15 按需求单"补充说明"交付写事件旧值与插入/更新区分，见下文"写事件旧值（2026-12-15）"）
- **对应需求单**: `reviews/issues/issue_457_trackable_containers_20261210.md`

## 写事件旧值（2026-12-15）

按需求单"补充说明（不阻塞验收）"交付，经需求方确认的两点语义：字典写入按"键是否存在"
统一报 `add` / `set`（不再出现 `put`、`merge` 这两个操作名），集合对已存在元素 `add`
不触发事件。

- 回调签名：`fn(container, op, key, value, oldValue)`。`oldValue` 是被替换的值：字典已有键
  与列表已有下标传旧值；新键插入、列表补位写、`append`/`insert`/`pop`/`remove`/`clear`/`sort`/
  `reverse` 传 void。声明少于五个参数的回调照常工作（`CallSlotFunction` 路径不检查参数个数）。
- 覆盖全部写入口：下标写、点号糖写、`put`、`merge`（逐键值对）、集合 `add`、方法分发快路径
  （InstCallMethod / InstCallMethodImm / InstLoadLocalCallMethodImm / InstCallBuiltinMethod），
  以及模块 API 的 ListAppend / DictPut / SetAdd。字典各写入口在写入前以 `ContainerTracked`
  为条件做一次 `entries.Find` 取旧值，未观察的容器不增加开销。
- 集合 `add`：`FlatHashSet::Insert` 的返回值为准，仅在元素实际插入时触发事件。
- JIT：`JitLoadSubscriptDict` / `JitStoreSubscriptDict` 增加被观察判断（读 `kContainerTrackedFlag`），
  命中时置 side exit，由解释器带事件重执行；"trace 编译后才开启观察"之外的最后一个绕过通道关闭。
- 集合 `.len` 属性补上 `#len` 读取事件（与列表、字典一致）。
- SPEC_zh 与 SPEC_en 的 §12.4 写明回调参数、操作表与规则；`tests/SPEC/12_set/4_trackable/`
  两个用例覆盖事件表每一行（`test_observe_spec.al` 的 len 断言按 SPEC 修正为 `#len` 事件）。
- 新增 `tests/list/test_container_observe_write_events.al`（全部字典写形式的新键/已有键、旧值
  生命周期、整数存储子列表、集合重复 `add`、少参数回调）、`tests/jit/test_container_observe_jit_dict_store.al`
  （编译后的 trace 对被观察字典写入仍触发事件且带旧值）；`test_api_probe_container_observe.al`
  覆盖原生 `DictPut` 的两种键状态与原生 `SetAdd` 的重复元素；mem_suite 的 `mem_container_observe.al`
  增加旧值引用的阶段。
- 基准影响：A/B 对比改动前同机同小时的测量，`exception/try_catch_hot`、容器类基准均在噪声带内
  （见 `docs/agents/baselines.md` 2026-12-15 一节）。

## 设计（需求单中的方案二）

机制：容器自带观察钩子（数据结构级懒分配 `ContainerObservers` 载荷：writeFn/readFn 两个
Slot）+ `GcHeader::sweepGrace` 空闲位 13（`kContainerTrackedFlag`）作零成本 tracked 判位。
观察状态放在容器自身：任何别名、任何访问形态天然全部经过。

API：容器方法 `observeWrite(fn)` / `observeRead(fn)`（传 void 清除，返回容器自身支持链
式）。未启用观察 = 一个 header 位判断（可预测分支）。

## 覆盖面（写入观察）

下标写、点号糖写（InstStoreAttr 的 dictData 分支）、三个方法分发点的 append/pop 快路径
（InstCallMethod / InstCallMethodImm / InstLoadLocalCallMethodImm）、HandleListMethod
（append/push/pop/insert/remove/clear/sort/reverse）、HandleDictMethod（put/pop/remove/clear/merge）、
HandleSetMethod（add/remove/pop/clear）、CallBuiltinMethod 的 put/add 入口，以及模块 API 的
ListAppend、DictPut、SetAdd。模块 API 引发的写入在原生调用内部同步执行回调，SPEC 写明回调不得阻塞。
删除类操作的事件值参数传被删除的元素；一次删除多个元素的操作只触发一个事件，键和值都是 void。

## 覆盖面（读取观察，2026-12-14 补齐原生路径）

原生实现的内容/长度读取现在也触发读取事件（此前绕过了通知辅助，实测事件数为 0）：

- `len` 与 `len` 属性（list/dict/set 三个分支与快慢两条属性路径）：一个事件，键为 `"#len"`（`NotifyContainerLen`），
  让下游能表达"结果依赖容器长度"。
- `min`、`max`、`sum`：元素循环内逐个触发（下标为键）。`any`、`all`：按判定顺序逐个触发，短路后停止，
  事件覆盖实际读取的元素。
- `sorted`：复制前对整个容器触发逐元素事件（`NotifyContainerContentRead`）。
- 列表拼接 `c + [x]` 与 `c1 + c2`（`InstBinaryAdd` 列表分支）：两侧容器各触发逐元素事件。
- `repr`：渲染的每个容器逐层触发（`ReprValue` 的 list/dict/set 三分支）。`str`：最外层容器触发
  （渲染走非成员格式化器，无法逐层；SPEC 写明与 repr 的差异）。字典方法的 `toString` 与集合方法的
  `toString`：渲染前逐元素触发（列表方法此前已覆盖）。
- 内建 `iter`/`next`/`reversed`/`enumerate`/`zip`/`map`/`filter` 的消费：`AdvanceIterator` 在
  容器类迭代器每次产出元素时，对源容器触发事件。为此 `Iterator` 增加 `ownerObj` 字段（容器对象层，
  与 container 数据层配对的 GC 引用，三处 GC 面同步），通知需要对象层拿 tracked 标志与观察器载荷，
  回调的容器参数也来自它。弱容器快照没有对象包装，不触发。
- `list(c)`：容器作为单元素包装（不展开），对该容器触发一个事件，键为 `0`。
- `json.dumps`：经模块 API 的 `ListIter`/`DictIter`/`SetIter` 遍历，三处在迭代时触发逐元素事件。

`tests/list/test_container_observe_native_reads.al` 按需求单验收表逐项断言事件数与键值；
`test_container_observe_coverage.al` 的 len 守卫与 `test_container_observe_temporary.al` 的回调内
自读断言按新契约改写（len 现在触发 `#len` 事件，回调内读自己触发重入错误）。

## 覆盖面（读取观察）

每读取一个元素触发一次读取事件，事件的键是该元素的下标或键。覆盖范围：下标读（list/dict）、点号糖读
（InstLoadAttr 的 dict 分支）、get/contains/has/first/last/index/count、for-in 迭代（InstForInAdvance）、
map/filter/reduce/slice/flatten/unique/join/toString/keys/values/items 取快照时，以及 call.cc 中 dict 与
set 的 get/contains 快路径。（最初的 len 行为后来按需求单意见改为触发一个 `#len` 事件，见上一节。）

## 重入

每个执行上下文维护“正在通知的容器”集合。回调执行期间，同一个容器再次触发事件时抛出 RuntimeError，
错误在触发事件时抛出，引发这次事件的操作已经生效。回调可以读写其他容器。

## 嵌套追踪

从已登记观察器的容器中读出子容器，或者把一个容器写入这样的容器时，父容器的观察器挂到子容器上
（PropagateObserversToChild，读路径与写路径都触发）。子容器的观察器不随父容器移除。切片等产生新容器的
操作不共享 observers 指针。

## GC

观察器闭包 Slot 入两个 GC 面：ForEachGcChild（标记）和 SweepLiveScanChildren（手工维护的同步版本）。
List、Dict、Set 的析构函数负责释放观察器对象；ClearChildSlots 保留原有的槽位释放。注册
observeWrite/observeRead 时强制 `FlushIntElements`（tracked intMode 列表必须入环收集候选）。
mem_suite 的 mem_container_observe 用例验证观察器闭包和引用环可以被回收。

## JIT

录制器遇 tracked 接收者 Abort（load_subscript.tracked / store_subscript.tracked）。容器从未追踪变为
追踪时，SetContainerTracked 调用 EvictJitTracesForDebug 驱逐已编译的 trace（Attach 与 Propagate 都经过
它），防止“trace 编译后才开启观察”的绕过。未启用观察的容器只有一个 header 位判断的开销。

## 变更面

`value_types.h`（ContainerObservers + 三容器 observers 字段）、`gc_types.h`（tracked
位）、`gc_children.h`/`gc_destroy.cc`（GC 三面）、`attr.cc`（Notify/Attach/Propagate +
下标读写 + 点号糖钩子）、`call.cc`（三快路径 + BUILTIN_PUT/ADD 钩子）、
`list/dict/set_methods.cc`（observe 方法 + 变异臂 notify）、`trace_recorder.cc`（tracked Abort）。

## 验证记录（macOS arm64，2026-12-10）

- `tests/list/test_container_observe.al`：写观察（下标/点号糖/put/set add）、读观察、
  深追踪（子容器变异可见）、list 变异臂、清除之后事件数为 0。
- `tests/list/test_container_observe_coverage.al`：全部写入和读取入口的事件序列。
- `tests/list/test_container_observe_reentrancy.al`：重入规则。
- `tests/list/test_container_observe_temporary.al`：临时容器在读取事件期间保持有效。
- `tests/native_module/test_api_probe_container_observe.al`：模块 API 的三个写入口。
- `tests/gc/mem_suite/src/mem_container_observe.al`：观察器闭包和引用环的回收。
- `tests/jit/test_container_observe_trace.al`：追踪之前编译的 trace 被驱逐。
- SPEC_zh 与 SPEC_en 的 §12.4 写明登记与移除、写入事件、读取事件、子容器和回调规则。

## 覆盖面（读取观察，2026-12-16 补齐验收表之外的原生路径）

需求方验收标准是"任何结果依赖容器内容或长度的读取都触发读取事件"。除上表已交付的路径外，以下
读取此前也不触发，现已补齐：

- 切片语法 `c[a:b:step]`（`InstLoadSlice`）：先 flush 整数存储，再按产出的每个元素触发（key 为源下标），
  通知完成后才复制（观察回调在自身容器上被重入门挡住，无法改变存储）。
- `~c` 反转拷贝（`InstUnaryTilde`）：复制前逐元素触发。
- 列表方法形式的 `min()`/`max()`/`sum()`（内建函数形式此前已覆盖）。
- 容器方法 `empty()` 与 `bool(容器)`：长度依赖读取，触发一个 `#len` 事件。
- 字典的 `copy`/`map`/`filter`/`reduce`/`slice(keys)`/`join`：逐键或逐条目触发（`slice` 对不存在的键同样
  触发，与 get/contains 契约一致）；`merge(other)` 对源字典逐条目触发读取事件（目标字典的写入事件已有）。
- 集合的 `copy`/`union`/`intersection`/`difference`/`toList`/`map`/`filter`/`join`：逐成员触发；
  `union`/`intersection`/`difference` 两侧都触发。

刻意保留的两个残余（SPEC §12.4 写明）：`print` 与 f-string 插值走非成员渲染路径，无法拿到 VM 句柄，
不触发事件；列表 `flatten` 的嵌套子列表逐元素读取不触发子容器事件——在活迭代中触发子容器事件会让
子容器的观察回调改写外层列表的存储，需要快照协议，暂不引入。

同日其他会话并行交付了互补路径：子容器整数存储的下标读取传播（tofix_issue_482）与模块 API 的
ListLen/ListGet 读取事件（tofix_issue_484）。

验证（macOS arm64 Release）：`tests/list/test_container_observe_native_reads.al` 扩展后全部断言通过
（切片语法、`~c`、方法形式 min/max/sum、empty、bool、字典与集合的全部批读取、merge 的源侧事件），
`test_container_observe_child_int_read.al`、`test_api_probe_container_observe.al`（重建 api_probe_mod.dylib
后）、`test_container_observe_coverage.al` 通过。
