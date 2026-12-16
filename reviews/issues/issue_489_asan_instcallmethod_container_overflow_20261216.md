# Issue #489: [语言运行时/高] ASan：InstCallMethod 越界读取导入模块的槽帧（container-overflow）

- **分类**: 语言运行时（VM / 方法调用与导入模块槽帧）。ASan 插桩构建检出的内存错误。
- **风险**: 高。读越界发生在方法调用主路径（`VM::InstCallMethod`），读取的是导入模块
  槽帧 `std::vector<Slot>` 的 size 之外的槽位。ASan 构建下稳定命中并中止；非插桩构建
  上同样的读取是否落在外部之后的内存取决于布局，属未定义行为。
- **日期**: 2026-12-16
- **状态**: open

## 症状

以 ASan 插桩构建运行 AUI 的画布基准（`bench/canvas_bench.al`，画布录制 + 栅格化的
帧循环）时，进程在画布栅格化阶段以 SIGABRT 终止：

```
==17134==ERROR: AddressSanitizer: container-overflow on address 0x61d000055ad0
READ of size 8 at 0x61d000055ad0 thread T0
    #0 lang::vm::VM::InstCallMethod(long)+0x1db60
    #1 lang::vm::VM::InstCallMethodImm(long)+0x18ac4
    #2 lang::vm::VM::RunCoroSlice(lang::vm::HeapFrame*, int)+0x170f8
```

被读的缓冲区由 `VM::InitImportedModule` 里 `std::vector<Slot>::resize` 分配
（2208 字节区域，读取位置在区域内偏移 80 字节处）：即某个导入模块的槽帧。
`container-overflow` 表示读取落在 vector 的 size 与 capacity 之间——解释器在方法
调用路径上读到了槽帧尚未使用的槽位。

完整 ASan 报告（含分配栈）已随运行保存：
`/tmp/alang_crash/al_crash_20261216T102145Z_15641.log`；复跑的 stderr 报告同型。

## 环境上下文

- 复现命令（在 AUI 仓库根目录）：
  `AL_MODULE_PATH=$PWD:$PWD/native/lib al -s bench/canvas_bench.al`
  退出码 134（SIGABRT），画布栅格化阶段触发；多次复跑稳定复现。
- 二进制：`output/bin/al`，2026-12-16 18:08 构建，ASan 插桩版
  （`otool -L` 可见 `libclang_rt.asan_osx_dynamic.dylib`）。
- 该工作负载涉及 `import aui/...` 模块树与原生模块（aui_gfx 等），最小化的纯标准库
  复现需要先定位是哪一类方法调用触发了对槽帧的越界读，本单先附完整可运行的复现
  命令与转储。

## 初步根因分析

槽帧由 `InitImportedModule` 一次 `resize` 分配。若方法调用路径按某种索引（例如
寄存器槽号或方法表槽位）直接取 `frame->slots[i]` 而未对照 vector 的当前 size 校验，
当调用落在该导入模块的槽帧上且索引超出 size（但在 capacity 内）时就构成
container-overflow。候选：调用约定里对导入模块方法的槽位换算与 resize 的 size
不一致（例如按 capacity 或按声明的槽位数取用）。需要开发方结合
`InstCallMethod` 的槽位寻址与 `InitImportedModule` 的 resize 大小对照定位。

## 附带说明

当前部署的插桩构建使 AUI 的性能基准整体变慢约一个数量级（画布帧 steady
0.54ms → 4.98ms 量级），基准数字在插桩构建上无效；本单只登记内存错误，不涉及
性能结论。
