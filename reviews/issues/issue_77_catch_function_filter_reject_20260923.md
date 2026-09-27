# Issue #77 — `catch e : function` 解析拒绝（SPEC 类型过滤清单含 function）

- **分类**: 解析器 / SPEC-实现差距
- **风险**: 低
- **日期**: 2026-09-23
- **状态**: resolved（2026-09-27 蓝军验收通过，守卫转正；修复提交见 git log）

## 复现测试用例

- `tests/exception/test_catch_function_filter.al` — **RED 守卫**（整文件编译失败）：`catch e : function` 应可编译并匹配抛出的函数值。

## 现象

`try { throw fn1 } catch e : function { }` → 编译期 `expected type name after : in catch`（parser.cc:1977 路径）。

## SPEC 引用

- `A_LANG_SPECIFICATION.md` §18.1.5（行 12921-12923）：`Type` 可为值类型名清单**明文包含 `function`**（`str、int、float、bool、list、dict、set、bytes、void、function、class、module、tensor、type、exception、coro、graph`）。

## 源码证据

- `lang/c/parser/parser.cc:1977` 附近 `ParseTry` 的 catch 类型名解析仅接受类型名 token 集合，`function` 为关键字 token 不在集合内。

## 危害

- SPEC 承诺的过滤器形态不可用；同族标量名（str/int/…）正常，清单仅 `function` 缺口。

## 修复建议

二选一：(a) 解析器接受 `function` 关键字作为过滤类型名，`InstTypeCheck` 已有 `SlotFunction → "function"` 映射，补齐即通；(b) 若有意不支持，修订 SPEC §18.1.5 清单并在报错消息中给引导（与 #83 的引导性错误同策略）。
