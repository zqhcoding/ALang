# Issue #424: [jit·中] x86_64 后端未同步 #422 的原始引用掩码：回退调用结果作为接收者/属性对象直接解引用

- **分类**: JIT（跨后端一致性）
- **风险**: 中（Linux/Windows x86_64 宿主上链式调用 `a.Make().Use()` 与属性读/写对象操作数落入原始槽位 → JIT 代码内 0xFFF1 前缀地址 SIGSEGV；arm64 已由 #422 修复，x86_64 漏改）
- **日期**: 2026-12-01
- **状态**: resolved（2026-12-01，x86_64 五个原始引用消费位点统一经 StageObjectArg 装载并剥 kPtrMask；守卫 tests/jit/test_jit_method_object_return_tag.al，x86 实机 jit 类别回归）

## 事实链

- 录制器把回退方法调用结果记为 IR_VOID（原始槽位，kTagObject 标签仍在）并允许它流入两类操作数：
  方法接收者（call_method_imm 无检查）与属性 load/store 的对象操作数（RecordLoadAttrImm/RecordStoreAttrImm 对 objRef 无检查）。
- 其余原始引用流入点在录制器侧全部拒绝：调用实参（call_method_imm.5）、属性存储值（store_attr_imm.7）、
  list/string/dict 下标实体（load_subscript.3/.6/.7）→ 下标与 NewObject 类操作数实际不可达原始引用，无需掩码。
- #422 在 arm64 后端新增 EmitLoadObjectArgFromRegOrSpill（加载 + kPtrMask 与），覆盖 5 个位点：
  CompileCallMethodRuntime 接收者、CompileLoadAttr float/int、CompileStoreAttr int/float。
- **x86_64 后端（trace_compiler.cc）同 5 个位点全部未掩码**：
  - CompileCallMethodRuntime 接收者：EmitMovRegMem/EmitMovRegReg → RDI（SysV）/ RCX（Win64），原始位直传 JitCallMethodRuntime；
  - CompileLoadAttr float/int：EmitMovRegReg(RDI/RCX, objReg) → JitLoadAttrFloat/Int；
  - CompileStoreAttr int/float：EmitMovRegReg(RDI/RCX, objReg) → JitStoreAttrInt/Float。
  这些 helper 均把首参当 Object* 直接解引用 → 与 #422 同形的字段探针崩溃。

## 修复方向

镜像 arm64 修复：新增 StageObjectArg（加载自寄存器或稳定 push 槽 + kPtrMask 与，R11 为发射器保留 scratch），
替换上述 5 个位点的裸搬运。守卫直接复用 #422 的 tests/jit/test_jit_method_object_return_tag.al
（其 1/1b/1c 形态在 x86_64 上走同位点）：修复前 Linux x86_64 崩溃/断言失败，修复后通过。

## 残留观察（无当前 bug，#369 家族审计备忘）

arm64 CompileLoadSubscriptString/Dict 与 NewObject 类操作数仍用裸 EmitLoadArgFromRegOrSpill——
按录制器契约（IR_PTR 强制 + LoadGlobal 掩码/守卫）原始引用不可达，维持现状；若录制器契约放宽需先补这两处。
