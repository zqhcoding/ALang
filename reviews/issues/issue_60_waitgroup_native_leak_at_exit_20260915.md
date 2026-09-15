# Issue #60: waitGroup 对象进程退出时原生 WaitGroupData 泄漏（无退出收尾 GC/终化扫除）

- **日期**: 2026-09-15
- **状态**: open（蓝军 LSan 专项发现，静态核实为既有限缺口，非阶段 5 修复引入）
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

## 根因

`waitData` 的释放路径存在于 GC 侧（`lang/c/vm/gc.cc:490-492` 与 `723-725`，对象被
GC 回收时 `delete o->waitData`）。但 VM/进程退出路径**没有终局 GC 收集 + 终化扫除**：
脚本结束时仍存活的对象（如 main 帧局部 `wg`…`wg4`，始终在根集合中，永不满足回收
条件）不经过 gc.cc 的释放路径，其原生附属数据直接泄漏至进程退出。属「退出时未做
终化扫除」的既有限缺口，与阶段 5 的 9 项修复（编译器/解析器/协程可见性）无交集：
`git diff 3329d1f9..HEAD` 显示 `lang/c/vm/gc.cc` 零改动、`vm.cc` 中 waitGroup/
waitData/WaitGroupData 相关行零改动。

## 复现测试用例

- `tests/coroutine/test_waitgroup.al`（既有测试，无需新增守卫——Linux 下
  `bash build.sh -A` 构建后直接运行即复现，stderr 出现 LeakSanitizer 报告）
- 期望终态：LSan 报告 0 泄漏（或退出路径显式释放全部原生附属数据）

## SPEC 引用

- §22.3 Slot/GC 引用计数、§21.7 GC 引用计数规则（原生附属资源随对象释放的隐含契约）
- §13.5 waitGroup（原生资源的生命周期未定义退出语义，随本单一并补文档）

## 修复建议

VM shutdown 路径（`main` 退出前）增加一次终局扫除：遍历存活 HeapFrame 局部与
全局根，对含 `waitData`/`dictData`/`setData` 等原生附属的对象执行与 gc.cc 相同的
释放逻辑（或实现 `GcCollectAll + CallFinalizer` 终局 pass）。同时评估同类站点：
`FsContext` 等 native 资源对象若存活至退出是否有同样的退出泄漏窗口。

## 验证记录

- Linux（Deepin, 8C）ASan+LSan：`output/bin/al tests/coroutine/test_waitgroup.al`
  → `Direct leak of 128 byte(s) in 4 object(s)`（唯一命中；其余 20 项闭包/协程/
  extern 专项 + 全部 #51-#59 守卫 0 报告）。
- macOS `leaks -atExit` 因进程受限（not debuggable）无法给出可信结论（假阴性 0）。
- 基线动态复证（3329d1f9 构建 + LSan）待 SSH 隧道恢复后补做；静态证据已闭环。
