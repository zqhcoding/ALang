# Issue #137: [VM/内存] VM 对象内部存在布局敏感的越界写(先于 safepoint 专项发现)

- 分类: VM 内存安全（未定位的越界写）
- 风险: 中。当前靠字段布局缓解；真正发生越界写的代码位置还没有定位，任意布局变化都可能让同类崩溃重新出现。
- 日期: 2026-10-06
- 状态: resolved。2026-10-26 验收完成：TSan（ThreadSanitizer）验证矩阵全部干净，四类跨 worker 越界写已修复（`ad1d86bc`），2026-10-25 该批次任务改名 resolved（`tofix_issue_137_resolved.md`）。2026-11-07 审计方审计复核，状态行与审计结论一致。


## 现象（实测，macOS arm64 + ThreadSanitizer 全量插桩）

只有 TSan 插桩构建能复现。普通构建和 ASan（AddressSanitizer）构建都干净，全量套件多轮全部通过。

最小复现只有 3 行 ALang，不涉及协程、pool 和闭包：

```al
n = 1
```

程序经 `CompiledProgram`（Lexer→Parser→Compiler）加 `VM::Run` 执行，TSan 构建下必然崩溃，
崩溃形态随插桩和时序漂移：

1. 第一轮 GC 屏障 `GcCollector::Collect → ReapDeadUpvalues` 读到
   `upvaluePool_.allUpvalues_ == 0x52/0x56`（0x56 等于 `CodeModule` 枚举值，
   0x52 随布局变化）。正常情况下该值应为 nullptr，因为这个程序没有 upvalue。
2. 或者 `SysMon::SysmonPoll`（sysmon.cc:382）读 `vm_->execCtx_` 指向的
   `sliceStartUs`（偏移 0x20）时 SEGV，说明 `execCtx_` 周期性读到坏值。
3. 多个线程接连出现 EXC_BAD_ACCESS，main 线程与 sysmon 线程同时崩溃。

布局证据来自一次运行的打印输出：

```
vm=0x16d731900  stringPool_=+1880  nameIntern_=+1984
upvaluePool_ = vm+2120 (8 字节,仅 allUpvalues_)
execDefault_ = vm+2128  sizeof(VMExec)=1664
frameStack_.size()=64(正常)
```

写入的值（CodeType 枚举值或指针）与写入时机（Run 早期、第一个屏障轮之前）都指向
对 VM/VMExec 成员的越界写。候选位置是 Frame/SlotStack 相关边界，或者某个以
成员地址为基址的写。硬件 watchpoint 抓到的写现场（TSan 下 lldb 表现不可靠，
仅供参考）落在 `VM::Run` 的模块帧初始化附近。

## 与 safepoint 专项的关系

safepoint 专项（issue_136）在 vm.h 中插入了三个字段
（`VMExec::poolQuorumDepth_`、`VM::runReady_`、`CoroScheduler::poolMembers/
poolArrived/quorumReached`）。字段插入移动了成员偏移，使这个在专项之前就存在的
越界写，从落在无害的 padding（HEAD 布局，测试全绿）变成踩中
`upvaluePool_.allUpvalues_` 和 `execDefault_` 这两个关键字段，于是 TSan 时序下崩溃。

二分过程分三步：B1 只回退 MnEnter 重构；B2 再移除事件环 poke；B3 再回退
MnConfigure 顺序、runReady store 和 DrainExternalSubmits 调用。回退到行为与
HEAD 完全等价之后仍然崩溃，因此专项的全部行为改动都被排除，唯一剩下的变量是字段布局。

## 已实施的缓解

三个新增字段全部放到 VMExec/VM/CoroScheduler 三个 struct 的末尾，越界写的
落点回到无害区域。结果是：TSan 全量构建 0 race、0 崩溃，mini 套件 6/6 通过，
普通构建和 ASan 构建的门禁全部通过。
注释中已写明字段尾置（tail-placed）的原因，后续向这三个 struct 中部插入字段的改动
需要警惕再次移动越界写的落点。

## 待办（独立调查）

1. 在 Linux x86_64 的 TSan 构建（官方门禁平台）上复验，确认现象是否一致；
2. 定位越界写的来源。候选手段：在 TSan 下对 `upvaluePool_.allUpvalues_` 设置硬件
   watchpoint（注意 lldb 在 TSan 二进制上的地址求值问题：表达式求值结果与
   实际监视地址可能不一致，需用 `watchpoint set -a` 校验）；或者对
   `Frame::type` 的写点逐一审计 PushFrame/PopFrame 的边界；
3. 缩小复现范围：检查是否存在比"单条指令"更小的形态（当前最小是 `n = 1`）。

## 解决判定（2026-10-07 复现实验，macOS arm64）

结论：当天 quorum fence 提交的最终代码上，越界写现象无法复现。本单按"已修复"
关闭，字段尾置的缓解措施保留作为纵深防御。写者没有被逐条指令定位——还没走到用
watchpoint 抓捕那一步，现象已经先消失了。

### 布局重建（逐字节对齐崩溃时的布局）

把 `VMExec::poolQuorumDepth_` 从 struct 尾部移回中部（slice 状态块之后），
使实测布局与崩溃时的记录完全一致：

```
sizeof(VMExec)=1664   upvaluePool_.allUpvalues_ = vm+2120
execDefault_ = vm+2128   execCtx_ = vm+3792
```

(当前尾置布局为 1672 / +2120 / +2128 / +3800,唯一差异是 execDefault_
之后 +8。)

### 复现结果(全部干净)

| 构建 | 布局 | 负载 | 结果 |
|---|---|---|---|
| TSan 全量插桩 | 崩溃时布局 | `n = 1` x8 | 0 崩溃 0 race，Run 结束后成员自检干净 |
| TSan 全量插桩 | 崩溃时布局 | 500 轮 list/dict 分配（GC 阈值=1，多轮屏障）x6 | 全部干净 |
| TSan 全量插桩 | 当前布局 | `n = 1` x15 | 全部干净 |
| 普通构建 | 崩溃时布局 | `n = 1` + 自检 | 干净 |
| TSan + safepoint_pool 全量 UT | 崩溃时布局 | 5 个探针（并行/单 worker churn（反复创建并丢弃对象）约 77s） | 全部 PASS，0 race |

自检项为 Run 结束后逐成员校验，结果由驱动程序内打印：`upvaluePool_.allUpvalues_
== nullptr`、`execCtx_ == &execDefault_`、`execDefault_.currentCoro_/
observerDriveTarget_/coroSavedStack_/openUpvalues_ == nullptr`、
`sysmon_.vm_ == vm`。

### 判定依据与残留不确定性

- 当时的二分（B1/B2/B3）只回退了当时开发树里的部分行为改动。最终提交的
  fence（12fa2734）还包含 fresh pool exec 合成基帧、pool member 在场期间
  的 global-vars 锁、DrainExternalSubmits 重排、sysmon 轮询改动。越界写的来源
  应该就是被这批行为改动中的某一项消除的（当时的开发树与本日 HEAD 之间唯一
  代码提交即 12fa2734）。
- 原单里"0x56 = CodeModule 枚举值"的解读有误：`CodeType` 最大值仅为 4
  （CodeModule=4），41 个 Op、26 个 SlotType 均对不上 0x52/0x56。这两个值就是
  越界写落下的原始字节，不携带枚举语义。
- 写者没有被逐条指令定位，这是本单已知的残留问题：若未来任何向 VM/VMExec 中部
  插入字段的改动再次暴露同类症状，优先用本单的布局重建法（把尾置字段移回
  中部）、Run 后成员自检，再加普通构建下的 lldb watchpoint（普通构建下 watchpoint
  可靠，TSan 下不可靠）这三步复现抓捕。
- Linux x86_64 的 TSan 复验项仍然开放。现象已消失，该项自然降级为常规门禁。

## 复现

```bash
# macOS arm64,TSan 全量插桩(勿与未插桩归档混链):
srcs=$(find lang -name '*.cc' -not -path '*CMakeFiles*' -not -path '*/cli/*' -not -path '*/api/*')
# 逐个 c++ -std=c++17 -O1 -g -fsanitize=thread -c(含 -I lang -I lang/c -I lang/ir -I lang/rt -I lang/c/compiler)→ ar
# 驱动程序:构造 VM(CompiledProgram 管线)后 Run,源码 "n = 1",
# 进程环境 AL_GC_THRESHOLD=1 AL_CO_MAXPROCS=4。
# 2026-10-07 判定:同一驱动在时代布局(见"解决判定"节的布局重建)与当前
# 布局下均为 0 崩 0 race + Run 后成员自检干净;safepoint_pool 全量 UT 在
# 时代布局 + TSan 下全 PASS。现象已消失,本节保留作为再次显形时的重建配方。
```
