# Issue #137 — [VM/内存] VM 对象内部存在布局敏感的越界写(先于 safepoint 专项发现)

- **分类**: VM 内存安全(未定位的野写)
- **风险**: **中**(当前被字段布局缓解;真实写者未定位,可能随任意布局变化再次显形)
- **日期**: 2026-10-06
- **状态**: tofix（2026-10-16 red 方处置：TSan 路径在 macOS arm64 打通（Apple
  clang 21 自带 arm64 运行时，CMake 门禁过时——方案与坑位 `docs/agents/tsan.md`），
  单据要求的验证矩阵全部干净（`n = 1` ×8 / 500 轮 churn ×3 / safepoint_pool UT
  五探针 0 race / FA boot 0 race）；追猎定位并修复四类跨 worker 野写族
  （`ad1d86bc`，详见 `tofix_issue_137.md`）。布局敏感性复测与验收待蓝军）

## 现象(实测,macOS arm64 + ThreadSanitizer 全量插桩)

仅 TSan 二进制复现;普通/ASan 构建干净(全量套件多轮绿)。

**最小复现**(3 行 ALang,无协程、无 pool、无闭包):

```al
n = 1
```

经 `CompiledProgram`(Lexer→Parser→Compiler)+ `VM::Run`,TSan 二进制下必崩,
形态随插桩/时序漂移:

1. 首个 GC 屏障轮 `GcCollector::Collect → ReapDeadUpvalues` 读
   `upvaluePool_.allUpvalues_ == 0x52/0x56`(0x56 = `CodeModule` 枚举值;
   0x52 随布局变化)——**干净值应为 nullptr(该程序无 upvalue)**。
2. 或 `SysMon::SysmonPoll`(sysmon.cc:382)读 `vm_->execCtx_` 指向的
   `sliceStartUs`(偏移 0x20)SEGV——`execCtx_` 周期性读到坏值。
3. 多线程连环 EXC_BAD_ACCESS(main + sysmon 线程同时)。

**布局证据**(运行时打印,一次运行):

```
vm=0x16d731900  stringPool_=+1880  nameIntern_=+1984
upvaluePool_ = vm+2120 (8 字节,仅 allUpvalues_)
execDefault_ = vm+2128  sizeof(VMExec)=1664
frameStack_.size()=64(正常)
```

野写值(CodeType 枚举 / 指针)与写时机(Run 早期、第一个屏障轮之前)指向
**对 VM/VMExec 成员的越界写**——候选:Frame/SlotStack 相关边界、或某个以
成员地址为基的写。硬件 watchpoint 抓到的写现场(TSAN 下 lldb 表现不可靠,
仅作参考)落在 `VM::Run` 的模块帧初始化附近。

## 与 safepoint 专项的关系

safepoint 专项(issue_136)在 vm.h 中插入了三个字段
(`VMExec::poolQuorumDepth_`、`VM::runReady_`、`CoroScheduler::poolMembers/
poolArrived/quorumReached`)。字段插入移动了成员偏移,使这个先于专项存在的
野写从"落在无害 padding"(HEAD 布局,全绿)变为"踩中
`upvaluePool_.allUpvalues_`/`execDefault_` 关键字段"(TSan 时序下崩)。

二分过程(B1:仅回退 MnEnter 重构;B2:再移除事件环 poke;B3:再回退
MnConfigure 顺序/runReady store/DrainExternalSubmits 调用——**行为全部等价
HEAD 后仍崩**)排除了专项全部行为改动;唯一剩余变量是字段布局。

## 已实施的缓解

三个新增字段全部**尾置**(VMExec/VM/CoroScheduler 的 struct 末尾),野写
落点回到无害区:TSan 全量(0 race + 0 崩)、mini 6/6、普通/ASan 门禁全绿。
注释中已写明"tail-placed"的原因,后续向这三个 struct 中部插入字段的改动
需警惕再次移动野写落点。

## 待办(独立调查)

1. 在 Linux x86_64 TSan(官方门禁平台)上复验现象是否一致;
2. 定位野写者:候选手段——TSan 下对 `upvaluePool_.allUpvalues_` 挂硬件
   watchpoint(注意 lldb 在 TSan 二进制上的地址求值坑:表达式求值结果与
   实际监视地址可能不一致,需用 `watchpoint set -a` 校验);或对
   `Frame::type` 写点逐一审计 PushFrame/PopFrame 的边界;
3. 复现面排查:是否有最小化到"单条指令"以下的形态(当前最小 `n = 1`)。

## 解决判定(2026-10-07 复现实验,macOS arm64)

**结论:野写现象在本日 quorum fence 提交的最终态上无法复现;按"已修复"
关闭,尾置缓解保留为纵深防御。** 写者未被逐指令定位(未走到 watchpoint
抓捕那一步——现象已先消失)。

### 布局重建(逐字节对齐崩溃时代)

把 `VMExec::poolQuorumDepth_` 从 struct 尾部移回中部(slice 状态块之后),
使实测布局与崩溃时代记录完全一致:

```
sizeof(VMExec)=1664   upvaluePool_.allUpvalues_ = vm+2120
execDefault_ = vm+2128   execCtx_ = vm+3792
```

(当前尾置布局为 1672 / +2120 / +2128 / +3800,唯一差异是 execDefault_
之后 +8。)

### 复现结果(全部干净)

| 构建 | 布局 | 负载 | 结果 |
|---|---|---|---|
| TSan 全量插桩 | 时代布局 | `n = 1` x8 | 0 崩 0 race,Run 后成员自检干净 |
| TSan 全量插桩 | 时代布局 | 500 轮 list/dict 分配(GC 阈值=1,多轮屏障)x6 | 全部干净 |
| TSan 全量插桩 | 当前布局 | `n = 1` x15 | 全部干净 |
| 普通构建 | 时代布局 | `n = 1` + 自检 | 干净 |
| TSan + safepoint_pool 全量 UT | 时代布局 | 5 个探针(并行/单 worker churn ~77s) | 全 PASS,0 race |

自检项(Run 结束后逐成员校验,驱动程序内打印):`upvaluePool_.allUpvalues_
== nullptr`、`execCtx_ == &execDefault_`、`execDefault_.currentCoro_/
observerDriveTarget_/coroSavedStack_/openUpvalues_ == nullptr`、
`sysmon_.vm_ == vm`。

### 判定依据与残留不确定性

- 时代二分(B1/B2/B3)只回退了**当时开发树里的部分行为改动**;最终提交的
  fence(12fa2734)还包含 fresh pool exec 合成基帧、pool member 在场期间
  的 global-vars 锁、DrainExternalSubmits 重排、sysmon 轮询改动——野写者
  即被这批行为改动之一消除(时代树与本日 HEAD 之间唯一代码提交即 12fa2734)。
- 原单里"0x56 = CodeModule 枚举值"的解读有误:`CodeType` 最大仅 4
  (CodeModule=4),41 个 Op、26 个 SlotType 均对不上 0x52/0x56——两值就是
  野写落下的原始字节,不携带枚举语义。
- 写者身份未逐指令定位是本单的**已知残留**:若未来任何向 VM/VMExec 中部
  插字段的改动再次显形同类症状,优先用本单的布局重建法(移动尾置字段回
  中部)+ Run 后成员自检 + 普通构建 lldb watchpoint(普通构建下 watchpoint
  可靠,TSan 下不可靠)三件套复现抓捕。
- Linux x86_64 TSan 复验项仍开放(现象已消失,该项自然降级为常规门禁)。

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
