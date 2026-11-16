# Issue #282 — [vm/gc/高] native wait 结束撞上 in-flight GC round：mutator 绕过屏障继续 mutate，allUpvalues_ 无锁 push 撞上 upvalue reaper 的 unlink+delete，留下悬挂项下轮双 free（SIGABRT）

- **分类**: 运行时（safepoint 屏障 × native wait 括号 × upvalue 池无锁链表）——内存破坏
- **风险**: **高**——长驻 M:N 应用（native 阻塞调用 + 高频闭包/timer churn）在 rc 生产模式下随机 SIGABRT（libmalloc `POINTER_BEING_FREED_WAS_NOT_ALLOCATED`）；28 小时窗口即命中，累积运行时长越长概率越高
- **日期**: 2026-11-11
- **状态**: resolved（2026-11-16 蓝军审计验收。修复 `ecf42914` 与本单同提交落树（2026-11-11）：三个修复面与单内「根因方向」逐条对应——漏洞 A `ExecutorNativeWaitEnd` 删除 collecting_ 早退无条件进屏障、漏洞 B `MnEnterSafepointIfRequested` 的 GcGuard 到达区分 pending（defer 保语义）/in-flight（持 `mu_` 等 `gcCv_` 至 drain）、防御 C `UpvaluePool::allUpvalues_` 收进 `listMutex_` 且 reap 改两阶段（锁内 unlink 收集、锁外 delete 级联）。守卫 `tests/coroutine/test_co_safepoint_uvchurn.al`（与修复同落盘）ASan 构建直跑 PASS；聚焦套件 coroutine 类目四模式轮全绿。状态行 2026-11-16 审计对齐——修复落树后未同步状态行，本轮补录）

## 观测行为（实测，crash dump `/var/folders/.../alang_crash/al_crash_20261111T043541Z_3525.log`）

下游终端应用（aui `TerminalBackend::ReadRaw` 阻塞读 + ~1.5kHz timer 闭包 churn）连续运行 27.9h
（steady 100500017ms）后 SIGABRT，崩溃栈（release 构建，主镜像 UUID 匹配二进制）：

```
frame[4] abort
frame[5] malloc_vreport+0x37c
frame[6] malloc_report+0x40
frame[7] ___BUG_IN_CLIENT_OF_LIBMALLOC_POINTER_BEING_FREED_WAS_NOT_ALLOCATED+0x4c
frame[8] GcCollector::DrainOnlyRound+0x114        ← 崩溃点
frame[9] VM::MnEnterSafepointIfRequested::$_0::operator()
frame[10] VM::MnEnterSafepointIfRequested
frame[11] VM::MnWorkerLoop                        ← M:N worker 线程
```

dump 上下文：崩溃线程是 safepoint collector（正运行 kind=drain round），其最后驱动的
coro=3 停在 `TerminalBackend::ReadRaw`（pc=2）；事件环显示 ~30ms 内 47 个 timer 事件
（高频闭包创建）；GC drain round 每 ~2.7ms 一轮（32 轮 / 85ms）。

对崩溃二进制（UUID 305750FC-C08F-33E7-B18A-5192B52032A9）反汇编定位：
`DrainOnlyRound+0x114` 是 `bl __ZdlPv`（operator delete）的返回地址，调用点位于
**内联展开的 `UpvaluePool::ReapDeadUpvalues` 走查**（`allUpvalues_` 头在 [vm+0x8f8]，
walk 读 `[uv+0x20]` refcount、`[uv+0x28]` prevAll、`[uv+0x30]` nextAll，unlink 后
`delete uv`）——即对 upvalue 节点 double free。

## 根因（三层叠加，已逐一核实）

1. **屏障漏洞 A**（scheduler.cc `ExecutorNativeWaitEnd`）：quorum 谓词
   `safepointCount_ + waitPointCount_ == totalWorkers_` 把处于 native wait
   （`BeginNativeWait` 注册）的线程计为"parked 且不 mutate"。但当 round **正在运行**
   （`collecting_ == true`）时 `EndNativeWait` 走 1241-1246 的早退分支**直接返回、
   不进屏障**——注释称"下一次 loop top 会复查 pending 标志"，可在返回到下一次
   cadence check 之间，该线程的 native 收尾（`MakeString`/`SetAttr` 等）与恢复的
   字节码（闭包创建！）已经在对一个正在被 drain 的堆 mutate。
2. **屏障漏洞 B**（scheduler.cc `MnEnterSafepointIfRequested` 1282-1284）：即便修掉 A，
   native 调用整体在 `GcGuard` 作用域内（call.cc:163 `GcGuard _g` 覆盖整个 native
   调用，含 wait 括号与收尾），`DisableDepth() > 0` 的到达会再次早退——guard 只对
   "pending" round 是正确的（quorum 不齐则 round 起不来），对 **in-flight** round
   是错的：该线程正在 mutate，必须等 round drain 而不是放行。
3. **无锁全局链表 C**（coro_types.h `UpvaluePool`）：`allUpvalues_` 是 VM 全局侵入式
   链表，`NewUpvalue()` 在**任意 worker 线程**执行字节码时 push（`uv->nextAll =
   allUpvalues_; allUpvalues_->prevAll = uv; allUpvalues_ = uv;` 三步无同步），
   而 `ReapDeadUpvalues` 在屏障内 unlink+delete。漏洞 A/B 放进来的 mid-round
   mutator 与 reaper 竞争，经典交错产生悬挂项：

   - head=D（刚死亡的最新 upvalue——timer 临时闭包常见形态），reaper 读
     `next=D.nextAll`，unlink 头部（`allUpvalues_=N`、`N.prevAll=nullptr`），随后在
     `delete D` 的 `~Slot` 级联窗口内被抢占；
   - mid-round mutator 恰在此窗口 `NewUpvalue()`：`uvM->nextAll` 读到 head=D（或
     读到已被 unlink 的 D），最终 `allUpvalues_=uvM` 且 **`uvM->nextAll=D`（已 freed）**；
   - 下一轮 reap 走查 `uvM → D`：freed 内存 [0..16) 被分配器覆写但 refcount（+0x20）
     保持死亡时的 0 → 再次 unlink（对陈旧 prevAll/nextAll 写入，二次破坏邻居链）→
     `delete D` → **libmalloc "pointer being freed was not allocated" SIGABRT**，
     与 `DrainOnlyRound+0x114` 逐字节吻合。

   28h 才命中的原因：需要 (a) round 进行中恰有 native wait 结束（漏洞 A/B 窗口）、
   (b) 该线程在 reaper 的 delete 窗口内恰好 push（该应用 timer 闭包 1.5kHz × drain
   round 每 2.7ms，概率可积）、(c) 死亡节点恰为 push 时的 head（LIFO 新建者最常死）。

## 影响

- rc 生产模式长驻 M:N 应用随机 SIGABRT；悬挂项的 unlink 还会写坏邻居链（`prevAll/
  nextAll` 陈旧指针写入存活节点），修复前进程剩余生命周期内可级联出更多破坏形态；
- 单 worker 模式同样暴露（round 由主线程/另一执行器运行时，结束 native wait 的
  worker 同样走早退分支）。

## 根因方向（修复面）

1. **漏洞 A**：`ExecutorNativeWaitEnd` 删除 `collecting_` 早退，无条件进入
   `MnEnterSafepointIfRequested`——arrival 循环的 `collecting_` 门（1392 行
   "wait without counting"）会等 round drain 完再返回；若期间有新 round 请求则按
   正常到达计数。runCollection 收尾的 `gcCv_.notify_all()` 保证无死锁。
2. **漏洞 B**：`MnEnterSafepointIfRequested` 的 GcGuard 早退区分两种情形——
   仅 **pending**（`!collecting_`）保持原语义（defer，quorum 等 guard 退出后的
   下一次 cadence 到达）；**in-flight**（`collecting_`）则持 `sched_->mu_` 等
   `gcCv_` 至 drain（等待本身不触堆，guard 临时对象由 native-held refs 注册表
   覆盖，gc_root_walk.h:335；rc/drain round 无 mark/sweep 更无此暴露）。
3. **防御 C**：`UpvaluePool` 的 `allUpvalues_` push/reap/ReleaseAllOpen/ForEachUpvalue
   全部收进池内互斥量（push 在 GcNew 已持 `registerMutex_` 的同类成本级上；reap
   分两阶段：锁内 unlink 收集、锁外 `delete` 级联）。使任何未来重新出现的
   mid-round mutator 都无法留下悬挂项。

## 复现命令

```bash
# 确定性单点无法复现 28h 概率窗口；用 wait-point 风暴注入 + 闭包 churn +
# 低 GC 阈值提高碰撞密度（AL_VM_STRAGGLER_SIM_COUNT 造多个 End 撞 in-flight round）
env AL_VM_STRAGGLER_SIM_WAIT=1 AL_VM_STRAGGLER_SIM_COUNT=200 \
  AL_CO_MN=2 AL_CO_MAXPROCS=2 AL_GC_THRESHOLD=2000 \
  timeout 120 output/bin/al tests/coroutine/test_co_safepoint_uvchurn.al
# TSan 构建下同命令直接点名 NewUpvalue push × ReapDeadUpvalues walk 的数据竞争
# （docs/agents/tsan.md），修复后两轮干净。
```
