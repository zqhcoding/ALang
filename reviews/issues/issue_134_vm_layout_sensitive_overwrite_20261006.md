# Issue #134 — [VM/内存] VM 对象内部存在布局敏感的越界写(先于 safepoint 专项发现)

- **分类**: VM 内存安全(未定位的野写)
- **风险**: **中**(当前被字段布局缓解;真实写者未定位,可能随任意布局变化再次显形)
- **日期**: 2026-10-06
- **状态**: open(尾置缓解已合入;根因待独立定位)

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

safepoint 专项(issue_133)在 vm.h 中插入了三个字段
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

## 复现

```bash
# macOS arm64,TSan 全量插桩(勿与未插桩归档混链):
srcs=$(find lang -name '*.cc' -not -path '*CMakeFiles*' -not -path '*/cli/*' -not -path '*/api/*')
# 逐个 c++ -std=c++17 -O1 -g -fsanitize=thread -c(含 -I lang -I lang/c -I lang/ir -I lang/rt -I lang/c/compiler)→ ar
# 驱动程序:构造 VM(CompiledProgram 管线)后 Run,源码 "n = 1",
# 进程环境 AL_GC_THRESHOLD=1 AL_CO_MAXPROCS=4 → 第一个 GC 屏障轮崩溃。
# 注:tests/ut/safepoint_pool 全量 UT 在同环境为 0 race + 全绿(字段尾置后)。
```
