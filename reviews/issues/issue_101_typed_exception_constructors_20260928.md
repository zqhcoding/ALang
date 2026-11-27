# Issue #101: [异常/中] 内置异常层级不能由用户构造：可以 catch 但不能 throw

- **分类**: 异常处理（§18.1.4 / §27 层级）
- **风险**: 中（用户无法抛出与运行时错误同类的类型化异常。typed catch 过滤器对用户代码
  只是"只读"能力）
- **日期**: 2026-09-28
- **状态**: resolved（2026-09-29 开发方修复 f10f8cb4，随 #95 批次合入，审计方验证通过。
  补录档案见 `tofix_issue_101_resolved.md`）

## 现象

`Exception("msg")` 是唯一可构造的原生异常类；`TimeoutError("x")` 报
NameError（undefined module symbol）。而 §18.1.5 类型过滤 catch 支持 §27 层级
全部类名（catch e : FileNotFoundError）。用户能捕获的类型却不能构造，能力不对称。

发现路径：协程生成器 repeat-next() 子类保留用例。该用例原以"无构造器"为由被删除，
经裁定必须保留红（失败态）守卫，以暴露本问题。

## 修复方向（已由开发方实施，见 tofix_issue_101）

全层级类名经 NativeClassRegistry 注册为原生类构造器，工厂按类名生成 ExceptionInfo。
层级表（vm.h ExceptionHierarchy）是构造与 catch MRO（method resolution order，
方法决议顺序）的单一真值源。无参构造时 message 默认为类名。SPEC §18.1.4 同步更新。

## 复现测试

`tests/exception/test_typed_exception_constructors.al` 覆盖构造、typed catch、MRO、
重抛、默认消息五类用例，全部通过；`tests/coroutine/test_generator_type_and_refire.al`
的子类段由原来的失败用例转为通过。
