# Issue #50: SPEC §20–§22 架构文档漂移族：Slot 标签表错位、缓存格式、JIT 寄存器数、strVal double-free 注释等

- **分类**：SPEC 一致性（底层设计与运行时架构文档）
- **风险等级**：高（文档）——标签表是理解值表示的核心参考；strVal 注释会诱导 double-free
- **日期**：2026-09-11
- **状态**：resolved（2026-09-12 专项闭环；实现修复或 SPEC 刷新已落地，记录见 reviews/issues/summary.md）
- **发现来源**：`reviews/spec_audit_20260911.md` §BC9/§E

## 现象（基线 `78cdcb41` 源码核对）

### 1. §22.3 Slot 标签表大面积失实（高）
SPEC 表（13411 行区段 @78cdcb41）：`0xFFF3 | SlotTypeType`、`0xFFF4 | SlotFunction`（单元格残缺含 `*/` 泄漏）、`0xFFF5 | SlotModule`、`0xFFFE | SlotPtr`；值域列写 `>> 3`。
实现 `lang/c/vm/vm.h:238-251`（TagValue 枚举）：`kTagFunction=0xFFF3`、`kTagGraph=0xFFF4`、`kTagClass=0xFFF5`、`kTagTypeType=0xFFF9`、`kTagPtr=0xFFFA`、`kTagBytes=0xFFFE`——表中 0xFFF3/0xFFF4/0xFFF5/0xFFFE 四行全部错位；不存在"SlotModule 主标签"（module 是 SlotType 派生）；遗漏 kTagMisc(0xFFF0)/kTagNativeFunc(0xFFF6)/kTagCoro(0xFFF7)/kTagException(0xFFF8)/kTagTensor(0xFFFB)/kTagInternedString(0xFFFD)/kTagIterator(0xFFFF) 7 行；payload 为 `ptr & 48 位掩码`（无移位）——与同表 0xFFF1 行自己写的"& 48 位掩码"也不一致。

### 2. §21.3 strVal 注释诱导 double-free（中）
12898 行区段 @审计时：`const char *strVal; // LANG_SLOT_STRING（strdup 的字符串，调用方负责释放）`。实现 `module_api.cc` `ConvertLangSlotToVmSlot` 对返回的 STRING **执行 `free()`**；若模块按 §21.3 注释自行 free 即 double-free。§21.6 所有权规则（"VM 在转换结果时会释放这个 strdup 的副本"）才是正确口径；该注释并非来自 `lang_module.h`，是 SPEC 自加的错误注解。

### 3. §21.3 LANG_SLOT_* 清单不完整（中）
SPEC 列 9 个常量；`lang/api/lang_module.h` 另有 `LANG_SLOT_BYTES = 9`、`LANG_SLOT_ITERATOR = 10`（配套 `MakeBytes`/`MakeNativeIterator` 工厂）。另 §21.1 提及的 `WrapObject` 机制在源码中不存在（实际为 `Slot::MakeObject`/`ConvertLangSlotToVmSlot`）。

### 4. §20 缓存章与 §22.7 矛盾/漂移（中）
- §20.1"**XOR** 哈希" vs §22.7"**FNV-1a 双 64-bit**"：实现为 FNV-1a（`bytecode_cache.cc` 注释自证"much better collision resistance than XOR-fold"）——§20.1 是被替换前的旧描述。
- §20.1 格式图缺"依赖列表"段（实现在 content hash 之后、string pool 之前读取）；"所有整数：小端格式"不准——字符串长度/计数用 **varint**（protobuf 风格），头部定宽小端。
- §20.2 目录树示例与同节前文自相矛盾：树中多 `<entry>/` 段且把 agent/core 的缓存错标为 main.al 的缓存（`module_path.h` 规范标识无 `<entry>` 段）。

### 5. §22 架构/JIT 数字与清单漂移（中）
- §22.6.2/§22.6.8 GP 寄存器池"11 GP (Win) / 13 GP (Linux)"：实现 `trace_compiler.cc` kGpRegPool = **8 (Win) / 10 (Linux)**；XMM 16、ARM64 25 GP + 16 D 正确。
- §22.6.3/§22.6.5 把 `Inst_LoadLocalAttrImm`/`Inst_LoadLocalStoreAttrImm`/`Inst_LoadAttrReturn` 列为"可追踪"：recorder 实现了这三个 case，但 `VM::IsJitTraceableLoop` 的 `traceableInsts` 白名单不含它们——含这三条指令的循环在热点阈值处即被加入 untraceable，文档化路径**无法触发**。是 spec 错还是白名单漏项，需实现侧裁决。
- §22.6.6 将 `IR_GUARD_NO_OVERFLOW` 列为可失败守卫：`EmitGuardNoOverflow` 无任何调用点（死代码，与 AGENTS.md JIT notes 一致）。
- §22.6.3/§22.6.4 IR 枚举缺 `IR_LOAD_CONST_VOID`（recorder 发射、两后端均处理）；LoadConst 说明缺 void。
- §22.7 "完整 API 函数指针（约 50 个）"：实际 67 个（`lang_module.h`），表缺约 13 项（RegisterFunctionN、MakeNativeIterator、CoroBlockWithCleanup、ThrowTypedError/Ex、MakeBytes 等）。
- §22.2 指令总数"63 基础 + 38 优化 = 101"：实为 64 + 38 = 102（另有 Inst_End）。
- §22.3 SlotType 表缺 `SlotBytes`("bytes")、`SlotIterator`("iterator") 行。
- §22.4 Frame 结构体与源码明显漂移（`SlotStack slots` 非 vector；names/symbolIndex 为 unique_ptr；缺 retainedCallable/numArgs/initializerOverrides 等字段）。
- §22.5 "延迟 GC 仅在原生模块 API 中通过 EnableGC/DisableGC 控制"：`lang_module.h`/`module_api.cc` 均无此 API——它只是内部 C++ 方法 + `GcGuard` RAII，原生模块拿不到。GC 类型表 "HeapFrame | GcType_Coroutine" 枚举名错误（`gc_type.list` 为 `GCTYPE(HeapFrame)`），且缺 Bytes/ExceptionInfo/Iterator 行。

### 6. 陈旧行号批（约 15 处，值本身正确）
`compiler.cc:150-187`→实 220、`trace_recorder.cc:347-731`→实 533、`vm.cc:7264-7277`→实 10833、`vm.h:2160-2177`→实 3081-3094、`options.cc`/`main.cc`/`gc.h`/`gc.cc`/`lang_module.h` 等处行号全部漂移（明细见审计报告）。建议批量改为"函数名 + 文件"引用，去掉易腐行号。

## 复现

```bash
grep -n "kTagTypeType\|kTagFunction" lang/c/vm/vm.h        # 实际标签值
grep -n "free((void \*)aslot.value.strVal)" lang/c/vm/module_api.cc   # VM 侧释放（§21.3 注释反述）
grep -n "kGpRegPool" lang/c/jit/trace_compiler.cc          # 8 (Win) / 10 (Linux)
grep -rn "EmitGuardNoOverflow" lang/c/jit/ | grep -v "\.h:" # 无调用点（死代码）
```

## 修复方案建议（供开发者合入）

1. §22.3 标签表按 `vm.h` TagValue 枚举整表重写（补 7 行、值域列统一"指针 & 48 位掩码"），修单元格残缺。
2. §21.3 strVal 注释改为"由 VM 的 ConvertLangSlotToVmSlot 释放，模块不得释放"；补 BYTES/ITERATOR 两行；删 WrapObject。
3. §20.1 改 FNV-1a 双 64-bit、格式图补依赖列表、整数编码改"头部定宽 + 主体 varint"；修目录树示例。
4. §22.6 寄存器数改 8/10；可追踪清单与白名单对齐（裁决方向后改 spec 或修 `vm.cc` 白名单）；标注 IR_GUARD_NO_OVERFLOW 未启用；补 IR_LOAD_CONST_VOID。
5. §22.2/22.3/22.4/22.5/22.7 按源码刷新；§21.3 API 计数改 67（或标注"主要分组，非穷尽"）；行号批量改函数名引用。

## 关联

- 审计报告 `reviews/spec_audit_20260911.md`；JIT 语义细节与 AGENTS.md JIT notes 一致处不重复列
