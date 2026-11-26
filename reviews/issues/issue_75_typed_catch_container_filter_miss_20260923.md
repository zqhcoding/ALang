# Issue #75 — 带类型的 catch 对容器和类实例的类型过滤器失效

- **分类**: VM 运行时（异常类型过滤）
- **风险**: 中
- **日期**: 2026-09-23
- **状态**: resolved（2026-09-27 蓝军验收通过，守卫转正；修复提交见 git log）

## 复现测试用例

- `tests/exception/test_typed_catch_container.al` — **当前预期失败（RED 守卫）**，断言 `catch e : list/dict/set/<ClassName>` 必须匹配对应抛出值。

## 现象

用户抛出容器值或类实例后，对应类型的 catch 过滤器全部 miss，落入默认的 bare catch：

- `try { throw [1] } catch e : list { } catch e { }` → list 过滤器 miss，bare catch 接住，`type(e).name == "list"`
- `catch e : dict` / `catch e : set` / `catch e : Plain`（类实例）同形态 miss
- 标量类型 `str/int/float/bool/bytes` 过滤器全部正常

## SPEC 引用

- `A_LANG_SPECIFICATION.md` §18.1.5（行 12918-12930）：`Type` 可为值类型名 `list、dict、set、bytes…`；规则 2「类型匹配 = `type(e)` 是声明类或其子类」。

## 源码证据

- `lang/c/vm/vm.h:2207` `GetSlotTypeStr`：`SlotObject` 分支返回 `"object"`——list/dict/set/类实例全部是 `SlotObject` 载体。
- `lang/c/vm/vm.cc:18535`（`InstTypeCheck`）：非异常值走 `match = (GetSlotTypeStr(val) == expectedType)` 精确字符串比较 → `"object" != "list"` 始终为 false。
- 对照：用户可见的 `type(e).name` 走另一条解析链（按 `listData/dictData/setData` 细分），返回 `"list"/"dict"/"set"/"Plain"`——两条类型命名链分叉即根因。

## 危害

- SPEC 承诺的类型过滤捕获对容器/类实例完全不可用；用户被迫裸 catch + 手工 `type()` 判断。
- 与 `type()` 内建的结果自相矛盾（catch 里 `type(e).name == "list"` 但 `catch e : list` 不匹配）。

## 修复建议

`InstTypeCheck` 非 `SlotException` 分支：对 `SlotObject` 先解析容器子类型（`listData`/`dictData`/`setData` → `list`/`dict`/`set`）或类名（`Object::className`），再与 `expectedType` 比较；或统一改用与 `type()` 一致的类型名解析函数。
