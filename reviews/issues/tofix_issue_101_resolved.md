# tofix_issue_101 — 内置异常层级全量可构造

- **根因**: NativeClassRegistry 只注册了根类 Exception；编译器 declaredClasses_ 与 VM 工厂均没有层级子类
- **修复**: RegisterException 遍历 vm.h 的 ExceptionHierarchy（单一真值源，排序保证符号池确定性），为每个类注册同名原生类工厂；TimeoutError 的重复条目勘误为单一父类 OSError（与生效语义一致）
- **验证**: tests/exception/test_typed_exception_constructors.al 与 test_generator_type_and_refire.al 的子类段；清空 .alc 后重验（无发布版本，不考虑旧缓存兼容）
- **验收**: resolved（蓝军回归通过：test_typed_exception_constructors 形态断言通过，#95 批次全量回归无退化，记录见 stage75_coro_report.md §9。本档案于 2026-10-01 随台账卫生工作更名）
