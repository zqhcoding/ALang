# Issue 2: 裸 rethrow（`throw`）跨协程 slice 边界丢失异常值

- **问题编号**: 2
- **问题分类**: 虚拟机运行时bug（异常处理 × 协程调度交互）
- **风险等级**: 高（裸 rethrow 在循环内多次触发即产生错误的 `SlotInvalid` catch 值，且错误信息「used before initialization」误导用户以为是变量未初始化问题；仅当迭代数超过某指令数边界才复现，属隐蔽状态损坏）
- **日期**: 2026-08-17
- **状态**: **resolved**（2026-08-19 审计方验收通过；见 tofix_issue_2_resolved.md）

## SPEC 中预期行为引用

- `A_LANG_SPECIFICATION.md` §18.1 异常处理：`try/catch` 捕获异常，`throw` 重新抛出；
- §18.1 裸 rethrow：在 catch 块内使用无参数的 `throw` 重新抛出当前异常。

SPEC 预期：裸 rethrow 抛出的值应与原始异常值一致，外层 `catch e` 绑定该值。

## 实际实现源码证据

根因位于 `lang/c/vm/vm.cc` 的 `RunCoroSlice`（协程调度器）与异常处理交互：

- 顶层/协程代码在 `RunCoroSlice` 中按 `kCoroYieldInterval = 100`（`vm.h:1900`）条指令切片执行；
- `RunCoroSlice` 入口（原 `vm.cc:11439`）将当前 `thrownValue_` 移入 `savedThrownValue`，并清空 `thrownValue_ = Slot()`（原 `vm.cc:11452`）；
- 异常处理器 `handlerSearch`（`vm.cc:12110` 附近）将 `thrownValue_ = ex.value()` 设置为捕获的异常值；
- **若 slice 在 handlerSearch 设置 thrownValue_ 之后、rethrow 指令（`InstThrow(-1)`，`vm.cc:11148`）执行之前耗尽 100 条指令配额，slice 退出时 `thrownValue_ = std::move(savedThrownValue)` 覆盖为 slice 入口的旧值**；
- 下一 slice 从 catch 落地继续，`Throw -1` rethrow 使用已被覆盖的 `thrownValue_`（Void/Invalid），于是外层 `catch e` 绑定 `SlotInvalid`，访问 e 报「variable used before initialization」。

这是**指令数边界相关**的状态损坏：迭代次数决定是否会跨 slice，因此不同程序在 12~40 次迭代间随机复现。

## 修复方案（附补丁，审计方验证过）

将 `thrownValue` 与 `exceptionHandlers` 一样持久化到 `HeapFrame`，跨 slice 保存/恢复：

```diff
--- a/lang/c/vm/vm.h
+++ b/lang/c/vm/vm.h
@@ -1344,6 +1344,7 @@ struct HeapFrame : public GcHeader {
   bool coroNativeContextWrapped{false};  // True when coroNativeContext points to a CoroNativeContextEntry
   bool coroResumingNative{false};                   // True when re-dispatching yielded native instruction
   std::vector<ExceptionHandler> exceptionHandlers;  // Persisted across coroutine slices
+  Slot thrownValue;  // Exception value persisted across coroutine slices (for bare rethrow)
   Upvalue *openUpvalues{nullptr};  // Open upvalue chain persisted across coroutine slices
   HeapFrame() { refcount = 0; }
   ~HeapFrame() = default;

--- a/lang/c/vm/vm.cc
+++ b/lang/c/vm/vm.cc
@@ int VM::RunCoroSlice(HeapFrame *hf, int maxInsts) {
   // Restore exception handlers from previous slice (persisted in HeapFrame)
   exceptionHandlers_ = std::move(hf->exceptionHandlers);
-  thrownValue_ = Slot();
+  thrownValue_ = std::move(hf->thrownValue);
+  hf->thrownValue = Slot();
@@
     // Persist exception handlers for continuation in next slice
     hf->exceptionHandlers = std::move(exceptionHandlers_);
+    // Persist thrown value (bare rethrow) for continuation in next slice
+    hf->thrownValue = std::move(thrownValue_);
     if (hf->state != CORO_WAITING) {
       hf->state = CORO_SUSPENDED;
     }

--- a/lang/c/vm/gc.cc
+++ b/lang/c/vm/gc.cc
@@ case GcType_HeapFrame: {
       ...
       TraceSlot(hf->result);
+      TraceSlot(hf->thrownValue);
       Upvalue *uv = hf->openUpvalues;
```

验证记录（审计方完整测试）：

| 场景 | 修复前 | 修复后 |
|------|--------|--------|
| `-j` / `-j=disable` 裸 rethrow 循环 | var1@15 / var6@12 / var3@40 迭代崩溃或错误 | 通过 |
| ASan（300000 次裸 rethrow `mem_gc_exception_rethrow.al`） | — | 0 内存错误 |
| GC 对象异常值跨 slice rethrow | — | 正确保持 |
| 完整测试 | — | 405/407（仅 Issue 0/1 预期失败） |
| mem_suite | — | 28/28 PASS |

## 复现测试用例

**回归守卫测试**：`tests/exception/test_rethrow_loop.al`（加入 tests/run.sh 套件，当前预期失败，开发者修复后转正）。

最小复现（临时文件）：

```al
# rethrow_loop.al（当前 12~40 次迭代即失败）
for i : range(20) {
  try {
    try {
      throw "msg_" + i
    } catch e2 {
      if i == 1 { throw }
    }
    result.append("ok:" + i)
  } catch e {
    result.append("caught:" + e)   # 当前：i==1 时 e 为 Invalid → "used before initialization"
  }
}
```

验证记录：

| 变量 | 复现 |
|------|------|
| `kCoroYieldInterval=100`（默认） | var1@15 / var6@12 / var3@40 迭代后崩溃或错误 |
| `kCoroYieldInterval=1000000` | 通过（单 slice 无边界，佐证根因） |
| `-j` / `-j=disable` | 均复现 |

## 危害与现象

- 裸 rethrow 在循环内使用（异常重抛 + 循环组合）时，catch 变量被绑定为 `SlotInvalid`；
- 用户得到误导性错误「variable 'e' used before initialization」，掩盖真实异常值丢失；
- 依赖指令数边界，测试难以稳定复现，属于隐蔽的 VM 状态损坏。

## 备注

- 根因同时覆盖非协程路径？`RouteEvalException` 同步处理无 slice 边界，不受影响。
- 审计方已按用户指示回退全部实现改动（避免与开发者并行 v0.2 Unicode 特性冲突）；修复补丁见上文「修复方案」章节，供开发者合入。
- `tests/gc/mem_suite/src/mem_gc_exception_rethrow.al`（300000 次裸 rethrow 循环）在修复后将转正，当前因同一根因失败。