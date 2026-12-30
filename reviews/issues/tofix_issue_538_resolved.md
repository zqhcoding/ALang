# tofix_issue_538 — pop/remove 交出的子容器永久携带父观察器

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-20 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_538_observe_detach_ghost_events_20261219.md`

## 根因

`NotifyContainerWrite` 无条件 `PropagateObserversToChild(container, newValue)`，而
pop/remove 的删除事件把**被移除的元素**作为 newValue 传入——刚离开容器的子容器
立即被写回父观察器（fill-if-absent 写入函数对象 + tracked 旗标），此后对脱离子容器
的每次变更都上报父回调（幽灵事件源）。

## 修复（`lang/c/vm/core/ops/attr.cc` + 各删除事件点）

1. `NotifyContainerWrite` 增加 `detachChild` 参数：删除类事件（pop/remove）走
   `DetachObserversFromChild` 而不是 propagate。
2. `DetachObserversFromChild`：按函数对象身份清除继承副本（propagate 的
   fill-if-absent 只写入父的函数对象，身份比较区分继承副本与子容器自行登记的
   观察器）；两组都空时清 tracked 旗标。子容器自行登记的观察器（与继承来的
   函数对象不同）继续生效。
3. 12 个删除事件点传 detach：dict pop/remove、list pop/remove、set pop/remove、
   下标式 pop 内联路径（call.cc 六处）。

## 守卫

`tests/dict/test_container_observe_detach_ghost.al`（审计方守卫，未改动）：脱离子
容器 append 不再触发父观察器，转绿。

## 规范

`SPEC_zh.md` 与 `SPEC_en.md` §12.4 子容器一节补条：pop/remove 交付脱离（继承观察器
脱离，自登记观察器继续生效）；"子容器获得的观察器不随父容器移除"条目不变（该条
讲的是父观察器移除，不是子容器脱离）。

## 验证记录（macOS arm64，release 构建，2026-12-20）

- 守卫修复前 RED（events 2→3）、修复后 PASS。
- 回归：reentrancy 与 read-throw parity 守卫直跑绿；list、dict、set 类目聚焦
  套件 `--fresh` 六轮全绿（含 observe_spec、weak containers、事件计数类用例）。

## 待审计方

- 两台远端主机的 list/dict/set 类目复跑在修复批次 bundle 验证轮执行。

## 平台维度（2026-12-20，Windows 实机轮）

Windows 主机（MSVC x64，bundle b3）守卫直跑：`test_container_observe_detach_ghost.al`
PASS（脱离语义在 Windows 臂成立）。

## 审计方验收记录（2026-12-30）

审计方守卫 `tests/dict/test_container_observe_detach_ghost.al`（未被改动）直跑通过；clear 的归属另立 #590。
