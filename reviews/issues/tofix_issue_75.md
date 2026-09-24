# tofix Issue #75: typed catch 容器/类实例过滤器失效

- **修复**: 2026-09-24
- **对应 issue**: `issue_75_typed_catch_container_filter_miss_20260923.md`
- **状态**: tofix（待蓝军验收）

## 根因与修复

`VM::InstTypeCheck` 非 `SlotException` 分支用 `GetSlotTypeStr` 做精确字符串
比较：list/dict/set/类实例全部是 `SlotObject` 载体，得到 `"object"`，与
`"list"` 等过滤器恒不相等。而用户可见的 `type(e).name` 走另一条解析链
（按 `listData/setData/dictData` 细分 + 类代码名），两条类型命名链分叉。

修复（`lang/c/vm/vm.cc` + `lang/c/vm/vm.h`）：

1. 新增 `VM::ObjectTypeMatchesCatchFilter`：SlotObject 分支镜像 `type()`
   的解析顺序（listData → list、setData → set、dictData → dict、
   CodeModule → module、CodeClass → 类名、其余 → object）。
2. SPEC §18.1.5 规则 2「类型匹配 = type(e) 是声明类或其子类」：类实例沿
   `baseClassNames` + `FindBaseClassCodeIndex`（跨模块感知）走祖先链匹配，
   带 visited 集合防环。
3. `SlotNativeFunc` 单列：`type(e).name` 对原生函数值报告 `"function"`
   （§18.6），过滤器与之一致（`GetSlotTypeStr` 的 `"native"` 不再参与
   过滤器比较）。标量分支维持 `GetSlotTypeStr` 精确比较不变。

守卫通过后实测附带确认：`catch e : int` 对 bool 仍不匹配（严格类型，与
stage7a 观察项 ④ 一致）；`throw }` 裸重抛路径不受影响。

## 验证记录（红方）

- 守卫 `tests/exception/test_typed_catch_container.al` 转正（list/dict/
  set/Plain 类四形态全过）。
- 既有异常面回归：test_catch_order_mro / test_exception_types /
  test_multi_catch / test_rethrow_preserves_type 等全绿。
