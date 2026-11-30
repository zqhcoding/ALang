# Issue #367: [jit·高] 内联方法体把 int 加/减/乘编成除法；traced 构造器忽略实参绑定类默认值

- **分类**: JIT（错误结果）
- **风险**: 高（内联 callee 的 `a + b` 静默算成除法；循环内 `Point(5,7)` 构造出的对象全部是默认值——两个都是静默错误结果）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P1 批次）

## 现象

1. `TryInlineMethod` 的算术 lowering 里 case 只列了未融合的 `Inst_BinaryMul` 等名字，`Inst_BinaryAddInt/SubInt/MulInt`（typer pass 对注解已知 int 操作数改写产出）落入 else 分支被编成 `IR_DIV_INT/DIV_FLOAT`。仅内联 callee 受影响（主 recorder 对融合名处理正确）。
2. traced `NewObject` 传给运行时助手的实参指针恒为 0，`JitNewObject` 一律绑定 `classCode.constants[i]` 类默认值；解释器按 `initArgs[i]` 绑定。kwarg 字面量构造同面。

## 影响

热循环内联 + 带参构造是常见形状：静默算错/构造错，JIT ≠ 解释器。

## 修复方向

内联算术 case 表补全融合名（或改用统一映射函数）；构造 lowering 传递实参指针并在无实参时才用默认值。守卫：内联方法 int 三运算、带参构造与 kwarg 字面量构造各一守卫，断言 JIT 长循环结果与解释器一致（现 tests/jit 无构造带参用例）。
