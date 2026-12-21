# Issue #457: [语言运行时/中] 可追踪的容器（读写观察）

- **分类**: 语言运行时（容器 / 属性访问，SPEC §9 容器、§11 字典）。这是一张能力演进需求单，不是缺陷。
- **风险**: 中。现行为与当前 SPEC 一致；扩展触及虚拟机的容器读写主路径，必须保证未启用观察时零额外开销。
- **日期**: 2026-12-10
- **状态**: resolved（2026-12-19 审计方验收通过，见 `reviews/issues/tofix_issue_457_resolved.md`）。原状态记录：open

## 需求（目标语义）

用户代码能够观察列表和字典的读取与修改。观察分两类，下游框架两者都需要：

- **读观察**：记录"读取了哪些键、下标、属性"，用于依赖追踪（界面只依赖它读过的状态）；
- **写观察**：变更发生时通知注册的回调（状态变化触发界面更新）。

期望可追踪的操作（示意）：

```al
state = {"items": [], "name": ""}

state.name = "x"              # 点号写（现状即 d["name"] = v 的语法糖）
state["items"].append(1)      # 方法增删
state["items"][0] = 2         # 下标写
state["items"].pop()          # 方法删除
```

嵌套要求：从可追踪容器读出的子容器也纳入追踪（惰性），保证深层状态的整体替换与
原地修改都能被看到。

参照：Vue 的深层响应式建立在 JavaScript 的 `Proxy` 机制上，容器的每次读写都经过可
拦截的入口；Solid、Svelte、Compose 用各自的机制达到同等效果。ALang 目前没有任何
等价入口。

## 现状（实现事实，2026-12-10 核对）

- 下标读 `VM::InstLoadSubscript`（`lang/c/vm/core/ops/attr.cc:921`）与下标写
  `VM::InstStoreSubscript`（同文件 `:1429`）直接读写容器存储，没有调用用户代码的入口。
- 字典的点号读写是字典条目的语法糖：`d.k` 等价 `d["k"]`，`d.k = v` 等价
  `d["k"] = v`（`attr.cc` 中 `InstStoreAttr` 的 `dictData` 分支有明确注释）。
- 容器方法是内置方法，同样直接改存储：列表的 `append`/`push`、`pop`、`insert`、
  `remove`、`clear`（`lang/c/vm/core/builtin/list_methods.cc`）；字典的 `put`/`insert`、
  `pop`、`remove`、`clear`（`lang/c/vm/core/builtin/dict_methods.cc`）。
- 自定义类无法模拟容器：除 `__finalize` 外没有可识别的特殊方法名，也没有运算符
  重载，因此无法用用户类实现可观察容器并继续使用 `len()`、下标、`for-in`、切片等
  容器语法。
- 虚拟机内没有任何容器读写通知钩子。

## 候选方案（由 ALang 侧定夺）

1. **Proxy 式包装对象**：`proxy(target)` 返回透明包装，读写经过钩子转发。Vue 的
   深层响应式即建立在此机制上。需要定义包装与原对象的关系、`len()`/迭代/切片/
   方法调用在包装上的行为、相等语义与 GC。
2. **内置容器的对象级观察**：容器可注册观察回调（例如 `observe(fn)`），虚拟机的
   全部读写路径（下标、点号糖、内置方法）统一调用；读观察与写观察分离。
3. 两者兼有。

无论采用哪种方案：

- 未启用观察的容器，行为与性能必须与现状完全一致（热路径零额外检查或可忽略）。
- JIT：追踪录制遇到观察容器时退回解释器，与属性访问器单的处理原则一致。

## 影响分析

虚拟机的容器读写处理函数；内置容器方法；`len()`、迭代、切片；GC（包装对象与目标、
观察回调的引用关系）；JIT 录制；字节码缓存（如新增指令或包装对象类型需进序列化
与构建指纹）。

## 验收建议

`tests/` 下新增用例：

1. 全部变更路径触发写观察：`append`/`push`/`pop`/`insert`/`remove`/`clear`、下标写、
   字典条目写（含点号糖）、`put`/`insert`；
2. 读观察记录被读取的键、下标与属性；
3. 嵌套容器惰性纳入追踪，深层修改可见；
4. 未启用观察的容器行为与性能与现状一致（既有容器相关基准不回退）；
5. JIT 路径验证（录制遇观察容器退回解释器）；
6. GC 安全（包装与目标、回调的生命周期）；
7. SPEC 增补条款与实现一致。

## 验收意见（需求方，2026-12-14）

开发方已按方案二实现（`tofix_issue_457.md`），需求方基于 2026-12-14 构建的部署二进制验收。

已核对通过：登记与移除、写入事件的全部路径（下标写、点号糖、`put`/`merge`、集合 `add`、
增删与清空携带被删元素）、下标与点号读取、列表方法读取（`map`/`join`/`slice`/`contains`）、
字典读取（`keys`/`values`/`items`/`get`/`contains`）、for-in 迭代、子容器自动纳入追踪
（读出与写入两条路径）、回调重入规则；`tests/list/test_container_observe*.al`、
`tests/native_module/test_api_probe_container_observe.al`、`tests/jit/test_container_observe_trace.al`、
`tests/gc/mem_suite/src/mem_container_observe.al` 全部通过。

### 未通过项：原生实现的读取不触发读取事件

对登记了读取观察器的容器，下列读取的事件数实测都是 0。这些读取的结果依赖容器内容或长度，
依赖追踪却观察不到，状态变化后界面会保持旧值——正是读观察要解决的问题。

| 对象 | 实测不触发事件的读取 |
|---|---|
| 列表 | `len(c)` 与 `c.len`、`min`、`max`、`sum`、`sorted`、`reversed`（消费元素时）、`any`、`all`、`enumerate`、`zip`、内建 `map`、内建 `filter`、`iter` 与 `next`（消费元素时）、`repr`、`json.dumps`、`list(c)`、`c + [x]` |
| 字典 | `len(c)`、`repr`、`str`、`json.dumps` |

对照组（按 SPEC §12.4 触发事件，实测正确）：下标读、点号读、for-in、列表方法
`map`/`join`/`slice`/`contains`、字典的 `keys`/`values`/`items`/`get`/`contains`。

复现（`al --code '<代码>'` 运行，或存为文件）：

```al
import json
cnt = {"n": 0}
function Count(label, fn, isDict) {
  c
  cnt["n"] = 0
  if isDict {
    c = {"a": 1, "b": 2}
  } else {
    c = [3, 1, 2]
  }
  c.observeRead(function(x, key) {
    cnt["n"] = cnt["n"] + 1
  })
  fn(c)
  <: label + "=" + str(cnt["n"]) + " "
}
Count("len", function(c) { return len(c) }, false)
Count("min", function(c) { return min(c) }, false)
Count("sorted", function(c) { return sorted(c) }, false)
Count("iter", function(c) { t = 0
  for v : reversed(c) { t = t + v }
  return t }, false)
Count("json", function(c) { return json.dumps(c) }, false)
Count("forin", function(c) { t = 0
  for v : c { t = t + v }
  return t }, false)
Count("D.len", function(c) { return len(c) }, true)
Count("D.json", function(c) { return json.dumps(c) }, true)
<: ""
```

实测输出：`len=0 min=0 sorted=0 iter=0 json=0 forin=3 D.len=0 D.json=0`。

期望：读取观察器登记之后，任何结果依赖容器内容或长度的读取都触发读取事件，无论该读取由
虚拟机指令、容器方法还是内建函数完成。`len` 触发一个事件，键的取值由开发方定义并在
SPEC §12.4 写明，让下游能表达"结果依赖容器长度"。

### 验收标准

1. 上表中的每个读取都触发事件，事件覆盖它实际读取的元素；`len` 触发一个事件；
2. 未登记观察器的容器，上述读取的性能与现状一致（既有容器基准不回退）；
3. 新增守卫用例覆盖上表每一项（建议 `tests/list/test_container_observe_native_reads.al`）；
4. SPEC §12.4 的读取事件表与实现一致，"len 不触发事件"等例外按新行为改写。

### 补充说明（不阻塞验收）

写事件不带旧值，也不区分新键插入与已有键更新：`d["a"] = 1`（键已存在、值相同）与
`d["b"] = 2`（新键）的事件完全相同。下游依赖追踪因此做不了同值跳过与按键精确失效，
只能按容器整体失效。若后续增强，建议写事件携带旧值，插入与更新用不同的操作名。
