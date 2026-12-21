# Issue 479: [语言运行时/中] 并发导入模块时，一个 worker 向代码表追加代码，另一个 worker 不加锁读取代码表长度

- **分类**: 语言运行时（模块加载 / 代码表）
- **风险**: 低。读取方是诊断检查，只在内存调试打开时执行（Debug 构建默认打开，release 构建关闭）。并发导入时它可能读到更新到一半的代码表长度，把正常的栈帧误判为损坏并中止进程。release 构建不受影响。
- **日期**: 2026-12-13
- **状态**: resolved（2026-12-19 审计方验收通过，见 `reviews/issues/tofix_issue_479_resolved.md`）。原状态记录：open

## 现象（实测）

ThreadSanitizer 构建，运行 `tests/module/test_module_concurrent_import.al`，当前工作树 3 次中 3 次报告数据竞争并以 SIGABRT 结束（退出码 139）。报告的要点如下：

```
Write of size 8 by thread T7 (mutexes: write M0):
    #0 lang::vm::StableVector<lang::compiler::Code, 5ul>::push_back(lang::compiler::Code&&)
    #1 lang::vm::VM::LoadModuleCodes(...)
    #2 lang::vm::VM::LoadAlcBytecode(...)

Previous read of size 8 by thread T6:
    #0 lang::vm::VM::FrameCodeSane() const
    #1 lang::vm::VM::RunCoroSlice(lang::vm::HeapFrame*, int)
    #2 lang::vm::VM::RunCoroSlice(lang::vm::HeapFrame*, int)

Location is stack of main thread.
```

写入方持有模块导入互斥锁（报告中的 M0），读取方没有持有任何锁。这个问题早于当前工作树的改动：同一测试在修复之前的代码上 3 次中 2 次出现相同的报告。

## 影响

一个协程导入新模块的同时，另一个 worker 上的协程开始新的切片，就会进入这条路径，应用启动阶段大量并发导入时最容易出现。后果限于打开了内存调试的构建：可能误报 `frame-code` 不变量并中止。release 构建不执行这次读取。

## 根因方向

`FrameCodeSane` 在每次切片开始时校验栈帧引用的代码下标是否在代码表范围内，读取的是代码表的当前长度；内存调试关闭时它直接返回。追加代码在模块导入互斥锁下进行，这次读取没有取这把锁。修复有两个方向：让 `FrameCodeSane` 在导入互斥锁下读取长度；或者把长度的发布改成原子操作，追加方先写好新元素再发布新的长度，读取方只原子地读长度。后者不给切片路径加锁，对性能更友好，前提是确认读取方只依赖长度这一个值。

## 复现

用 ThreadSanitizer 构建（`bash build.sh -T`），在 `<checkout>` 下运行，多运行几次：

```sh
<checkout>/output/bin/al <checkout>/tests/module/test_module_concurrent_import.al
```

出现报告时退出码为 139，标准错误里有 `WARNING: ThreadSanitizer: data race`，两边调用栈如上。
