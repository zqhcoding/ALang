# 439 — [builtin/低] isinstance 第二参接受字符串类型名，偏离 (any, TypeDesc) 签名

分类：内置函数（类型面宽松分叉）。风险：低。日期：2026-12-07。状态：resolved（2026-12-10，提交 `869f525af`）。

## 现象

`isinstance(1, "int")` 返回 `true`。内置表与类型章约定签名为 `(any, TypeDesc) -> bool`——第二参是类型
描述符（`int`/`str`/类对象），字符串不是 TypeDesc。现状把与类型名同名的字符串也当作类型接受，属于未
文档化的宽松形态：与 `getattr`/`setattr` 等对非约定类型的严格拒绝（TypeError）不一致，且掩盖把变量
误传为名字字符串的笔误（`isinstance(x, "MyClass")` 恒按字符串名解析，改类名后静默失配）。

## 复现（macOS arm64，当前树）

```sh
output/bin/al -e '<: isinstance(1, "int")'   # true
output/bin/al -e '<: isinstance(1, "no-such-type")'   # false（字符串名查表）
```

实测第二参为字符串时按类型名查表返回 bool；第二参为 int（如 `isinstance(1, 1)`）等非 TypeDesc 非
字符串形态的行为需顺带核对（预期 TypeError）。

## 契约方向

第二参非 TypeDesc 一律 `TypeError`（对齐 getattr 族严格性）。若确需按名查询，单独文档化
`isinstance(x, "name")` 形态并同步 SPEC——二选一，不作双轨。

## 关联

P6 首批守卫 `tests/builtin/test_builtin_arity_matrix.al`（arity 面）与
`tests/builtin/test_builtin_type_matrix.al`（类型面）已覆盖其余矩阵面。本分叉已加入
`tests/builtin/test_builtin_arity_matrix.al`，字符串类型描述符现在抛出 `TypeError`，
合法的 `TypeDesc` 形态保持通过。

## 修复与验证

`isinstance` 的第二参数为字符串时立即抛出 `TypeError`，不再按名称查表。builtin
守卫通过，消息为 `isinstance() second argument must be a type descriptor`。
