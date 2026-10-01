# Issue #101 — [异常/中] 内置异常层级不可用户构造：能 catch 不能 throw

- **分类**: 异常处理（§18.1.4 / §27 层级）
- **风险**: **中**（用户无法抛出与运行时错误同类的类型化异常；typed catch 过滤器对用户代码只是"只读"能力）
- **日期**: 2026-09-28
- **状态**: resolved（2026-09-29 红方修复 f10f8cb4 随 #95 批次合入，蓝军验证通过；见 `tofix_issue_101_resolved.md`——补录档案）

## 现象

`Exception("msg")` 是唯一可构造的原生异常类；`TimeoutError("x")` 报
NameError（undefined module symbol）。而 §18.1.5 类型过滤 catch 支持 §27 层级
全部类名（catch e : FileNotFoundError）——用户能捕获的类型却不能构造，能力不对称。

发现路径：协程生成器 repeat-next() 子类保留用例（该用例原以"无构造器"为由被删除，
经裁定必须保留红守卫暴露问题）。

## 修复方向（已由红方实施，见 tofix_issue_101）

全层级类名经 NativeClassRegistry 注册为原生类构造器（工厂按类名生成 ExceptionInfo），
层级表（vm.h ExceptionHierarchy）为构造与 catch MRO 的单一真值源；无参构造 message
默认类名。SPEC §18.1.4 同步。

## 复现测试

`tests/exception/test_typed_exception_constructors.al`（构造/typed catch/MRO/重抛/
默认消息全绿）；`tests/coroutine/test_generator_type_and_refire.al` 子类段（原红转绿）。
