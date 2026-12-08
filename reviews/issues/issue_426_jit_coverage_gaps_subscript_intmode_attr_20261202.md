# Issue #426: [jit·低] 循环覆盖缺口：全 int 列表下标 / 非 this 接收者属性 store / LoadAttr class 翻转重定向

- **分类**: JIT（覆盖缺口 + 残余暴露）
- **风险**: 低（无正确性问题——不可记录形态一律回退解释器，语义正确；仅覆盖率受限）
- **日期**: 2026-12-02
- **状态**: resolved（2026-12-08：三项全闭。第 1 项——recorder intMode 快路径 + IR_LOAD_SUBSCRIPT_INTMODE，x86/arm64 内联编译三重运行时守卫，守卫 test_jit_intmode_subscript_trace.al；第 3 项——LoadAttr 两侧记录点（Inst_LoadAttr、Inst_LoadAttrImm、LoadLocalAttrImm 主路径与两处内联方法形态）在节点 runtimeFuncId 记录接收者 class，JitLoadAttrInt/Float 增 recordedClassCodeIndex 形参，class 失配 status=2 → side-exit 解释器名重映射重跑（与 store 侧 status=2 分类对齐；load 侧无需 redo 桩——栈中性恢复 pc 即重执行该指令），x86 四调用点与 arm64 两调用点同步传参；守卫 test_jit_load_attr_class_guard.al（多继承布局分化 + 同 tag 异槽读取场景，traceEntries 证明 replay 进入编译 trace 后守卫触发）。第 2 项已于 2026-12-07 审计方复核闭——symIdxToFlatAttrIndex 现由 stmt_assign.cc（约 10 处）、expr_name.cc、expr_binary.cc 多形态填充，非 this 接收者的属性 store 可记录。2026-12-02，#369 修复过程中读码/测试发现）

## 清单

1. **全 int 列表（intMode）的 LoadSubscript 不可记录**（2026-12-08 已闭）：`List.intMode` 默认 true，全 int 列表把元素存 `intElements`、`elements` 为空；recorder 的列表下标路径只读 `arr->elements[idx]` → 边界检查 `idx >= elements.size()` 对空列表恒失败 → `Abort("load_subscript.5")`。混合列表（含任一非 int 元素）会 `FlushIntElements` 落入 `elements` → 可记录。现象：`[10,20,30,40]` 数组下标热循环永远解释执行（jit stats `load_subscript.5=1`）。修复：recorder intMode 快路径 + 新 IR 节点 IR_LOAD_SUBSCRIPT_INTMODE（元素读 intElements，不做 tag 解码）；x86/arm64 内联编译带 listData 非空、intMode 字节（自录制以来未被 flush 回泛型表示）、上下界（无符号比较同时兜负回绕）三重运行时守卫，失配 side-exit 栈中性恢复；未采用记录时 FlushIntElements 转换（会把 intMode 紧凑表示永久打回泛型表示，大整型列表内存翻倍）。守卫 tests/jit/test_jit_intmode_subscript_trace.al：热循环编译（jitdump 断言 Trace IR 含 LOAD_SUBSCRIPT_INTMODE）、flush/reassign 后重放正确、.jitoff 等价、越界 IndexError。
2. **非 this 接收者的属性 store 不可记录**：`symIdxToFlatAttrIndex` 仅在 `this.attr = v` 形态填充（stmt_assign.cc 等）；`o.attr = v`（局部/全局接收者）编译为 `Inst_StoreAttr(symIdx)` 且无映射 → recorder `Abort("store_attr")`。e83c47b2 的 status/redo 机制已就位，映射补齐后即可覆盖（含多态接收者的 redo 路径——test_jit_store_attr_status_redo.al 已验证 redo 机制本身）。
3. **LoadAttr 的 class 翻转重定向暴露**（e83c47b2 顺带发现，2026-12-08 已闭）：JitLoadAttrInt/Float 校验 flatIdx 边界与值 tag，但不校验接收者 class；若重入 trace 的接收者 class 不同且布局分化（多重继承重映射），读取会重定向到错误 attr 槽（值 tag 相同则无守卫拦截）。store 侧已由 e83c47b2 的 recordedClass 校验封堵（status=2 → redo）。修复：五个记录点（Inst_LoadAttr、Inst_LoadAttrImm、Inst_LoadLocalAttrImm 主路径、两处内联方法 attr 读取）在 IR_LOAD_ATTR 节点的 runtimeFuncId 槽记录接收者 classCodeIndex（对齐 RecordStoreAttrImm 的记录形状）；JitLoadAttrInt/Float 增 recordedClassCodeIndex 形参，失配置 status=2，编译侧既有 JNE→side-exit 机制直接消费（栈中性 SafeResumePc 使解释器重执行该读取并应用名字重映射），x86 四调用点（Win64 R8=class、R9=status；SysV RDX=class、RCX=status）与 arm64 两调用点（X2=class、X3=status）同步。守卫 tests/jit/test_jit_load_attr_class_guard.al：Base[3,4] 与 Child(Flipper,Base)（布局 q@0,x@1,y@2）共享 Base.SumX 字节码，Child 重放若读 recorded flat 0 将命中同 tag 的 q=100（求和 200000）；守卫断言两种接收者均得 6000，AL_JITSTATS 佐证 traceEntries=2（重放确实进入编译 trace）+ 守卫退出后重录因 record-time remap 分化 abort（load_local_attr_imm.3）保持解释。常规形态（单继承布局一致）无影响。

## 复现

1：`tests/jit/test_jit_arg_consumed_subscript_operand.al` 开发过程中 `[10,20,30,40]` 初版 + `AL_JITSTATS=1` → `load_subscript.5=1`。
2：`AL_LOG_LEVEL=debug` 下 `o.b = i`（非 this）循环 → `store_attr=1` abort。

## 修复方向

按清单逐项补记录/编译路径与守卫；每项一个守卫测试。
