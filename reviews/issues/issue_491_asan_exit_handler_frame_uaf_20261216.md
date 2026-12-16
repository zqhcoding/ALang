# Issue #491: [VM/中] ASan 构建下 exit handler 驱动的 HeapFrame 释放后使用

- **分类**: VM（进程退出路径；协程帧生命周期）。
- **风险**: 中。仅 ASan（Debug+sanitizer）构建必现，release 构建未观察到崩溃；存在静默内存破坏的
  可能。退出路径（exit handler + 停泊协程）是每个进程都会走的面。
- **日期**: 2026-12-16
- **状态**: open（本会话的全量套件在 ASan 二进制上运行时发现；非本会话改动引入——修复前的同一
  ASan 构建同样崩溃，复现命令见下）

## 现象（实测）

macOS arm64、`bash build.sh -A` 构建。`tests/io/test_exit_parked_fifo_exit_handler.al`：
`co ParkedReader()` 停泊在无写者的 FIFO 上，`exit(0)` 触发 RunExitHandlers 运行 OnExit。
OnExit 的 HeapFrame 在被 RunCoroUntilDone 驱动期间经 rc 路径释放（引用环显示 rc 3 → 2 → 1 → 0，
三次释放都发生在驱动窗口内），随后 RunCoroSlice 读取已释放帧的 state 原子量：

```
ERROR: AddressSanitizer: use-after-poison on address 0x...030
READ of size 4
    #0 __cxx_atomic_load<lang::vm::CoroState>
    #3 lang::vm::VM::RunCoroSlice(lang::vm::HeapFrame*, int)+0x34b4
    #6 lang::vm::VM::RunExitHandlers()+0x19e4
    #7 lang::vm::VM::Run(...)
[ASANDEATH] free node=0x...010 path=rc frame=native
```

同一测试在同一次会话里：`tests/basic/test_exit_handler_module_vars.al` 在 ASan 构建下输出缺失
（handler 执行中断），release 构建下两者均通过。

## 复现

```
bash build.sh -A
rm -rf tests/io/.alc
timeout 90 output/bin/al tests/io/test_exit_parked_fifo_exit_handler.al
```

修复前的提交（fe3 前的工作基线，即本会话全部改动之前）在同一 ASan 构建上同样崩溃，故非本会话
引入；release 构建不崩溃。

## 根因方向

exit handler 的 HeapFrame 由 `RunExitHandlers`（`lang/c/vm/vm.cc`）以"GcNew 出生 pin + 运行期锚
GcRef + readyQueue 锚 GcRef"三个引用持有，驱动完成后按序释放。崩溃说明存在第四条释放路径把引用
提前消耗（引用环显示三次 unref 均发生在 RunCoroUntilDone 的驱动窗口内，且驱动循环随后继续读取该
帧）。方向：核对 exit handler 驱动期间（stdout 停泊、park/resume、FinishCoro）所有触及该帧引用
计数的路径，找出在 DONE 之前把 rc 降到 0 的一条；ASan 构建的分配/时序差异只是让既有缺陷显形。

## 影响

- ASan 构建下 exit handler 路径崩溃或静默破坏，掩盖该构建上的其他调试信号。
- release 构建存在同一未定义行为的静默形态。
