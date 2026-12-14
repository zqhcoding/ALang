# tofix Issue #60: Object 析构器释放裸 waitGroup payload（退出路径缝隙补齐）

- **修复**: 2026-09-15（审计方例外授权直接合入，commit `04394fae`）
- **对应 issue**: `issue_60_waitgroup_native_leak_at_exit_20260915.md`（低，VM 资源生命周期）
- **状态**: resolved（2026-09-15 Linux LSan 终验通过）

## 根因

`WaitGroupData` 是裸 `new`（vm.cc:8945），`Object` 无显式析构器。两条常规回收路径
（UnrefChildSlots / ClearChildSlots）都会 `delete waitData` 后置空，但存活至进程
退出的对象只走 VM 关停路径 ~VM → `GcCollector::ReleaseAll` → `FreeObject`——该路径
有意跳过 ClearChildSlots（所有对象同批释放、GC child 无需逐个清；std 成员由析构器
释放），裸指针 payload 落在两条既定路径的缝隙外，每个存活至退出的 waitGroup 泄漏
32B（`tests/coroutine/test_waitgroup.al` 实测 4×32B，Linux LSan）。

## 修复内容

| 文件 | 变更 |
|---|---|
| `lang/c/vm/vm.h` | `Object` 增加显式析构器 `~Object()`：`delete waitData` 并置空。两条提前删除路径先置空指针（无双重释放）；`ReleaseAll`/收集路径/RC 路径三类释放统一经此析构器保底 |

`listData`/`dictData`/`setData` 为 GC 托管指针（由同批释放覆盖），不在此析构器处理；
`HeapFrame.faultMessage/faultClassName` 为 std::string（隐式析构已覆盖），无同类缺口。

## 验证记录（macOS arm64 / Apple M4，2026-09-15）

1. 增量重建通过；`tests/coroutine/test_waitgroup.al` rc=0 行为不变（`waitGroup` 三
   形态 + 立即完成 + 全部输出一致）。
2. 协程全家 44 项 rc≤1（无异常退出码）；全量回归 `bash tests/run.sh` **0 失败**。

## 审计方验收记录（2026-09-15，Linux LSan 终验）

1. **守卫通过**：Linux（Deepin 8C，ASan+LSan）`tests/coroutine/test_waitgroup.al`
   → **0 泄漏**（修复前同环境复现 4×32B）。
2. **基线对照（确认既有性）**：3329d1f9 工作树 ASan 构建复跑同测试 → 逐字节同栈复现
   `Direct leak of 128 byte(s) in 4 object(s)`（InstCallIntrin → RunCoroSlice）——
   泄漏先于阶段 5 修复存在，本修复消除之。
3. **扩展审计**：LSan 验证下 698 项用例（含 JIT）0 泄漏。
4. **resolved**；另立 #61（socket 裸 PTR 句柄同类缺口，finalize 缺失型，与本单的
    析构器缺 delete 型互补）。
