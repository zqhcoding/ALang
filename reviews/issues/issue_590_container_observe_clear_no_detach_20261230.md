# issue_590: 容器 clear 移除的子容器仍向父观察器上报事件

- **类别**: 容器 / 可追踪容器（lang/c/vm/core/builtin/list_methods.cc 与 dict_methods.cc 的 clear 分支）
- **风险**: 低（SPEC §12.4 只规定了 pop 与 remove 的脱离规则，clear 的归属需要先定论）
- **日期**: 2026-12-30
- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-30 开发方修复完成，待审计方验收；原状态 open）

## 现象（macOS arm64，release 构建，树 8bbf8df53）

```al
d = {"items": []}
events = []
d.observeWrite(function(c, op, k, nv, old) { events.append(op) })
child = d["items"]
child.append(1)
d.clear()
child.append(2)
println(len(events))
```

输出 `2`。`d.pop("items")` 之后对子容器的修改不再触发父观察器（`tests/dict/test_container_observe_detach_ghost.al`
覆盖并通过），`d.clear()` 之后仍然触发。

## 根因

`list_methods.cc:345-348` 与 `dict_methods.cc:141-145` 的 `clear` 分支逐个移除元素，只发出一次不含被移除子容器的
`clear` 事件，没有对被移除的子容器执行 pop 与 remove 使用的观察器脱离。

## 影响与 SPEC 归属

SPEC §12.4 写明经读取交出并继承父观察器的子容器在 pop 与 remove 之后脱离，没有提到 clear。clear 是一次移除全部
元素，按同一规则它的子容器也应脱离；或者由 SPEC 写明 clear 是例外。两种定论都需要先写入 SPEC，再决定实现。

## 复现测试用例

`tests/list/test_container_observe_clear_detach.al`（当前状态：预期失败，rc=1；守卫按"clear 与 pop 同规则"书写，
SPEC 定论为例外时改写守卫）。

## 复现命令

```
cd <checkout>
output/bin/al tests/list/test_container_observe_clear_detach.al
```

## 修复方向

SPEC §12.4 中英文补写 clear 的归属；若与 pop 同规则，`clear` 分支对携带继承观察器的子容器执行脱离。

## 验收标准

1. SPEC 定论写入中英文。
2. 守卫与 SPEC 定论一致并通过。
