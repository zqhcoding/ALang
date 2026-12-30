# Issue #538: [container·中低] pop/remove 交出的子容器永久携带父观察器：脱离后的变更加报父回调

- 类别：可追踪容器
- 风险：中低（幽灵事件源：依赖追踪器收到已脱离容器的变更事件）
- 日期：2026-12-19
- 状态：resolved（2026-12-30 审计方验收通过）
- 原状态记录：tofix（2026-12-20 开发方修复完成，待审计方验收；修复记录见 reviews/issues/tofix_issue_538.md）

## 现象（实测，macOS arm64 release）

```al
d = {"items": []}
d.observeWrite(function(c, op, k, nv, old) { events.append(op) })
child = d["items"]
child.append(1)          # 事件 +1（正确）
popped = d.pop("items")
n = len(events)
popped.append(2)         # 事件 +1 —— 已脱离容器仍触发父回调
```

`NotifyContainerWrite` 无条件 `PropagateObserversToChild(container, newValue)`，各 pop/remove 臂把被删元素作为 newValue 传入，子容器的 tracked 标志无清除路径。SPEC"子容器"一节只定义了读交出语义，删除交出未定义。

## 复现测试用例

`tests/dict/test_container_observe_detach_ghost.al`（守卫已写入仓库，当前 RED：`a detached child must not fire the parent observer: events grew from 2 to 3`）。

## SPEC 引用

§12.4（观察器传播面：读交出传播有定义；删除交出未定义——按主流语义脱离即解除）。

## 源码证据

`lang/c/vm/core/ops/attr.cc:99`（无条件传播）+ `dict_methods.cc:126/138`、`list_methods.cc`、`set_methods.cc` 的 pop/remove 臂。

## 修复方向

删除类事件不向被移除值传播观察器，或传播时带 detach 语义（子容器 tracked 标志清除）。SPEC 补写删除交出语义。
