# Issue #369: [jit·中] JIT 守卫缺失家族（局部翻类型/属性与全局 store 忽略状态/下标寄存器污染/零除重放/调试面/孤儿 trace）

- **分类**: JIT（守卫完备性）
- **风险**: 中（多形态静默错误结果或内存错误；触发面较窄但均为 JIT ≠ 解释器）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-02，六项逐条落地，各带守卫；过程发现的新覆盖缺口登记为 reviews/issues/issue_426_jit_coverage_gaps_subscript_intmode_attr_20261202.md）

## 家族清单

1. `IR_CALL_METHOD_RUNTIME` 的 IR_VOID 结果按原始位存入局部；下一轮以 IR_INT 读回无 tag 守卫（守卫只在 trace 序言发一次）→ 字符串/浮点位被当 int 累加。
2. `IR_STORE_ATTR` helper 失败（bad flatIdx）被忽略：多态接收者每轮静默丢写不 deopt；`IR_LOAD_GLOBAL` 对 IR_PTR/IR_BOOL 结果无 side exit（对象翻字符串后 kPtrMask 掩码误用；未设全局变 false 而非 NameError）；`CompileNewObject` 同样忽略 status。
3. arm64 下标链消耗实体/索引寄存器后被后续调用复用为 argRefs（`AddNode` 只查 operandA/B 不查 argRefs）：callee 收到 listData 指针量级整数。
4. 融合 arith_local 的零除守卫 side exit 从循环头重放：本轮已提交 store/调用重复执行。
5. trace 内断点与 "line" trace hook 不触发（只对解释器逐指令生效）。
6. 被驱逐 trace 连同 mmap park 至 VM 退出，无界增长（长寿服务泄漏）。

## 修复方向

逐项补守卫/side exit/状态检查；孤儿 trace 上限 + 复用回收。守卫：各形态一守卫（现 tests/jit 均未覆盖）。

## 修复记录（2026-12-02）

1. 零除守卫重放：arith_local 与内联 callee 除法的零除守卫改走 SafeResumePc（栈操作数除法此前已修）；守卫 tests/jit/test_jit_div_zero_no_replay.al（循环头重放多执行一次提交调用）。
2. 类型守卫提升：守卫原先只在 trace 入口发一次，而守卫的 load 每轮重读 frame；局部被 IR_VOID（fallback 结果）或异 tag 值 store 后，下一轮读回未检查。守卫节点现携带双 resume 点（入口/循环体内），编译器按“该局部是否存在异 tag store”决定序言发射或逐轮内联检查；守卫 tests/jit/test_jit_local_type_flip_guard.al。
3. argRefs 污染：消耗下标操作数检查只覆盖 operandA/B；call/new 的 argRefs 在 AddNode 之后挂载，绕过检查。recorder 三处挂载点补 NoteArgRefs；守卫 tests/jit/test_jit_arg_consumed_subscript_operand.al。
4. 调试面：IsJitTraceableLoop 在 debug 激活（回调 + 断点/步进）时拒绝 trace；三个挂载点驱逐全部 executor 的已编译 trace（park 协议）；守卫 tests/jit/test_jit_debug_gate_breakpoint.al（先编译后挂断点，每迭代命中一次）。
5. store-attr 状态：helper 失败（flatIdx 越界 / 接收者 class 与记录不符——分化布局会重定向写）原先被忽略。栈操作数 store 挂 status 失败 exit（resume 在 store 自身 pc、栈中和形态限定），编译器检查 status 跳 per-site redo stub（实参重压解释器栈 + 汇入通用出口），解释器带布局重映射重执行；内联体 store 维持原形态。白名单补融合 attr 形态（load-local-attr/attr-return/load-local-store，recorder 已有 case）。守卫 tests/jit/test_jit_store_attr_status_redo.al。
6. load-global 编码：IR_FLOAT 的守卫代码已存在但 exitId 为 0（no-exit 哨兵）从不生效；IR_PTR（对象全局）与 IR_BOOL 无守卫。recorder 对全部解码形态建 exit（resume 走 SafeResumePc，修 int/class 旧约定在表达式深处的栈深问题）；编译器补 kTagObject 前置守卫与 bool 精确编码守卫；守卫 tests/jit/test_jit_global_load_tag_guard.al（对象全局翻字符串 → 解释器 TypeError；float 全局翻 int → 精确累加）。
7. 孤儿 trace：park 至 VM 退出无界增长。executor 记录自身在编译代码内的深度（两个入口点括起 traceEntry；快速传输 landing 恢复 longjmp 跳过的减量）；驱逐计压力，入口点在压力超限且全部 executor 深度为 0 时释放孤儿（孤儿已不可达，并发进入 JIT 只会命中活 trace）。守卫 tests/jit/test_jit_orphan_trace_reclaim.al（200 轮 churn 驱逐）。

## 残留

- 过程发现的三项覆盖缺口/暴露登记为 issue_426（全 int 列表下标、非 this 接收者属性 store 映射、LoadAttr 的 class 翻转重定向暴露）。
