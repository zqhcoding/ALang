# Issue #367: [jit·高] 内联方法体把 int 加/减/乘编成除法；traced 构造器忽略实参绑定类默认值

- **分类**: JIT（错误结果）
- **风险**: 高（内联 callee 的 `a + b` 静默算成除法；循环内 `Point(5,7)` 构造出的对象全部是默认值——两个都是静默错误结果）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-01，修复 + 守卫 `tests/jit/test_jit_inline_arith_ctor.al`（.expected/.jitdump/.jitoff））

## 取证

- A/B：stash 修复后重建，`output/bin/al --jit-dump tests/jit/test_jit_inline_arith_ctor.al` 的 IR 转储不含 ADD_INT/MUL_INT/SUB_INT/NEW_OBJECT（旧 lowering 拒绝融合名 → 全部回退解释器），守卫 .expected 模式缺失即 FAIL；恢复后 4 个模式齐备且数值与解释器一致。
- 崩溃取证（修复过程中发现并一并修复）：`Point(i, i+1)` 追踪构造 + `q.Sum()` 内联读属性 → SIGSEGV 于 JitLoadAttrInt（lldb：objPtr = 0xfff1_0001_01cb_fd10，原始 kTagObject 槽位未掩码）。根因：CompileNewObject 结果寄存器未掩码（JitNewObject 返回原始槽位）。
- 泄漏取证：金丝雀 leak objects=979（每次构造泄漏 1 个构造 pin：JitNewObject GcRef 无归属释放）；修复后 leak=0。
- 修复内容：(1) 内联白名单补 BinaryAddInt/SubInt/MulInt/MulConstInt/DivConstInt/BinaryAddReturn/LoadLocalReturn，算术与 const 两处映射改为按指令名精确对应（原 else 一律编成除法）；(2) IR_NEW_OBJECT 携带 argRefs，arm64/x86 双后端溢出 argv（Int47 守卫 + 状态检查）；LoadGlobal 新增 JitSlotClass（kTagClass 标签守卫，重绑定去优化）使类全局可记录；(3) NewObject 结果掩码；(4) 构造 pin 在值最后使用节点（或死结果立即）经 LangJitReleaseObjectRef 释放。
- 焦点回归 `bash tests/run.sh --only jit` 全 PASS；守卫三模式 + 并行模式 AL_CO_MN=2 十次稳定；金丝雀 leak=0。

## 现象

1. `TryInlineMethod` 的算术 lowering 里 case 只列了未融合的 `Inst_BinaryMul` 等名字，`Inst_BinaryAddInt/SubInt/MulInt`（typer pass 对注解已知 int 操作数改写产出）落入 else 分支被编成 `IR_DIV_INT/DIV_FLOAT`。仅内联 callee 受影响（主 recorder 对融合名处理正确）。
2. traced `NewObject` 传给运行时助手的实参指针恒为 0，`JitNewObject` 一律绑定 `classCode.constants[i]` 类默认值；解释器按 `initArgs[i]` 绑定。kwarg 字面量构造同面。

## 影响

热循环内联 + 带参构造是常见形状：静默算错/构造错，JIT ≠ 解释器。

## 修复方向

内联算术 case 表补全融合名（或改用统一映射函数）；构造 lowering 传递实参指针并在无实参时才用默认值。守卫：内联方法 int 三运算、带参构造与 kwarg 字面量构造各一守卫，断言 JIT 长循环结果与解释器一致（现 tests/jit 无构造带参用例）。
