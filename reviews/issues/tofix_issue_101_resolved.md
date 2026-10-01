# tofix_issue_101 — 内置异常层级全量可构造

- **根因**: NativeClassRegistry 只注册了根类 Exception；编译器 declaredClasses_ 与 VM 工厂均无层级子类
- **修复**: RegisterException 遍历 vm.h ExceptionHierarchy（单一真值源，排序保证符号池确定性）为每个类注册同名原生类工厂；TimeoutError 重复键目勘误为单一 OSError 父类（与生效语义一致）
- **验证**: tests/exception/test_typed_exception_constructors.al + test_generator_type_and_refire.al 子类段；.alc 全清重验（无发布版本，不考虑旧缓存兼容）
- **验收**: resolved（蓝军回归通过：test_typed_exception_constructors 形态断言过，#95 批次全量回归无回归，stage75_coro_report.md §9 在案；本档案 2026-10-01 随台账卫生改名义）
