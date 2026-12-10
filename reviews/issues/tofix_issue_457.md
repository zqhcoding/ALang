# tofix_issue_457 — 可追踪容器（读写观察）落地

- **状态**: tofix（2026-12-10，开发方实现落树，待审计方验收）
- **对应需求单**: `reviews/issues/issue_457_trackable_containers_20261210.md`

## 设计定案（票面方案二 + reactive 身份保持入口，经需求方确认）

机制：容器自带观察钩子（数据结构级懒分配 `ContainerObservers` 载荷：writeFn/readFn 两个
Slot）+ `GcHeader::sweepGrace` 空闲位 13（`kContainerTrackedFlag`）作零成本 tracked 判位。
`reactive(x)` 内建校验 x 为 list/dict/set 后**原样返回**（身份保持，Vue 调用形态，无包装
对象语义负担）。观察状态放在容器自身：任何别名、任何访问形态天然全部经过。

API：容器方法 `observeWrite(fn)` / `observeRead(fn)`（传 void 清除，返回容器自身支持链
式）。未启用观察 = 一个 header 位判断（可预测分支）。

## 覆盖面（写入观察）

下标写（含扩容填 0 路径）、点号糖写（InstStoreAttr dictData 分支）、三个方法分发点的
append/pop 快路径（InstCallMethod / InstCallMethodImm / InstLoadLocalCallMethodImm）、
HandleListMethod（append/push/pop/insert/remove/clear/sort/reverse）、HandleDictMethod
（put/pop）、HandleSetMethod（add）、CallBuiltinMethod（BUILTIN_PUT/BUILTIN_ADD）、模块
API 待后续（worker 线程回调需编组，本实现先覆盖解释器路径并在 SPEC 注明）。

读观察：下标读（list/dict）、点号糖读（经 InstLoadAttr 的 dict 分支）、其余读路径
（get/contains/迭代）为后续扩展，SPEC 注明覆盖契约。

## 嵌套惰性追踪

被追踪容器读出/写入子容器时自动把父观察器集挂到子容器（PropagateObserversToChild，
读路径与写路径双向触发）：`state["items"].append(1)` 深状态全覆盖。

## GC

观察器闭包 Slot 入三个 GC 面：ForEachGcChild（标记）、UnrefChildSlots（RC 销毁）、
ClearChildSlots（sweep 清空 + delete observers）。注册 observeWrite/observeRead 时强制
`FlushIntElements`（tracked intMode 列表必须入环收集候选）。

## JIT

录制器遇 tracked 接收者 Abort（load_subscript.tracked / store_subscript.tracked）；首次
observe 注册时 EvictJitTracesForDebug 全量驱逐已编译 trace（防"trace 编译后才开启观察"
的静默绕过）。未启用观察的容器零额外开销（一个 header 位判断）。

## 变更面

`value_types.h`（ContainerObservers + 三容器 observers 字段）、`gc_types.h`（tracked
位）、`gc_children.h`/`gc_destroy.cc`（GC 三面）、`attr.cc`（Notify/Attach/Propagate +
下标读写 + 点号糖钩子）、`call.cc`（三快路径 + BUILTIN_PUT/ADD 钩子）、
`list/dict/set_methods.cc`（observe 方法 + 变异臂 notify）、`intrinsics.cc`+
`intrinsic.h`+`compiler.cc`（reactive 内建注册）、`trace_recorder.cc`（tracked Abort）。

## 验证记录（macOS arm64，2026-12-10）

- `tests/list/test_container_observe.al`：写观察（下标/点号糖/put/set add）、读观察、
  reactive 身份、深追踪（子容器变异可见）、list 四变异臂、清除语义——全绿。
- 聚焦回归：`--only list,dict,set,jit` 129/129×3 轮全绿（未启用观察的容器行为与编译
  trace 覆盖不变）。
