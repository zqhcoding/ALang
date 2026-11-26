# Issue #299 — [vm/teardown] `~VM → CleanupCoroNativeContexts` 释放非本分配指针（libmalloc abort）：stdout resume state 双重释放族，宿主 TUI 应用退出路径触发

- **类目**：vm（退出清理 × stdout resume state 生命周期）/ 崩溃（abort）
- **风险**：**高**，进程在退出期 abort（异常终止）。触发方为宿主 TUI 应用（外部仓），当日有两份同签名
  dump，VM 侧代码在相关时间窗口内零改动，这是旧机制被新负载暴露出来的问题。
- **日期**：2026-11-19
- **状态**: **resolved（2026-11-24 审计证据确认后定案闭环）**。仪器在真实会话
  首次命中（两份 `al_stdout_audit_*.log`，`why: teardown-stale-resume`），
  事件环内 A/F 全平衡且无 teardown 释放事件，据此确认第四候选（Track 晚于
  唤醒的悬垂登记窗口，见下）。修复并加双报警后，全形态复验干净。历史：
  2026-11-20 重开。当日 4 份新 dump
  （11:04 freeaccess、14:52/14:54/14:56 freeaccess、16:04 aui inputs.al）
  全部命中当前全修复源码的 release 构建（UUID 35F8C25F 核对一致），
  `CleanupCoroNativeContexts+0x54` 同签名复发，说明前次「随 #298 修复消除」
  的闭环结论不成立：当时用快照（aui@400f4a4）与蒸馏复现形态未覆盖真实触发
  时的线程交错，现已纠正。新增事实：会话显著更长（timer id ~1500 vs 258）、退出期
  timer 高频轮转（ev ring 1484-1534）、GC 页数 309→468 分配爬坡；
  aui 在干净快照后新增 12 提交（resize dispatch 拆腿 / 编辑器 wrap 批处理）。
  同批另 4 份双实例自毁 dump（09:16，alang-tmp 无预载）属 #288 的旧问题
  （已修），3 份 timeout-hard 击杀为设计内行为，与本工单无关。#288 单一化环境
  已就绪，ASan 定因通道畅通。

## 诊断仪器（2026-11-20 部署，`419832628`）

`StdoutWriteState` 全生命周期审计：分配/释放走单一事件环；收尾侧删除
（registry sweep 与 park cleanup）先校验 liveness，对已释放 state **跳过
并报告**（进程不再 abort），并将事件环刷写到 crash 目录
（`al_stdout_audit_<pid>.log`）。效果：下一次真实宿主会话命中时，崩溃会转化为
证据：审计文件给出坏指针的完整分配、释放、跳过出处。

## 复现尝试记录（全部未命中，25+ 轮）

- aui@HEAD 快照（d8e4eb7）inputs.al × ASan：3/3 干净（深交互 + 鼠标
  SGR 流 + resize 腿 + 6s 空闲渲染窗）；
- aui 快照 × release：6/6 干净（同上）；
- freeaccess/main.al × ASan 仪器构建：3/3 干净（120x44、输入 + resize +
  ctrl+d；审计环 30 事件全平衡、live=0）。
- 触发需要真实交互会话（真实终端的持续读取节奏 / 事件流）。下一步：
  以仪器构建重放宿主会话，命中后由审计文件确认根因。

## 观测行为（实测）

1. 两份 crash dump（2026-11-19 14:08 / 16:13）：宿主 TUI 应用
   `examples/inputs.al`（外部仓，worker 协程 + timer 高频）退出时 SIGABRT，
   libmalloc `POINTER_BEING_FREED_WAS_NOT_ALLOCATED`。
2. 二进制级分析（UUID 核对一致）：
   - 栈：`VM::CleanupCoroNativeContexts+0x54` ← `~VM` ← main；
   - 符号区间算术确认落点（`CleanupCoroNativeContexts` 0x1002b171c 起）；
   - +0x54 的返回址对应 +0x50 处 `bl __ZdlPv`，即
     `pendingStdoutResumeStates_` 交换后的 `delete st` 循环（非虚表路径，
     前置 `ldrsb [x0,#0x17]` 标志位读取属于 libc++ string 布局的内联）。
     释放了一个 libmalloc 未分配（即已释放）的 `StdoutWriteState`。
3. 宿主侧时间线：aui 当日正把 frame pipeline 拆到 worker 协程（5c56465
   13:38 提交入库），两崩溃紧跟其后；dump 内 timer id 258-263 高频轮转、READY
   协程为 `FullScreenScreen::Detach` / `CellBuffer::Free`（退出期渲染写）。
4. VM 侧 stdout/teardown 代码 11-17 → 11-19 逐字节零变更（track/take/drain
   区块 diff 为空），即问题机制早已存在，这次被宿主的新负载形态暴露出来。

## 生命周期与候选根因

所有权链：park 时 `StdoutWriteState` 由 wrapped entry 持有（cleanup=delete）；
drain 接受唤醒后 entry 删除、state 转入 `pendingStdoutResumeStates_`（Track）；
writer 续跑 `TakeStdoutResumeState` Untrack 并在完成路径 delete。三个候选：

1. **重复 Track**：同一 state 二次入册（`UntrackPendingStdoutResumeState`
   只擦第一个匹配），一次 take 后仍残留一条，收尾时同一指针被释放两次；
2. **abandonedParks 延迟释放与堆遍历 wrapped 标志不一致**：cancel 时
   detach 只清指针未清 `coroNativeContextWrapped`，堆遍历因此二次 free
   （注意：崩溃点在 stale-resume 循环而非 deferred 循环，此候选需交错证明）；
3. **drain 回调解包 UAF**：`entry->ctx` 读取时 entry 已被并行路径删除，
   垃圾指针入册，收尾 `delete st` 作用于无效指针（"not allocated" 的另一形态）。

## 定案证据与根因（2026-11-24）

### 仪器确认

真实会话命中共 **7 份审计文件**（`why: teardown-stale-resume`）：
11-23 的 64844（11:03）、78339（11:29）、14370（14:55）、86267（18:08）、
76083（20:00）与 11-24 的 62811（09:58）、65212（10:08）。全部为修复前
二进制，同一签名跨两日稳定复现。深查两份（62811：38 事件 19 个 state；
65212：258 事件 129 个 state）：

- 62811：38 事件（19 个 state），A/F 全配对（alloc=stdcout / free=
  stdcout-complete），live=0；
- 65212：258 事件（129 个 state），同形态全平衡，live=0。

关键推理：两环均**无 teardown 释放事件**（`site=teardown-stale-resume`
的 F 不存在），所以 ReportStale 走的是「不 live」分支，登记册里残留的
指针指向**已被正常完成路径释放的 state**。环仅保留末 128 事件（65212
前 130 条被覆盖），残留登记的产生时刻不可见，但形态已唯一确定。

### 根因（第四候选，证据确认）

`StdoutWritableCallback` 的登记**晚于唤醒**：`CoroUnblock` 接受即发布
ctx，并行运行时下 worker 可立刻拾起 READY writer 续跑。具体过程：
`TakeStdoutResumeState`（此时 Untrack 空擦，无害）消费 state，完成路径
`delete`；主线程回调随后才执行 `Track`，**登记的是悬垂指针**。退出时
registry sweep 校验 liveness 失败，进入 ReportStale。观测形态精确吻合：
ReportStale 而非释放路径、环内无 teardown F、A/F 全平衡。原三个候选
（重复 Track / abandonedParks wrapped 解耦 / drain 回调解包 UAF）在
人工交错推演中均无法构造出该形态，此窗口为唯一闭合解。

### 修复

- `stdio.cc` `StdoutWritableCallback`：Track 移到 `CoroUnblock` **之前**
  （登记先于发布，消费路径的 Untrack 必然命中）；唤醒被拒绝时回退登记
  （拒绝时保持 frame wrapper 持有，堆遍历经 cleanup 释放，册内不双记）。
- `vm.h` `TrackPendingStdoutResumeState` 加两个出生点报警：
  track-after-free（对已释放指针登记，当场报
  `[STDOUT-AUDIT] track-after-free` 并拒登）与 double-track（重复登记
  时报 `[STDOUT-AUDIT] double-track` 并拒登）。任何残留问题都会在登记
  发生的当场被点名，不再等到靠收尾事件环推断。

### 复验

- release：aud3/aud5 stdout churn、`test_stdout_cancel_wakeup.al`
  （PASS，16395B drained）、M:N 并行 churn 压力（8 协程 × 200 轮 × 183B
  行 ≈ 305KB/轮，慢读管道放大 EAGAIN park→drain→wake 窗口，`pipefail`
  捕获真实退出码）20/20 轮干净；
- ASan（alang-tmp 镜像同步后）：同压力 15/15 轮干净，零 ASan 报告、零
  审计报警、零新增看门狗转储；
- 验证方法学注记：首轮压力 fixture 因 `"worker-" + id`（str+int）使全部
  worker 即时 TypeError，`wg.wait()` 永等被看门狗 30s 击杀。管道读端掩盖了
  非零退出码，曾据此得出 35 轮全通过的假阴性结论，看门狗转储的
  Unobserved Coroutine Faults 段当场揭穿了这一点。修正后（`str(id)` +
  `pipefail`）复验数据如上，此前的假轮次不作为证据。

## 复现（当前状态）

- 宿主应用路径可复现（外部仓，退出期触发）；
- 蒸馏扫描（stdout churn × cancel × 提前退出，release + ASan，40+ 轮）未命中
  本签名，原因是 #298 的 wedge（事件队列卡死无法推进）问题先挡路：watchdog
  击杀早于 ~VM 收尾；
- ASan 直跑宿主应用被 #288 双运行时实例阻断（"Interceptors are not
  working"）；单一化变通（暂移打包副本 + 符号链接 @loader_path 到 CLT 原件 +
  `DYLD_INSERT_LIBRARIES` 预载）已验证可通过启动与整轮干净退出，但需在此环境
  下以宿主原生负载触发才能确认根因。#288 闭环后此路径成为常规 ASan 复现通道。

## 影响

- 退出期 abort（进程非零退出 + dump）；stdout 协作写状态机的收尾契约在
  cancel/drain 竞争下存在未闭合窗口；#298 的唤醒搁浅问题与本问题同族（同一批
  生命周期代码），修复时需一并审视。

## 根因方向（闭环结论）

触发链与 #298 同族：死 waiter 不剪除 + 唤醒被拒绝消费，使 cancel 竞争下的
stdout state 所有权记账记录失衡，宿主退出时 ~VM 的 `CleanupCoroNativeContexts`
对已释放/失效的 `StdoutWriteState` 执行 `delete st`。`4e1e77691` 的死亡清理
契约修复（锁队列剪除 + 唤醒走队列）恢复记账一致性后，该问题在所有可复现形态
下消失：

- 蒸馏全形态 × ASan（修复后）：12/12 干净（修复前形态被 watchdog abort
  截断，~VM 收尾不可达，这正是蒸馏扫描始终未命中本签名的原因）；
- 宿主快照 aui@400f4a4 × ASan 单一化环境：修复前二进制 4/4 干净、修复后
  4/4 干净（原始触发依赖宿主 11-19 当日工作树状态，快照不可复得，这是证据
  限制）；
- 守卫 `tests/pty/test_stdout_cancel_wakeup.al` 固定该生命周期族契约。

## 复现命令

```bash
# 宿主侧（外部仓，环境变量注入，不入库）：
#   AL_MODULE_PATH=<aui>/native/lib pty 驱动跑 examples/inputs.al，
#   输入 + resize churn + 退出期背压（驱动不读）→ 退出期 abort（release 构建已复现 2/2）
# ASan 侧（待 #288 单一化变通）：
#   ln -s $(clang -print-file-name=libclang_rt.asan_osx_dynamic.dylib) \
#     output/lib/libclang_rt.asan_osx_dynamic.dylib   # 打包副本替换为符号链接（单实例）
#   DYLD_INSERT_LIBRARIES=$(clang -print-file-name=libclang_rt.asan_osx_dynamic.dylib) \
#     AL_MODULE_PATH=<aui>/native/lib output/bin/al examples/inputs.al
```

## SPEC 引用

SPEC §22.6 原生模块 API 所有权（coroNativeContext 三条消费路线）；§16 协程
（cancel 与 park 生命周期）。

## 源码证据

- `lang/c/vm/vm.cc` `VM::CleanupCoroNativeContexts`（stale-resume 循环 =
  崩溃点；wrapped 遍历；abandonedParks 延迟释放）；
- `lang/c/vm/core/io/stdio.cc`（stdout park 打包、drain 完成 → Track、
  `TakeStdoutResumeState` → Untrack；`vm.h` Track/Untrack 只擦单条）；
- `lang/c/vm/core/coro/park.cc`（CoroUnblock 接受路径删 wrapper；
  `ConsumeAbandonedNativePark` 的 raw-pointer 丢弃分支）。
