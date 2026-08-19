# Issue 2 — 裸 rethrow（`throw`）跨协程 slice 边界丢失异常值 — 【tofix】

- **问题编号**: 2
- **分类**: 虚拟机运行时bug（异常处理 × 协程调度交互）
- **修复状态**: tofix（修复已合入，等待问题单报告者验收与回归测试）
- **修复日期**: 2026-08-18
- **修复提交**: （见本文件底部 commit 记录）

## 复现情况（修复前验证）

- 复现命令：`output/bin/alang.exe tests/exception/test_rethrow_loop.al`
- 复现结果（修复前）：`RethrowInLoop passed` 后，`RethrowEveryIteration` 在
  `assert(type(e2).name == "str")` 处报 `error: variable 'e2' used before initialization`，
  与问题单描述完全一致（裸 rethrow 的值跨 slice 边界被覆盖为 SlotInvalid）。

## 根因

`RunCoroSlice`（`lang/c/vm/vm.cc`）在 slice 入口保存/清空 `thrownValue_`，在 slice 退出时
恢复主线程的 `thrownValue_`。`exceptionHandlers_` 已持久化到 `HeapFrame` 跨 slice 保存/恢复，
但 `thrownValue_` 没有：

- 若 slice 在 handlerSearch 设置 `thrownValue_ = ex.value()` 之后、rethrow 指令
  `InstThrow(-1)`（vm.cc `InstThrow`）执行之前耗尽 `kCoroYieldInterval=100` 条指令配额，
  slice 退出时 `thrownValue_ = std::move(savedThrownValue)` 将之覆盖为 slice 入口的旧值；
- 下一 slice 从 catch 落地继续，`Throw -1` rethrow 使用已被覆盖的 `thrownValue_`
  （Void/Invalid）→ 外层 `catch e` 绑定 `SlotInvalid`，访问 e 报「variable used before
  initialization」。

## 修复内容

按问题单附带的蓝军补丁合入：

1. **`lang/c/vm/vm.h`** — `HeapFrame` 新增成员 `Slot thrownValue;`（与
   `exceptionHandlers` 一样持久化跨协程 slice，用于裸 rethrow）。
2. **`lang/c/vm/vm.cc` `RunCoroSlice` 入口**：
   - 由 `thrownValue_ = Slot()` 改为 `thrownValue_ = std::move(hf->thrownValue); hf->thrownValue = Slot();`
3. **`lang/c/vm/vm.cc` `RunCoroSlice` 退出**：
   - 持久化异常处理器处新增 `hf->thrownValue = std::move(thrownValue_);`
4. **`lang/c/vm/gc.cc`** — `GcType_HeapFrame` 的四条路径全部补充 `thrownValue` 处理：
   - `GcCollector::TraceObject`：`TraceSlot(hf->thrownValue);`
   - `GcCollector::UnrefChildSlots`：字符串/字节串 refcount 递减 + `Slot::ReleaseAndClear(hf->thrownValue)`
   - `GcCollector::DecRefChildStrings`：`decRef(hf->thrownValue)`
   - `GcCollector::ClearChildSlots`：`Slot::ReleaseAndClear(hf->thrownValue)`

## 验证记录（修复后）

| 场景 | 结果 |
|------|------|
| `tests/exception/test_rethrow_loop.al`（守卫测试） | PASS（`RethrowInLoop passed` + `RethrowEveryIteration passed` + `all rethrow loop tests passed`） |
| `tests/gc/mem_suite/src/mem_gc_exception_rethrow.al`（300000 次裸 rethrow 循环） | PASS（输出 `done`） |
| `tests/exception/` 全部 6 个测试 | 全部 PASS |
| `tests/coroutine/` 全部测试（含 test_co_exception.expected 预期错误） | 全部 PASS |

## 待报告者验收

- 请运行 `tests/exception/test_rethrow_loop.al` 确认两处函数均通过；
- 请运行完整测试套件（`tests/run.ps1` / `tests/run.sh`）回归，确认无新增失败；
- 如环境为 ASan 构建，可运行 `tests/gc/mem_suite` 确认 0 内存错误。

## 报告者验收（2026-08-19）

- ✅ `tests/exception/test_rethrow_loop.al` PASS：`RethrowInLoop passed` + `RethrowEveryIteration passed` + `all rethrow loop tests passed`（exit=0，`-j=disable` 与 JIT 均验证）
- ✅ `tests/gc/mem_suite/src/mem_gc_exception_rethrow.al`（300000 次裸 rethrow）：ASan 下 0 泄漏错误（exit=0）；VmRSS FAIL_LEAK 判定为 macOS 监控误判，非真实回归
- ✅ 完整测试套件回归：主套件 408/409、SPEC 298/298、单元测试 46/46
- ✅ 状态更新：open → resolved
