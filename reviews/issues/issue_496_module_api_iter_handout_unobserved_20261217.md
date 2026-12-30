# Issue #496: [模块 API/低] 原生模块接口迭代交出的子容器不带观察器，GetAttr 读字典条目不触发读取事件

- **分类**: 模块 API（`api->ListIter` / `api->DictIter` / `api->SetIter` / `api->GetAttr`，
  `lang/c/vm/module_api.cc`）。
- **风险**: 低。原生模块通过迭代入口取得调用方容器里的子容器并交回 ALang 代码时，依赖追踪看不到之后对
  子容器的读写；`GetAttr` 读取已登记观察器的字典条目时不发事件。
- **日期**: 2026-12-17
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（开发方发现并修复，待审计方验收）

## 现状（实测，2026-12-17）

#485 把“发读取事件并向子容器传播观察器”统一到 `VM::NotifyContainerElementRead`，虚拟机内建的读取路径都已
改用。模块 API 这边只有 `ApiListGet` 传播（#484），其余读取入口没有跟进：

- `ApiListIter`、`ApiDictIter`、`ApiSetIter` 对每个元素调用 `NotifyContainerRead`，只发事件，元素是子容器时
  不传播观察器；
- `ApiGetAttr` 的字典分支直接返回条目，不发读取事件，也不传播。

## 复现测试用例

`tests/native_module/test_api_probe_container_observe.al` 末尾三节（随修复提交，当前通过）：

- `probe.listIterChild(li)` 经 `ListIter` 把列表里的子列表交回 ALang，之后读子列表，父列表的观察器触发；
- `probe.dictIterChild(di, "items")` 经 `DictIter` 交出条目的值，行为同上；
- `probe.dictGetAttr(ga, "items")` 经 `GetAttr` 读出条目：读条目本身触发一个事件，交出的子容器带观察器，
  键不存在时不触发事件。

修复前第一处断言失败，输出为
`AssertionError: a child handed out by ListIter carries the observers, got []`。

最小复现：

```al
import api_probe_mod as probe

li = [[1, 2]]
liEvents = []
li.observeRead(function(c, key) {
    liEvents.append(str(key))
})
liChild = probe.listIterChild(li)
liEvents.clear()
v = liChild[0]
assert(len(liEvents) == 1, "the parent observes the read of the handed-out child")
```

## SPEC 引用

`SPEC_zh.md` 读取事件表中原生模块接口一行，`SPEC_en.md` 对应行，以及“子容器”一节。

## 源码证据

修复前 `lang/c/vm/module_api.cc`：`ApiGetAttr` 约 1085 行，字典分支直接调用
`ConvertVmSlotToLangSlot`；`ApiDictIter` 约 1236 行、`ApiListIter` 约 1288 行、`ApiSetIter` 约 1347 行，
只调用 `NotifyContainerRead`。

## 修复

见 `reviews/issues/tofix_issue_496.md`。
