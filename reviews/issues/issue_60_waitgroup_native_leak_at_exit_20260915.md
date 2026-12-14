# Issue #60: waitGroup 对象进程退出时原生 WaitGroupData 泄漏（无退出收尾 GC/终化扫除）

- **日期**: 2026-09-15
- **状态**: resolved（2026-09-15 审计方例外授权合入析构器修复，Linux LSan 终验 0 泄漏，基线对照复现也已核清；见 `tofix_issue_60_resolved.md`）
- **严重度**: 低
- **类别**: VM 资源生命周期（进程退出路径 × 原生附属数据）
- **发现途径**: 阶段 5 修复验收的 Linux LeakSanitizer 专项复验（macOS ASan 无泄漏检测能力，首次可见）

## 现象

`tests/coroutine/test_waitgroup.al`（阶段 5 之前既有测试，创建 4 个 waitGroup）在
Linux ASan/LSan 构建下进程退出时报：

```
Direct leak of 128 byte(s) in 4 object(s) allocated from:
    #1 lang::vm::VM::InstCallIntrin(long)  lang/c/vm/vm.cc:8945
    #2 lang::vm::VM::RunCoroSlice(...)     (RunCoroUntilDone 调用链)
```

128B = 4 × 32B（`new WaitGroupData()`，vm.cc:8945）。每个存活至进程退出的
waitGroup 对象泄漏一个 `WaitGroupData`。

## 根因（2026-09-15 勘误：精确到释放路径缝隙）

`waitData` 的释放路径存在于两条常规通道（`lang/c/vm/gc.cc`）：

| 释放路径 | waitData 命中 |
|---|---|
| 常规 GC 回收 SweepPhase：CallFinalizer → **ClearChildSlots**（gc.cc:723 delete）→ FreeObject | ✓ |
| RC 归零：GcUnref → **UnrefChildSlots**（gc.cc:490 delete）→ FreeObject | ✓ |
| VM 退出 ~VM → **ReleaseAll**：CallFinalizer → 直接 FreeObject（gc.cc:157-197，跳过 ClearChildSlots） | ✗ |

`ReleaseAll` 跳过 ClearChildSlots 的设计本身是自洽的：所有对象同批释放，GC child 无需
逐个清理，"std 成员由析构器释放"这条注释假设也成立。但 `waitData` 是用**裸 `new`**
分配的（vm.cc:8945），而 `Object` **没有显式析构器**：`FreeObject` 调用的隐式 `~Object()`
只释放 std 成员，不管裸指针。waitData 这类伴生数据因此落在两条既定释放路径的缝隙之外。

存活至退出的 waitGroup（如 main 帧局部，始终在根集合、永不满足回收条件）只能经
ReleaseAll 释放，waitData 随之泄漏。这与阶段 5 的 9 项修复无交集：`git diff 3329d1f9..HEAD`
显示 `lang/c/vm/gc.cc` 零改动，`vm.cc` 中 waitGroup/waitData/WaitGroupData 相关行
也零改动。

**盲区有三层成因**：① 阶段 1 在 macOS 上执行，没有泄漏检测能力（`leaks` 工具受限会产生
假阴性，VmRSS 监控又是 Linux 专属）；② `build.sh:185 LSAN_OPTIONS=exitcode=0` 使历史 Linux ASan
全量跑的泄漏报告不判失败（本测试 2026-06-25 即存在）；③ 阶段 1 的测试目标都是运行中的
GC 行为，进程退出终化不在清单里。

## 复现测试用例

- `tests/coroutine/test_waitgroup.al`（既有测试，无需新增守卫——Linux 下
  `bash build.sh -A` 构建后直接运行即复现，stderr 出现 LeakSanitizer 报告）
- 期望终态：LSan 报告 0 泄漏（或退出路径显式释放全部原生附属数据）

## SPEC 引用

- §22.3 Slot/GC 引用计数、§21.7 GC 引用计数规则（原生附属资源随对象释放的隐含契约）
- §13.5 waitGroup（原生资源的生命周期未定义退出语义，随本单一并补文档）

## 修复建议

在 VM shutdown 路径（`main` 退出前）增加一次终局扫除：遍历存活 HeapFrame 局部与
全局根，对含 `waitData`/`dictData`/`setData` 等原生附属数据的对象执行与 gc.cc 相同的
释放逻辑，或实现 `GcCollectAll + CallFinalizer` 终局 pass。同时评估同类站点：
`FsContext` 等 native 资源对象若存活至进程退出，是否存在同样的退出泄漏窗口。

## 验证记录

- Linux（Deepin, 8C）ASan+LSan：`output/bin/al tests/coroutine/test_waitgroup.al`
  → `Direct leak of 128 byte(s) in 4 object(s)`（唯一命中；其余 20 项闭包/协程/
  extern 专项 + 全部 #51-#59 守卫 0 报告）。
- macOS `leaks -atExit` 因进程受限（not debuggable）无法给出可信结论（假阴性 0）。
- 基线动态复证（3329d1f9 构建 + LSan）待 SSH 隧道恢复后补做；静态证据已完成。
