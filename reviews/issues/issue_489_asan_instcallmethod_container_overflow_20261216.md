# Issue #489: [语言运行时/高] ASan：InstCallMethod 越界读取导入模块的槽帧（container-overflow）

- **分类**: 语言运行时（VM / 方法调用与导入模块槽帧）。ASan 插桩构建检出的内存错误。
- **风险**: 高。读越界发生在方法调用主路径（`VM::InstCallMethod`），读取的是被调方法帧
  `std::vector<Slot>` 的 size 之外的槽位。ASan 构建下稳定命中并中止；非插桩构建
  上同样的读取是否落在外部之后的内存取决于布局，属未定义行为（实参写越界在
  release 构建是静默的陈旧槽位写入，等价的溢出形状仍是缺陷）。
- **日期**: 2026-12-16
- **状态**: resolved（2026-12-19 审计方验收通过，见 `reviews/issues/tofix_issue_489_resolved.md`）。原状态记录：tofix（2026-12-17 开发方修复，待审计方验收）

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

## 根因（2026-12-17 定位，开发方）

崩溃点不是读，而是**实参绑定写入的前置读**：`Slot` 赋值先读目标槽的旧 tag
（8 字节）再覆盖，ASan 在这个 8 字节读上报 container-overflow。现场解码（lldb
在报告点读寄存器与内存）：

- 被写的帧 vars：capacity 276 槽（2208 字节，`InitImportedModule`→`PushFrame`
  的模块帧复用），当前 size 10；越界访问在槽位 10（`[x19+0x890]=9`，绑定循环
  正写 `vars[i+1]`）。
- 被调方法名 "DrawFrame"（调用方操作栈解码）；实参 11 个：buf、ops、1、8、10、
  1、两个颜色 int、false、12（`theme.Metric("scroll.thickness")`）。
- 调用点（栅格化的鸭子类型分发）按 12 形参的真实字体引擎签名传 11 个实参；
  基准的 `NativeBenchSink.DrawFrame` 兼容垫片只声明了 8 个形参（签名漂移），
  被调帧按其符号表只有 10 个槽位。
- 位置式方法调用指令（`InstCallMethod` 两条绑定分支、`InstCallMethodImm` 两条
  快路径、`InstLoadLocalCallMethodImm`、`InstCallMethodExplicit`）的绑定循环
  按 `argsSize` 全量写入 `vars[i]`/`vars[i+1]`，**不与 argNames 校验**；普通函数
  调用（`CallCode`）、协程派生、生成器构造与 kw-arg 方法路径此前已有同形检查，
  位置式方法路径漏了。

## 复现归属（2026-12-17 bisect）

竞态修复批的基线提交（该批首个提交的父提交，2026-12-16 上午的工作基线）在同一
ASan 构建方式下同样崩溃（同族 container-overflow，`InstCallMethod+0x1db78`）：
缺陷先于竞态修复批存在，非该批引入。修复批之后的当前 HEAD 同样崩溃（上游
2026-12-17 的合入未触及此路径）。

## 修复（2026-12-17，开发方）

上述六处绑定分支在写 vars 之前按被调 `argNames.size()`（方法形如 this+用户形参）
拒绝超员调用，报错与 `CallCode` 的既有措辞同族：
`method 'X' arguments size(n) should not exceed parameters size(m).`。
合法调用（实参不超形参）不受影响，默认值填充与参数类型校验次序不变。

## 复现命令

树内守卫（独立、可断言）：`output/bin/al tests/class/test_class_method_extra_args_reject.al`
——鸭子类型调用点对 8 形参方法传 9/10/11 个实参，断言引导性 TypeError 且合法
调用不受影响；覆盖立即名分发、局部变量融合分发与显式父类调用三条位置式路径。
ASan 构建下守卫全绿、无 container-overflow。

外部原始复现（AUI 仓库，命令保持原样供审计方参考；需先修复 AUI 侧垫片签名，
修复后基准不再抛错）：
在 AUI 仓库根目录 `AL_MODULE_PATH=$PWD:$PWD/native/lib al -s bench/canvas_bench.al`。
VM 修复后该基准在 `NativeBenchSink.DrawFrame` 的调用点收到引导性 TypeError
（签名漂移由静默内存越界变为显式报错），不再 SIGABRT。

## 附带说明

当前部署的插桩构建使 AUI 的性能基准整体变慢约一个数量级（画布帧 steady
0.54ms → 4.98ms 量级），基准数字在插桩构建上无效；本单只登记内存错误，不涉及
性能结论。
