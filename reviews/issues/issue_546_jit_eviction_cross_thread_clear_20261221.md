# Issue #546: [VM/JIT-严重] 容器成为观察目标时，当前线程直接清空其他执行者的 JIT 缓存

- **分类**: 虚拟机运行时——JIT 跟踪缓存与容器观察器的交互
- **风险**: **严重**。并行调度下，多个协程读写挂了观察器的容器时进程崩溃：SIGSEGV，或者
  malloc 报 `pointer being freed was not allocated` 后中止
- **日期**: 2026-12-21
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-21 开发方修复，待审计方验收，见 `reviews/issues/tofix_issue_546.md`）

## 现象（实测）

修复 #545 的屏障死锁之后，用例 `tests/dict/test_safepoint_deadlock_observer_callback.al`
在 release 构建下 10 次运行中有 2 次崩溃：一次退出码 139，一次 malloc 中止，崩溃调用栈为
`InstStoreSubscript → NotifyContainerWrite → PropagateObserversToChild → free`。

ASan 构建给出第一现场（3 次运行中 2 次命中）：

```
ERROR: AddressSanitizer: heap-use-after-free, READ of size 8
  使用方（线程 T6）: VM::RunCoroSlice → std::unordered_map<unsigned long long, unsigned int> 的插入
  释放方（线程 T5）: VM::EvictJitTracesForDebug → lambda operator()(VMExec*)
                      → ~unordered_map（哈希表节点被释放）
  释放方的调用链:   VM::SetContainerTracked → VM::PropagateObserversToChild
                    → VM::NotifyContainerWrite → VM::InstStoreSubscript
```

## 根因（已定位）

`lang/c/vm/core/ops/attr.cc` 的 `SetContainerTracked(h, true)` 在每次把容器标记为被跟踪时调用
`VM::EvictJitTracesForDebug()`（`lang/c/vm/core/ops/control.cc`）。该函数遍历全部已注册的
执行者，对每一个直接执行 `jitTraceCache_.Clear()`、`hotCounters_.clear()`、
`jitTraceFitness_.clear()`。这三个容器是每个执行者私有的普通容器，只能由所属线程访问。

`PropagateObserversToChild` 对每个新写入被跟踪容器的新子对象都会调用 `SetContainerTracked`。
用例中 16 个协程持续向挂了观察器的 dict 写入新的 dict，于是一个工作线程清空另一个工作
线程正在插入的哈希表，后者随后读到已释放的节点。

`EvictJitTracesForDebug` 原本只被调试器附加路径调用（`debug_trace.cc`），那时执行者都已停止，
跨线程清空是安全的。把它用于运行期的容器跟踪时没有考虑并行调度。

## 影响

并行调度下，任何向挂了观察器的容器写入新容器的程序都可能崩溃。这是 #545 中
"读观察器变体出现一次 SIGSEGV"的成因，与 #545 的屏障死锁是两个独立的缺陷。

## 修复

见 `reviews/issues/tofix_issue_546.md`。驱逐改为按纪元进行：发出驱逐请求只递增全局纪元并
清空调用线程自己的缓存，每个执行者在进入已缓存的编译跟踪之前在自己的线程上完成驱逐。

## 复现命令

```bash
bash build.sh -A
timeout 150 output/bin/al tests/dict/test_safepoint_deadlock_observer_callback.al
```

修复前多次运行会出现 ASan 的 heap-use-after-free 报告；修复后 10 次运行全部输出 `DONE`。
