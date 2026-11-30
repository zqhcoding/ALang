# Issue #369: [jit·中] JIT 守卫缺失家族（局部翻类型/属性与全局 store 忽略状态/下标寄存器污染/零除重放/调试面/孤儿 trace）

- **分类**: JIT（守卫完备性）
- **风险**: 中（多形态静默错误结果或内存错误；触发面较窄但均为 JIT ≠ 解释器）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P1 批次）

## 家族清单

1. `IR_CALL_METHOD_RUNTIME` 的 IR_VOID 结果按原始位存入局部；下一轮以 IR_INT 读回无 tag 守卫（守卫只在 trace 序言发一次）→ 字符串/浮点位被当 int 累加。
2. `IR_STORE_ATTR` helper 失败（bad flatIdx）被忽略：多态接收者每轮静默丢写不 deopt；`IR_LOAD_GLOBAL` 对 IR_PTR/IR_BOOL 结果无 side exit（对象翻字符串后 kPtrMask 掩码误用；未设全局变 false 而非 NameError）；`CompileNewObject` 同样忽略 status。
3. arm64 下标链消耗实体/索引寄存器后被后续调用复用为 argRefs（`AddNode` 只查 operandA/B 不查 argRefs）：callee 收到 listData 指针量级整数。
4. 融合 arith_local 的零除守卫 side exit 从循环头重放：本轮已提交 store/调用重复执行。
5. trace 内断点与 "line" trace hook 不触发（只对解释器逐指令生效）。
6. 被驱逐 trace 连同 mmap park 至 VM 退出，无界增长（长寿服务泄漏）。

## 修复方向

逐项补守卫/side exit/状态检查；孤儿 trace 上限 + 复用回收。守卫：各形态一守卫（现 tests/jit 均未覆盖）。
