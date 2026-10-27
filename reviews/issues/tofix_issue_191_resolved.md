# tofix 191 — FA 死对象 unref / 双重销毁：修复批次与验证记录

对应 issue 单：`issue_191_fa_dead_object_unref_capture2_20261016.md`（三份下游取证
error/error1/error2.log，要点内嵌在该单）。

## 根因链（定案过程）

1. `SLABDEAD` 转储：free 态节点 +0 qword = freelist next `0x...6810`，低位 dword 被
   fetch_add +2 → **free 后 2 次陈旧 GcRef** + 1 次 GcUnref。FRAMEREC 定位 busting
   unref 于 stdin 泵 `ForInAdvance`——循环源局部持有已死列表世代。
2. `SLABDBL` 转储：同一节点背靠背两次 rc 销毁、无中间 slab 操作——**对象 rc 提前归零**
   （少记一次引用），第二任持有者销毁即双重释放。写入者 = `TerminalBackend::_readRawBytes`
   原生读泵。
3. `[NATIVEHELD]` dangle：模块 API 句柄未 Release 而对象已亡——注册表（红方新增的
   sweep 可见性层）把该面从静默 UAF 变成确定性爆点，反向确证"提前归零"根因。

三张脸同根：**原生模块交接路径上引用收支失衡**。修复分两层：先落防护面（检测、
回放、注册表），根因配对面（pin 配对 + 容器插入核算）在下一批次收口。

## 修复批次（红方已合入）

| commit | 内容 | 验证 |
|---|---|---|
| `b1d2051f` | 切片以耗尽根壳（instsCount=0）顶置结束时按 DONE 完成并捕获返回值——删除 never-DONE 协程重派发循环（#189 同源），消除每轮 var 同步对陈旧 Slot 的反复 GcRef | 守卫 park_swap + chaos 在 stress+GC1 转绿 |
| `7fb386b3` | 原生持有引用共享注册表：Convert/Make 的裸 GcRef 纳入 GcMarkRoots 快照，释放时摘除——class-1（sweep 杀伤原生持有对象）闭合 | 聚焦 coroutine,gc,module 全绿（#192 两项基线红除外） |
| `15673ed9` | 死对象转储回放受害节点全量 64 槽 free 历史（path+时间戳）+ `AL_SWEEPLIVE_ECHO` 回显上限 | 下游 error2.log 已用其锁定双重销毁 |
| `c6bd0c7b` | 标记阶段对注册表条目探测 freed 毒影，dangle 限流打印 `[NATIVEHELD]`——error1.log 的 MarkPush use-after-poison 引爆点 | 同上 |
| `6892faed` | `CleanupLangSlotArgs` 释放对象参数 pin 时同步摘除注册表条目 | 构建绿 |

## 根因定案（2026-10-17 第二批次，`fb709a97`）

`GcCollector::UnrefChildSlots`（rc 销毁路径）只对手写特判的 string/bytes 子节点减引用，
**object/iterator/coro 类子节点（attrs/flatAttrs/容器元素/协程栈槽/result）一律泄漏 +
1**——被销毁父对象的子节点 rc 永远 ≥1 且不可达，被 sweep 在持有者脚下强杀
（SWEEPLIVE 洪水：cls=list/dict/AppEvent/Rect count=1 即此形态）；幸存持有者随后的
拷贝/销毁全部落在 freed 节点上 = SLABDEAD 的 +2 指纹、SLABDBL 双重销毁、NATIVEHELD
悬空——三张脸同一根因。修复：rc 销毁路径统一经 `ReleaseChildSlot` 对全部 GC 子节点
GcUnref（sweep 路径保持 ref-neutral，其子节点独立清扫）；守卫
`tests/gc/test_gc_rc_child_unref_churn.al`（AL_GC_THRESHOLD=1，2000/1500 轮 churn +
幸存者回读断言）三轮全绿。

## 2026-10-17 补记：统一释放批次已撤

`fb709a97`（统一子节点释放）+ `6211f1a5`（迭代器容器修正）两落两撤（终态 `0c4d2d61`）：
uniform release 破坏了 iter/`CreateIterator` 与 generator 路径的非 owning Slot 别名契约
（List/Dict/Set 容器 back-ref、generator yield/result 槽），启动即挂。根因结论（子节点
引用泄漏）维持不变；重落释放路径前必须先完成 Slot 别名契约审计（generator 两测 +
churn churn 守卫 + FA boot 零 bust 为判据）。

## 2026-10-19 匿名原生块定域：park/resume 无帧窗口 + for-in 边界（第八批次取证）

e2e smoke 自动化复现（7-30 分钟/次，无需手工交互）+ REFREC 三级调用者地址
（RA0/RA1/RA2）+ 每节点 last-op 表落树后：

- **匿名 native 块的真身**：ref 全部出自 out-of-line `Slot::SlotCopySlow`（经 GcRef），
  unref 全部出自 out-of-line `Slot::SlotDestroySlow`（经 GcUnref）——即 **Slot 拷贝/
  析构机器**。它们被记为 native（无帧）是因为发生在 `frameDepth_==0` 窗口：
  **coro park/resume 栈转移、resume 起点 module-var 全量同步（slice.cc:298-307）、
  InstCallIntrin 内 park 解卷**。TimerLoop 每 50ms park 一次（channelSelect 超时），
  每轮都产生一批此类 op —— 跷跷板 ±1 的形状吻合。
- **死亡批次形状**（受害节点全历史）：`ref,ref,unref,unref | ref,ref,unref,unref |
  ref,ref,unref,unref,unref` —— 第三轮 **2 构造 3 析构（净 -1）**；一个 Slot 拷贝被
  双重析构（struct-copy 双析构族，d8b268b7 修过一批，仍有漏网）。
- **已排除**：resume module-var 全量同步逐变量核算平衡（destroy old + copy new 配对）；
  channel select 状态（chan 裸指针 + sendValue Unpin）；调度器队列 pin（全部指向
  HeapFrame）；迭代器（List 快路径不建迭代器）。
- **剩余嫌疑**（下一批捕获定案）：InstCallIntrin park 解卷时参数栈的析构路径、
  park/resume 边界 exceptionHandlers/result 槽的转移。RA(2) 已就位，命中即得真实
  站点符号。
- **取证工具（本次落树）**：`NativeRefSite` 站点标签、REFREC caller 三级地址、
  node-op last-op 表（16384 槽）、crash dump 头 argv + image slide + ref recording
  状态行；ASan 死亡钩子与通用 SIGSEGV 路径均补 ref 环尾部。取证构建
  （AL_MEM_DEBUG on）下 ref 记录默认开（`AL_REF_REC=0` 显式关）。
- **教训**：smoke 复现循环用裸 `timeout` 只杀 harness、pty 子进程 app 成为孤儿
  （曾累积 11 个 50-136% CPU 的 main.al）。后续捕获一律前台短跑或先修 runner 的
  进程组收割；不做无收割背景循环。

## 2026-10-19 收官前状态：tide 现场全归因 + 修复落地情况

tide 下游（16:36，第八批修复后二进制）再次 SLABDEAD，取证全链就位后的定案：

- **受害者**：`_timers` 形态 list（bucket 4），free 记录 `path=rc frame=native`；
  15ms 后 `After`(264) / `_NextDeadline`(267) 帧触碰死节点 bust（loadedCount=1）。
- **致命 free 的三连析构**（无帧窗口，t=28906345）：`InstForInAdvance+0xb9c`（主流程
  pop）、**`InstForInAdvance+0x54d0`（landing pad——异常解卷路径）**、
  `SlotMoveAssignSlow+0xf0`，对应仅两份 Slot 拷贝 —— **2 构造 3 析构的净 -1 实锤**，
  且发生在 park 解卷（CoroParkedSignal）穿过 for-in 的窗口。
- **landing pad 服务的异常 = StopIteration 族**（generator/迭代器 for-in 耗尽）——
  generator for-in × 循环体 park 是未覆盖的交互形态。
- **已落修复**（857110de）：`DeferTempRootRelease` 指令级临时根，闭合 intrinsic
  返回对在落栈前的无根窗口（returnPair 的 pair 不再进宽限——churn 守卫里
  SWEEPLIVE 对形噪声消失）。**但 tide 现场证明该窗口不是致命 free 的那一环**。
- **park-churn 守卫**（1bf30c89）：list/dict for-in × 循环体 park × GC1 × stress
  4/4 零 bust（island 裁定守住 sweep 侧）；generator-drain 变体放大出
  `unrefOps-refOps=+4..+15` 的过放证人，且 worker 出现疑似失唤（170s 超时未完成）
  —— 下一批：守卫 genQueue 路径排查失唤 → 确定性 bust → 定位
  ForInAdvance 主流程 pop 与 landing pad 的重复析构对象 → 修复。
## 2026-10-19 ASan 现行抓获：dispatch 读已释放 receiver + 系统性净负账

FA 下游（17:01，全部修复后二进制）新现场不再走 SLABDEAD 检查，而是 **ASan 直接
abort**（use-after-poison，slab 毒化的 freed 槽）：

- **崩溃点**：`InstCallMethod ← InstCallMethodImm` 深处（+0xe028）调
  `FlatHashMap<uint,Slot>::Find` → `vector<Bucket>::empty()` 读**野指针**——
  **方法 dispatch 的 receiver 对象（含 attrs）已被释放**（slab 毒化 quarantine，
  AL_SLAB_TRAP 生效，free 后 58-73ms 才被读到）。
- **killer 链（free 环 + node-op 终账）**：t=30420124 一个**无帧原生 burst** 连续
  rc-free 16+ 节点（`allocator<Slot>::destroy` 批量析构 = 某 `vector<Slot>` 容器
  整体清空），receiver 在其中；受害节点终账 **refOps=264 / unrefOps=273（净 −9）**，
  lastUnref RA(1)=0（深帧不可靠）。比例 ≈ 每 30 次拷贝缺 1 次 ref —— 系统性少计，
  非单点。
- **全部拷贝/析构站点已符号化**（SlotCopySlow/SlotDestroySlow 的 RA2 链）：
  InstForInAdvance 三处（elem push 0x9cc / pop 0xb7c / pad 0x54b0）、
  InstCallMethodImm（append 边界 0x3dc0）、IntrConv（list 字面量 0xb4e4/0xbf44/0xc31c
  = returnPair 同构）、InstBinaryAdd（字符串拼接 Slot::String）、
  InstLoadLocalReturn / InstLoadLocalCallMethodImm / SlotAssign/MoveAssignSlow、
  **allocator<Slot>::destroy（vector<Slot> 批量析构，无帧 burst 的本体）**。
- **下一步（免猜）**：ASan 报告自带指引——`ASAN_OPTIONS=poison_history_size=<N>`
  可给出**投毒（free）时的完整 C++ 栈**；下游下次复现带上该 env，即得 killer
  的精确调用链，无需再从 SlotCopySlow/DestroySlow 的 RA 链反推。

## 终验判据

- `AL_SLAB_TRAP=1 AL_FRAME_REC=1 AL_SWEEPLIVE_ECHO=8 ../alang/output/bin/al main.al`
  交互至 q 退出：零 `[SLABDBL]`/`[SLABDEAD]`/`[NATIVEHELD]`。
- 聚焦 coroutine,gc,module 三类别全绿（#192 两项基线红除外）+ 全量三轮含 stress。

## 2026-10-17 第四批次：统一释放重落（补队列 pin 与帧槽引用后收口）

gdb 硬件观察点对受害者（入口命名空间 Object）的 ref/unref 全历史回放：2→1→0 两次
unref 均来自生成器 HeapFrame 销毁路径 `ReleaseChildSlot`（gc.cc:735）经
`Slot::GcPtr()` 追到函数槽的**定义模块弱背针**（`CallableExt::module`，slot.h:534）——
帧槽里存的不是命名空间对象槽，而是 G7 等全局函数槽（vars[115]/vars[118]，data_ 标签
0xFFF3=function），uniform release 顺弱边偷走了 moduleCache_ 的 pin。本批两处别名形态：
① 调度器 localQueues_/globalQueue_/readyQueue_/pendingWakes_ 以裸指针驻留协程帧（co
生成帧的 spawn 锚被 InstCo 配平后队列零持有）；② 函数/类槽的定义模块弱边被 rc 销毁
路径当 owned 引用释放。收口：队列插入统一按 `queuePinned` gate GcRef（pop/pull 转移给
runner，FinishCoro 既有 ownership unref 消费，park/run 循环不叠加引用）；
`ReleaseChildSlot` 对 function/graph/class 槽跳过弱边 unref。聚焦 coroutine,gc,module
三轮：220/220、218/220（#192 两项基线红）、156/157（test_co_state 既有 stress 抖动）。

## 2026-10-18 补记：迭代器容器引用收口（第三条弱边）

REFREC 取证：首击 bust 的受害节点是一个 mid-iteration 的 list（rc 路径提前归零），
busting 帧 AnsiLexer::Feed（atui，coro=3），free 后 stale ref count=2。归因：
`CreateIterator`（iterator.cc）对 List/Dict/Set 容器只回指不持有（tracing-only
back-ref），一旦最后一个真实持有者释放 pin，rc 路径即在迭代中途 free 源容器——此前
数月被父对象子节点 pin 泄漏掩盖。收口（第三条弱边）：`CreateIterator` 对一切非
interned 容器 GcRef（迭代器生命周期内拥有容器），`UnrefChildSlots` /
`ClearChildSlots` / `Iterator::Reset` 对全部容器种类释放；守卫
`tests/gc/test_gc_iterator_container_lifetime.al`（AL_GC_THRESHOLD=1：显式 iter 丢源、
临时 for-in、迭代中重绑外层变量、dict 源）。聚焦 coroutine,gc,module 三轮：
221/221、219/221（#192 两项基线红）、156/157（test_co_state 既有 stress 抖动）。

## 2026-10-18 根因收口：sweep 提前释放（第五/六条弱边的共同上游）

最新现场（21:02）：`[CALLDEAD] dead receiver obj=0x7f17e556d610 method=append`，
崩溃帧 `TerminalBackend::_readRawBytes`（atui/terminal/backend.al，coro=3），受害
list 的释放头 count=1——又一次"持有者活着、对象被释放"。至此六批点修全部收口后
仍复现，取证升级为**持有者岛屿扫描**（`AL_SWEEPLIVE_SCAN=1`，提交 e56d0132）：

- 2016 条 victims 全部"VM 侧零持有者"（堆对象/协程栈/upvalue/执行器栈全遍历）。
- v2 修复 toFree 盲区后出现决定性链条：
  `victim(list) ← elem[0] ← holder List(rc=0, marked=0)`——**rc 已归零的僵尸
  List**。它的子元素 pin 要等 sweep 末尾 EndSweep 排空 deferredFrees_ 时
  `UnrefChildSlots` 才释放；而 mark 阶段判定不可达的子元素当轮就被 sweep 先收，
  EndSweep 的延迟释放随即 unref 到已释放内存 → `[SLABDEAD] dead-object unref`
  （loadedCount=0 形态）。mark(可达性) 与 rc(消亡时序) 的窗口竞态。
- atui 三个 native 模块（text/image/diff）逐一核对：纯函数式、无静态 LangSlot/
  Object 常驻、无回调注册，排除"atui native 长期持货"假设；僵尸窗口竞态与全部
  现场形态吻合。

**机制修复（e56d0132）**：SweepPhase 对"未标记但 rc>0"的对象改行宽限收集——
GcHeader 增加 `sweepGrace`，连续 2 轮不可达才收（可达即清零）；真循环引用第 3 轮
照常回收。僵尸排空在同一轮 EndSweep 内完成，受害者下一轮 rc=0 走正常 rc 释放，
提前释放窗口整体关闭。配套取证：岛屿扫描（含 toFree 集合、执行器 savedStack、
retainedCallable 面）、slab 页/内存映射归属扫描（命中地址按 /proc/self/maps
路径归因模块）、coroNativeContext 普查、宽限入场时 REFREC 末尾采集者 stamp。

验证：gc 32/32×2 轮；coroutine,class,module 主轮 242/242（single-worker 轮的
test_co_mn_gc_result_waiters / test_co_wait_chain_native_stack 经 stash-基线确认
为 master 既有失败，与本改动无关）；FA pty soak 12/12、8/8（grace 开启前后捕获
对比：预修复期每轮数百条 sweep-live 释放，修复后仅宽限窗内一次性回显）。

**后续加固方向（外部 native 模块隔离与可定位性）**：
1. 僵尸窗口本质是"延迟释放持有子 pin"与"可达性判定"的时序耦合，长期方向是
   deferred free 入队时同时持有队列侧 pin（子元素到排空时才真正失持）。
2. native 模块故障隔离：模块边界已统一 try/catch + SetPendingError；SIG 级故障
   仍会带崩进程，出进程隔离（独立宿主 + IPC）为长期项；短期通过崩溃取证链的
   模块归因（ASan 栈 + maps 归因已具备）把"VM bug vs 模块 bug"的判定自动化。
3. AL_SWEEPLIVE_SCAN=1 已固化为常驻取证工具（模块无关），配合 REFREC 采集者
   stamp 可直接回答"谁最后拿了引用"。

## 2026-10-19 收口：宽限收集的孤儿 pin 泄漏与整机加固（第七批次）

现场（10-18 22:35，error.log）：`IsGeneratorObject`（for-in 迭代源探针）读野指针
SEGV，T7 worker；崩溃前 4 轮 sweep 各回显 8 条 SWEEPLIVE（list/dict/AppEvent/
MouseEvent，rc=1）。岛屿扫描（本次 soak 实跑取证）确认每轮形态一致：
`victim(rc=1) ← elem[N] ← 僵尸 List/Dict(rc=0) ← EXTERNAL`。

**根因定案：sweep 路径的孤儿 pin 泄漏**。SweepPhase 释放被清扫对象时走
`ClearChildSlots`（引用中性，只清槽不 GcUnref），前提是"子对象要么同轮被清扫、
要么由存活持有者独立拥有"。但宽限机制引入第三态：子对象未标记且 rc>0（唯一
持有者是本轮被清扫的僵尸容器）——僵尸被清扫后其 pin 永久泄漏，子对象成为
不可达、rc=1、finalizer 永不执行的孤儿；下一轮宽限到期被 sweep 强收（持有者
脚下释放 = UAF 族），或被宽限拖到第 3 轮整批强收。FA 事件管线每帧产出此类
僵尸→子链，第 3 轮强收正好落在 for-in 迭代源/事件分发槽上——历代崩溃签名
（CALLDEAD / SLABDEAD / 野指针）皆此一因。

**机制修复（三件套）**：
1. `8649cd36` sweep 释放被清扫对象的子 pin 统一改走 rc 路径同款
   `UnrefChildSlots`（GcUnref + 清槽）：僵尸容器的死亡当场把子对象 rc 归位，
   子对象由 rc 路径正常销毁（finalizer 恢复执行，FsContext 等 native 资源
   不再泄漏）。跨线程销毁与 all-objects 发布在 round 期间 defer 到 EndSweep
   （GcHeader::sweepGrace bit31 作 round-active 销毁声明，fetch_sub acq_rel
   发布，sweep walk acquire 读配对），EndSweep 排水用哈希集跳过本轮 toFree
   成员（原线性 find 在 threshold-1 churn 下 O(n²) 卡死 barrier，sysmon
   20s+ safepoint unreached）。
2. `33764a72` 宽限到期的"未标记 + rc>0"对象不再无条件强收：holder-island
   裁定——有 marked 持有者（mark 漏边）或无 GC 持有者（C++ 持有）→ 保留
   （heap 链上留着，rc 路径在真持有者释放时正常回收）；整岛闭合于未标记
   GC 对象（真循环）→ 照常回收。每轮 64 次全堆扫描预算，超支默认保留
   （漏收可恢复，错收即崩溃）。
3. `c8d5b077` M:N：worker 退出即时 delete executor 与 shutdown 期 barrier
   收集的 RegisteredExecs 快照竞争（UAF）——改为 retired 名册，快照仍可见
   （帧 stale 但可标记），MnShutdownWorkers join 完成后统一释放。

**取证修复（c3b682ab）**：sweepLiveLogged_ 序号双计（echo 分支先 ++）导致
raw 内存归属扫描从不触发；slab/maps 走查器补 no_sanitize(address)（读毒印
槽位是其本职）。FA soak 实跑验证：`[SWEEPLIVE-SCAN] slab scan: 3 hit(s)` +
mem hit 按 maps 区段归因（0x50x anon = malloc 堆 C++ 容器）首跑即出。

**验证**：gc 全类别 2 轮 ✓；coroutine,class,module 聚焦 3 类（class/module
全绿；coroutine 仅剩 #192 两项 single-worker 基线红 + test_co_state_pins
既有 stress 抖动）；FA pty soak 4/4、2/2（零 SLABDEAD/SLABDBL/NATIVEHELD/
ASAN，SWEEPKEEP=0——孤儿 pin 修复后僵尸根系子对象当轮经 rc 路径正常死亡，
裁定保留路径零触发）。

## 2026-10-19 终局定案：thread-cache freelist 污染（对 freed 槽的 Slot 写）

tide 下游两份新签名完成闭环：

1. **[SLABPOP] 指纹**：thread-cache freed 槽的 freelist next 被写成 **一个 Slot 的
   data_**（0x...f0f，tag=0x0001 + 指针位，未对齐尾数 f）——**对已 free 槽做 Slot 写**
   （double-free 后写 / free 后 UAF 写）。
2. **延迟爆炸**：被污染的槽随后被 Alloc pop 交付，解引用野 next → SIGSEGV 于
   `SlabAllocator::Alloc`（main 线程 `sys.frameInfo` 调用路径
   `SysFrameP(libsys) -> ApiGetFrameInfo -> GetFrameInfo -> OrderedHashMap 扩容 -> Alloc`）。

历代签名（SLABDEAD / SLABPOP / ASan Find-UAF / Alloc SEGV / SWEEPLIVE）皆为该污染的
不同投影；此前"引用计数净负"的终账受节点地址复用污染，不可靠，已撤回。

**修复面（红方接手项）**：
1. slab `Free` push 前加 double-free 校验（cache 链 / quarantine 双查）；
2. FreeNode 增加 per-size-class stamp 字段，pop 时校验——把污染写入者收窄到
   精确 size 类与写入时间窗；
3. 对 frame 生命周期与 module API 交接（GetFrameInfo/SysFrameP 路径在列）做
   GDB 硬件观察点专项（batch-4 方法论），锁定对 freed 槽做 Slot 写的确切代码。

本会话交付：取证设施 4 commit（REFREC 三级 caller/node-op 表/killing backtrace/
深度遥测/VerifyPtr 缓存）+ DeferTempRootRelease + park-churn 与 shared-object
race 两个守卫 + 全部现场归因文档。

## 2026-10-20 修复落地：SlabAlloc 退役缓冲（quorum 排水）

**机制修复（9859836）**：`SlabAlloc::deallocate` 不再把容器缓冲立即归还 slab
（thread-cache/quarantine），而是退役进 quorum 排水表——**直到下一个 GC quorum
（全部 ALang 线程停顿）才真正 Free**。并发 Find 读到的是旧快照（内存有效）；stale
Slot 写落在退役缓冲内部（整块稍后释放，内部损坏无关紧要）——**freelist 污染类
被结构性消除**。内存上界 = 一轮 GC 的释放量（与既有 quarantine 同界）。

验证：park-churn ×N PASS 零内存事件（含 stress+GC1+trap+ASan）；shared-object
race 150s churn 零内存事件（ASan 全程在场）；tide e2e_mouse 全程跑完零内存事件。
同时撤销了今日误加的 VerifyThreadCaches 探针（freed 槽毒化窗口 [8..size) 覆盖
canary 位，探针必然误爆）。守卫 generator drain 改 channel 交接（list 无 shift）。

**遗留观察项**：shared-object race 守卫在 stress 下预算超时（setattr/delattr
churn 重量级），需调轮次/预算；e2e_mouse 的 7 个功能断言失败为独立运行环境
缺 fixture 启动条件所致（app 未渲染），须用 tide 自己的 runner 复验。

## 2026-10-20 退出时崩溃定案：~VM/ReleaseAll 不停止 M:N workers（已修）

FA 下游退出时 SLABDEAD（kill backtrace：worker 7 仍在跑 coro=3 的
`InstForInAdvance+0xb7c` pop 析构）：**正常退出路径 ~VM→ReleaseAll 从不调用
MnShutdownWorkers**——只有 panic 路径先停 workers——worker 的切片在堆整块释放
进行中继续触碰对象。修复：~VM 与 EmergencyReleaseAll 入口插入
`MnShutdownWorkers(false)`（幂等；panic 路径双重调用安全）。守卫
`test_co_exit_during_churn.al`：双 churner 死循环 + 主协程中途 exit(0)，
rc=0/EXIT-OK 为绿，ASan UAF 为红；stress ×2 + 常规 ×3 全绿。

## 2026-10-20 新增面：协调者丢失 kick 挂起（树内确定性复现）

shared-object 守卫在 plain 环境下确定性卡死：READY 协程滞留 readyQueue_，
9 workers 全部 idle-pop-wait，main 阻塞于阻塞泵（watchdog dump 三要素齐全）。
机制：`EnqueueRunnable` 的 coordinator-kick 被 `pendingWakes_` 去重分支跳过
（`needKick=false`），而该协程实际在 readyQueue_ 等待派发——阻塞泵永不返回。
watchdog dump 三要素：readyQueue=1 + workers idle + pump 静默。
修复方向：kick 判定与 pendingWakes_ 成员资格解耦（readyQueue_ 非空即 kick），
或 pendingWakes_ 条目在入 readyQueue_ 时同步摘除。属挂起类，非内存破坏。

## 2026-10-20 COROTRACE 级定位：睡眠计时器唤醒丢失（151 parks / 150 wakes）

race 守卫（plain 环境）在 `AL_CO_STATE_TRACE=1 + AL_CO_TRACE=1` 下确定性卡死，
trace 尾段：coro id=1 的 `force ->3`（WAITING，sleep(0) park）计 151 次，
`unblock` 仅 150 次——**恰一次 park 的唤醒永久丢失**。卡死时事件循环状态：
Timers: 1（armed，deadline 已过 10ms+，"firing: 0"），Watchers: 0，
readyQueue_: 1，watchdog 判 "nothing armed on the event loop"。

**已排除**：EnqueueRunnable 分支 3 的 coordinatorPumping_ 门控（已改无条件
kick，卡死依旧 → 丢失发生在并行模式分支 1/2 或计时器交付层）；CoroUnblock
REJECT（trace 无 REJECT 行——**计时器回调根本没执行到 CoroUnblock**）。

**收敛的嫌疑层**：`time.sleep(0)` 的 0ms 计时器交付链——armed 计时器过期后
`FireExpiredTimersInLoop` 恢复并要求"下一泵周期交付"，而 pump 返回→扫描空→
重入泵的循环中该交付被吞（stopped 标志与 RunEventLoop 入口清位的竞争窗口），
或 SleepTimerCb 的 ctx 匹配在 gen/包装层丢失。**下一步（红方/下会话）**：
lldb 断点 `SleepTimerCb`/`CoroUnblock`/`FireExpiredTimersInLoop`，在守卫卡死
窗口内单步——丢失发生在哪一环即可一击修复。守卫本身即确定性复现入口。

## 2026-10-20 mark-root 不可见定案 + 快照追踪落地 + 剩余 double-release 精确栈

**修复（已提交）**：GcMarkRoots 新增 2a 节——遍历 `codes_` 追踪
`Code::cachedClassInitVars` 快照（owning refs，此前对 mark 完全不可见）；
island 扫描同步增加快照持有者归因（`edge=cachedClassInitVars[i]`）。
`TryUseCachedClassInitVars` 的保留拷贝语义已文档化（快照持有 + 实例持有
对称释放）。

**剩余 double-release 的精确栈（mx2，poison_history 首次完整捕获）**：
- 毒化（free）链：`SlotAssignSlow ← InstLoadAttr+0x103c4（attrs 填充/赋值）
  → GcUnref → UnrefChildSlots → ReleaseChildSlot → GcUnref → FreeObject → 毒化`
- 读取：同族 `InstLoadAttr+0x2448` 读毒化槽
- 定性：**attrs entry 被赋值覆盖（旧值销毁）时，另一存活槽仍别名引用同一
  对象（一份计数、两处持有）→ 连锁释放后读方踩 Freed**。类 attr-init 的
  借用/持有不对称在继承链重建（矩阵测试的继承形状）下被打破——函数槽有
  cachedPlainMethodClosure 独立持有故不炸，值槽（list/dict/set）炸。
- 修复方向：继承链重建时 attr 值的所有权审计（flatAttrs/attrs map/快照
  三方持有计数），参照 d8b268b7 struct-copy 方法论做 GDB 观察点专项。

## 2026-10-20 mx3：poison history 完整链 + inline cache 失效窗口定案

`test_class_inherit_matrix` 在 GcMarkRoots 快照追踪（2a）落地后仍复现
use-after-poison，poison_history 首次给出完整双栈：

- **free 链**：`SlotAssignSlow ← InstLoadAttr+0x103c4（attrs 填充/赋值内联区，
  LazyPopulateAttrs/Insert 的 bucket 覆盖）→ GcUnref → UnrefChildSlots 级联
  → FreeObject → 毒化`
- **read**：同族 `InstLoadAttr+0x2448`（inline cache / Find 路径）读同一毒化槽

**定案**：InstLoadAttr 家族的 inline cache / 惰性填充与 attrs map 结构变更
（Insert 覆盖 / Rehash 扩容）之间存在**指针失效窗口**——assign 销毁 entry 旧值
（rc−1 级联）后，缓存/别名路径仍持该槽的引用。DeferFree 把窗口从立即 UAF 推到
quorum 后，但失效本体未除。**修复方向**：attrs map 结构变更时失效 inlineCache_
（slice.cc 已有 swap 后 Clear 的先例），以及 LoadAttr 读路径对 cached 指针的
代际校验。

**遗留挂起族**（非内存破坏）：丢失 sleep(0) 唤醒、race 守卫 quiescent-pump
挂起——747cefbb 的 channelSelect rendezvous 已覆盖 select 面；纯 sleep(0) 面
按台账 lldb 断点方案移交下会话。

## 2026-10-21 mem_suite string_join/bigstring FAIL_LEAK 取证（红方批次，同族引用核算）

全量门禁（release，macOS）在修复 #193 残余/#196/#192 后仅余 mem_suite 两语料红：
`string_join`（197MB not released，slope 0.26→189kB/sample）与
`bigstring_container_churn`（6.2GB not released，slope 136→179kB/sample）。本批定位：

1. **泄漏形态钉死（AL_GC_THRESHOLD=100 + AL_MEM_DEBUG=1 单内对照）**：
   - `list.append(<堆上 GcString>)` 形态逐迭代累积不可达 rc≥1 字符串：
     `append(str(j))` 1.33/迭代、`append(常量+常量)` 2.9/迭代、
     `append(串拼结果)` 10.8/迭代（2000 迭代 → 21578 live strings）；
   - 字面量（interned）append 完全干净（live=7）——**只有堆分配字符串经过
     CallMethodImm 快路径入容器才漏**；
   - 纯串构建不入容器（str-only / add-only / concat-var）零泄漏。
2. **排查排除项**：JIT（AL_JIT=0 同漏）、SlotAssignSlow 保留序（d2d1db6c 收支中性）、
   二进制加法/IncLocal 融合路径静态收支平衡、SlotStack::PopBack 析构正确、
   GcNew(rc=0)+Slot::String(GcRef) 配对正确、StoreUnique 无池驻留。
3. **与 sweep 宽限的交互**：不可达 rc≥1 字符串由 grace-collect 兜底回收
   （2-3 轮），轮次被 GC 请求间隔（100ms）与自适应阈值棘轮双重节流 → 存量池
   ≈ 2-3 窗口的分配量；196 修复（O(1) 退役判定）去掉 O(n²) 拖累后语料提速
   ~20x，窗口分配量等比放大，`bigstring` 由「斜率被拖慢掩盖」转为显形。
4. **本批已落缓解（`d6682c96`）**：retired-bytes 压力旁路 + 守卫内阈值行程即请求
   round —— string_join 峰值 670MB→290MB；string_join/bigstring 判定仍红
   （grace 池本体未消）。

**下一步（红方/专项）**：以 REFREC 对 `append(str(j))` 最小形态（1.33/迭代）做
逐 ref/unref 对账——嫌疑收敛在 CallMethodImm 快路径 arg 停靠（`Slot &arg =
CurrentStack().Back()` 引用跨越 `elements.push_back(arg)` 拷贝 + `PopBack` 析构
的窗口）与 CallIntrin 返回值 pin 配对（857110de 引入的跨 safepoint 根）。
判据：最小形态 live 稳定在 O(1)（现 ~1.3/迭代）、mem_suite 29/29。

## 2026-10-21 tide 43.7min soak dead-unref 定性 + ut_event"挂起"证伪 + verify 预算化

**tide 02:10Z 崩溃（al_crash_20261021T021010Z_12750）**：43.7min 后
`BustDeadUnref ← InstCallMethodImm ← RunCoroSlice ← MnWorkerLoop`（worker 线程，
coro=8 `TerminalBackend::_readRawBytes` state=1）。victim ref history（REFREC 全
环）显示该对象全程 ref/unref 平衡 churn（HandleChannelMethod / InstStoreAttrImm /
InstForInAdvance / allocator<Slot>::destroy 站点），t=2621349 仍活跃，
t=2621577 经 rc 路径归零释放，33ms 后 stale slot 再 unref → **RC 记账面（漏
ref 或错转移）而非 mark 缺口**：gc seq=164 的 sweep-live 记录只是首次 grace
进环的观测，victim 后续由 RC 正常释放。嫌疑层：native 模块交接边界（REFREC
caller 含 `Slot::MakeObject` 深站点）——纯 ALang 形态（新增
`test_co_channel_rc_churn_soak.al`，AL_GC_THRESHOLD=1 ×6）零 SLABDEAD，
grace/verdict（SWEEPKEEP）守门正常。

**ut_event"挂起"证伪**：atui runner（tests/run.sh:45）默认 `AL_MEM_DEBUG=0`，
ut_event 预算特意 300s（注释：ASan 取证税 ~100x，事件套件 ~220s）。本会话
此前所有 rc=124 均为错误跑法（取证层全开 + 120s 预算）的产物。按 runner 方式
复测：`AL_MEM_DEBUG=0` 300s 预算 → **rc=0，209/209 PASS，231s**（与其自录基线
一致）。同时 `sample` 实锤 verify 遍历曾占单轮 Collect 秒级（72k 节点 ×
ASan 插桩 upper_bound），已修（70985e22，16k 节点/桶/轮旋转窗口 + 进度 tick）。

**quiescent 探测器验收**：压测死锁（bounded-channel 双满）被 30s watchdog
准确捕获并 dump；新增的 pendingWakes_/earlyWakes_/live-coroutine census 使
park 形态（selState/parkedChan/retryPc）在 dump 内一步可见。

**下一步**：(1) sleep(0) 丢失唤醒面按原方案复现；(2) tide RC 面需带 atui
native 模块的 churn 形态（REFREC MakeObject 站点对账），或以 REFREC caller
偏移直接审计交接路径。

## 2026-10-21 sleep(0) 丢失唤醒面：当前二进制不复现 + 回归压测落地

原确定性触发（race 守卫 + 双 trace，plain 环境）×8（含 AL_GC_THRESHOLD=1 压力）
全部通过，trace 尾段 park/wake **150/150 平衡**（原症状 151/150）。新增
`test_co_time_sleep_zero_churn.al`：5 coro × 1500 轮 sleep(0)（全 run 7500 次
park），事件循环无其他 armed 项，直击"pump 重入吞交付"窗口；并行 ×8 +
单 worker ×3 全部通过。结论：747cefbb（channelSelect rendezvous）与 a024375a
之间的改动已覆盖该交付竞争；台账条目保留 lldb 方案为复现时的下一步。

**回归门禁记录**：全量 2 轮 1159/1160，唯一红 = mem_suite 内
stress_heavy / coro_lifecycle FAIL_LEAK（GC live floor 增长，grace 池同族）。
`AL_SLAB_VERIFY=1` 对照（verify 遍历全关）数字一致（+23941/+7535 vs
+23969/+7649）→ 预存在失败，与 70985e22 的 verify 预算化无关；台账旧红
string_join/bigstring 本轮已绿（判定面随负载漂移）。

**tide 侧遗留（app 层，非 VM）**：e2e_boot/env/mouse/scm/sizes 5 项功能断言
红（无任何内存事件，AL_SLAB_VERIFY 对照同样红）——属 tide/atui 侧问题，
建议以 release 二进制或 app 侧时序排查。native 边界 soak（ut_app 96/96 ×3 +
ut_event ×3，AL_GC_THRESHOLD=1 + 取证全开）零 SLABDEAD。

## 2026-10-22 取证升级 + ref 侧防护：move-assign 别名消费定案方向

**新取证基建（已合入）**：ref 环记录每次操作的 `slot=`（驱动槽位地址）与
`rc=`（操作后计数）；ledger 无条件打印（refOps/unrefOps + 最后调用者）；
`GcRef` 增加 dead-object 防护（GcRefDeadProbe，与 unref 侧对称）——
此前对已释放节点的 ref 会 fetch_add 空闲链表链接（rc 读回 freelist+1，
如 260904465/232520977），静默腐蚀分配器并在无关代码处野崩（SIGBUS、
"list" 字符串当指针、pop-linkage bust 全部由它制造）。

**树内复现稳定化**：tide soak（TIDE_APP_DIR 指 tide checkout）约 5-20
分钟必现；单 worker（AL_CO_MAXPROCS=1）同样复现 → 排除 M:N 竞态，
为确定性丢引用。杀点家族：`InstForInAdvance+0x9cc`（源表达式拷贝）/
`InstCallMethodImm`；地点 InputLoop/_NextDeadline/_DriveByte(Feed)。
纯 ALang 形状镜像（send-park for-in / timer-heap / closure churn ×6+
stress 轮）全绿 → 缺口在 tide 特有机制（module 边界交付的 chunk 等）。

**定案方向（rc 轨迹证据）**：释放驱动 = `SlotMoveAssignSlow`（重赋值
destroy-old），把**别的槽位所引用**的对象减到 0（别名消费：move-assign
的 old-value destroy 吃掉了 eval 栈槽位的引用），随后 for-in 的下一轮
源拷贝撞死对象 → 现在被 ref 侧防护当场归因。下一步：审计全部
move-assign 站点（call.cc:820/1091/1187、fused.cc:788/828 的
vars-restore、StoreSubscript 旧值路径）的自别名/跨槽别名可能；并核对
for-in 每轮重求值源表达式语义与中途重赋值持有者的交互。

**本轮已修**（264f8c21 / 8537d91a / 0a34f7b7 / 30041e91）：channel
recv/tryRecv GcNew 窗口 value 根保护 + select inbound commit 漏 unpin；
槽位级取证全套；GC Stress 轮 + --no-stress/--stress-only；三个崩溃
形状守卫用例 + soak 排水修复。门禁：GC Stress 40/40，
coroutine+gc 双轮 201/201×2。

## 2026-10-22 补记：eval 栈引用失效进入嫌疑链首位

move-assign 站点审计：`SlotMoveAssignSlow` 仅由 `operator=(Slot&&)` 调用
且事后 neutralize 源槽位，槽位级语义正确。但 ref 轨迹显示释放驱动的
destroy ctx 指向 eval 栈缓冲地址、而 bust 的 GcRef 来自另一处对同一
（已释放）对象的持有——指向 **eval 栈扩容时的引用失效**类缺陷：
`SlotArgsView` 是裸指针视图（vm.h:1405 `const Slot* data_`），任何
handler/指令在持有视图或 `Slot&` 期间触发同一 `SlotStack` 的 Grow
（EmplaceBack 超过 cap 时整体搬迁，旧缓冲释放）都会悬空——首个
SIGBUS 脸（HandleChannelMethod 对垃圾指针 GcRef，地址非对齐）与该
机制吻合。下一步：逐个审计持有 `SlotArgsView`/`Slot&`/`Slot*` 跨
`CurrentStack()` 变异的站点（method dispatch 入口、InstCall 系列、
HandleXxxMethod 的 park 重入路径），并以 AL_SLAB_TRAP + ref 环
slot= 戳验证修复前后。

## 2026-10-22 终版定案：裸拷贝进帧存储（use-after-move 类）

ref 侧防护落地后首个 bust 给出完整槽位级链条（al_crash_...T075405Z）：
`chunk = ReadRaw()` 重赋值经 SlotMoveAssignSlow 释放旧 chunk（rc 1→0，
正确）；随后 code=267 pc=24 的**另一帧槽位**仍持有该对象并复制 →
BUST（rc=freelist+1）。即存在某处把 chunk 以**无引用副本**装入帧槽位
（返回值交付 `prevFrame.slots.EmplaceBack(std::move(slot))`、参数装配、
FrameSlots 内部搬移三选一），真实持有者重赋值后该副本悬空。下一步：
审计三条路径的槽位拷贝是否全部走 Slot 拷贝构造（+1）；取证现已做到
每次 bust 即时归因（slot= + rc= + ledger + 杀手栈），修复后 soak 转
绿即为终验。

## 2026-10-22 补记 2：in-tree 确定性复现器落地（RED）

`tests/eventloop/test_eventloop_mn_idle_gc.al`（+eventloop 类别进
ALL_CATEGORIES 与 stress 轮）：主线程 idle-pump（select 2ms + sleep
1ms 交替）+ 9 worker channel 风暴 + map/filter 回调 + logging.format +
threshold=1 —— 8/8 确定性触发看门狗 "quiescent blocking pump"，现场
状态：主协程 `state=RUNNING + queued=1 + Call stack (empty)`，其 sleep
timer 到期后的 CoroUnblock 被 "rejected non-WAITING" 拒绝（唤醒永久
丢失），worker 全部 parking 在 bus send 上等主协程消费。trace 加 tid
后确认主协程全部操作在主线程（无跨线程切片）。

已落地加固：safepoint 屏障等待 250ms 超时重到达（quorum `==` 竞争
丢失可自愈）；coro trace 全线带 tid。下一步（按序）：审计主协程
park 路径为何留下 RUNNING（slice-start 后无 slice-end 的状态机去同
步）；MnPullIfQueued 弹出时按状态丢弃陈旧条目；pty PtyRead 的
`drained` GetAttr pin 泄漏；atui 原生模块未声明持有（已授权）。
守卫当前 RED——VM 修复落地即转绿，这是看护能力按设计工作。

## 2026-10-24 终态更正：守卫 RED 是测试设计死锁，非状态机去同步

`test_eventloop_mn_idle_gc.al` 的确定性 RED 由**测试自身的算术死锁**构成，
与主协程 park 状态机无关，两种收集器模式下同样命中（FULL 亦 abort）：

- 生产 9 worker × 80 send = 720 事件进容量 4 的 bus，主循环固定 300 轮、
  每轮至多 1 recv——300 < 720，循环结束时必然残留被永久 park 的发送方；
  尾部 `w.wait()` 等待的对象永远等不到 bus 空间（唯一能 drain 的主协程
  正是等待者本身，嵌套 pump 无法运行它）。
- `done = channel(8)` 容量小于 9 个 worker 的 `done.send`——第 9 个完成
  事件也会 park。
- 工单早前记录的"主协程 RUNNING + queued=1、sleep timer 唤醒被
  rejected non-WAITING 拒绝"均为死锁的自然表象：RUNNING 是主协程正在
  `w.wait` 的嵌套 drive 中合法执行；queued=1 是 drive 目标不经
  readyQueue 弹出直接 RunCoroSlice 的无害伪影（round-robin 扫描跳过
  `other == hf`）；被拒唤醒属于主协程早已越过的最后一次 sleep 定时器，
  丢弃正确。

**修复（测试侧）**：主循环改为对 `[bus, done]` 双通道 select 排空至
9 个完成事件全部到达（守卫形态保留：bus 仍被瞬时填满、idle-pump 窗口、
AL_GC_THRESHOLD=1）；`done` 容量提到 16。修复后默认模式 + 单 worker 模式
确定性 PASS（连跑 3 + 单 worker 1）。

本条目此前的"VM 修复落地即转绿"预期作废：pump/quorum 路径未发现需要
的状态机修复；早前记录的 pop-drop/重到达加固保留。stress 轮 double-run
竞态另立工单（2026-10-24），与本守卫无关。

## 2026-10-24 修正：idle-pump 复现器的"僵尸"是测试自身死锁（watchdog 正确）

trace 收尾解码：主线程最后停在 `w.wait()` 的嵌套驱动泵里（native 栈
HandleCoroMethod → RunCoroUntilDone → RunEventLoop），而 worker 仍
parked 在 bus send 上等主协程消费——**先 join 后消费的算术死锁**
（720 生产 vs 300 轮 recv），SPEC 13.3 all-parked 面，看门狗按设计
抓捕，非 VM bug。修正测试为"耗尽再 join"（双 case select 收 done
通道）后 6/6 绿（threshold=1）。"RUNNING + 空栈 + queued=1" 对根
协程是正常形态（帧在 executor frameStack 上，queued 为根协程标志）。

[SWEEPKEEP] 洪流在纯 ALang 复现器中同样出现（无任何原生模块）→
不是 pty/atui 持有泄漏，而是 channel waiter 值 / 短命容器到达
verdict 时 rc=1 未标记的 leak-safe 保活——正确但每轮全堆扫描成本高、
日志噪音大，作为独立 perf/噪音治理项（与崩溃无关）。

**当前守卫状态**：test_eventloop_mn_idle_gc.al 绿（threshold=1），
覆盖主线程 idle-pump + timer + channel 风暴 + map/filter + logging
+ safepoint 交互；屏障碍等待 250ms 自愈已入库。tide 字段面
（SWEEPKEEP 洪流 + quorum straggler）待 atui/pty 持有治理与
verdict 噪音治理后复测。

## 2026-10-24 终批：过额释放主嫌定位（AL_OVERUNREF_TRACE）

AL_OVERUNREF_TRACE（首次过额释放打原生栈）在真实 tide 60 轮 soak 中
捕获 1906 次过额释放，直方图：**386/400 = SlotMoveAssignSlow ←
RunCoroSlice+0xcc24 的内联 move-assign**（其余零星：InstStoreAttrImm、
InstLoadLocalCallMethodImm、MirrorMainModuleVar）。即某条内联指令的
`x = std::move(y)` 把引用计到无持有者的槽位上：destroys 别槽的借用
指针 → premature free 家族的最终机制。

下一步（仪器就绪）：定位 RunCoroSlice+0xcc24 对应的指令体
（AL_OP_TRACE 在 dispatch 处记录 (inst, pc) 后对照），或对
InstLoadLocalCallMethodImm/fused 家族的 move-assign 逐个审计；
修复后 refbalance 守卫转绿 + tide soak 300 轮零 ASan 即终验。
同批事实：[SWEEPKEEP] 洪流已随 wake/park 修复归零；atui 四模块
持有审计全部干净（build-and-return + POD）；纯 ALang 共享状态
churn 收支平衡（iso1 probe）——丢失引用只发生在协程×channel/
move-assign 交互路径。

## 2026-10-24 修复批次：deferred data-child batch 丢失 = 不可达钉死池（两红闭合）

**根因定案（slot 级 ref 取证链）**：refbalance 守卫的 delta=366/channel 经
AL_REFNODE_TRACE + backtrace 逐站点对账，锁定 `DeferDataChildRelease` 的
thread_local 批（128 阈值）：低于阈值的残留在线程退出时静默丢弃 → 被 detach 的
容器结构体保留 rc=1 出生钉、不可达、island 裁定"无 GC 持有者 = C++ 持有"永久保留
→ 元素 pin 永久泄漏。`keep = [ch]` 纯字面量构造每迭代净 +2（与 select 无关——
select 复用列表形态收支平衡，字面量逐迭代构建形态泄漏，fncall 传参形态平衡）。

**修复**：drain 前折入本线程批 + worker 退出冲刷 + TLS 析构兜底；FreeObject 复位
地址键 ledger（interned 拆卸 unref 不再污染复用地址租户）；报告行先于 annotation
打印（原 buf 复用吞掉行）、interned 豁免、delta≤3 结构残留降级 NOTE 行；
`PrepareRefcountLedgerReport`（停 workers + drain 循环到账平）后报告。

**验证**：refbalance 三轮全绿（此前 366/channel + 6 热点行 + over-unref 行）；
聚焦门禁 coroutine,gc,eventloop 四轮 205/205、205/205、167/167、38/38 全绿；
tide soak 300 轮 ×6 连续零 SLABDEAD/SLABDBL/NATIVEHELD（关闭前的 Shutdown 窗口
SLABDEAD 一例未再复现，dump 存档于 alang_crash/20261024T113319）。

**取证更正**：ledger skew 型"过额释放"（1906/11174 事件族）实为出生钉未记账的
偏差——新增诚实信号 `RecordRealOverUnref`（rc≤0 守卫处触发）：tide 全程 soak
**真实过额释放 = 0**。ex_payload 两腿同涨（ASan 隔离层持有）改判腿差断言后三轮
全绿。cancel 合同：DONE 前落地的 cancel 此前返回 true 却照常交付 result——
改为 DONE 转换时丢弃 result 记 CancelledError fault（诚实交付），两个 cancel
合同测试改为钉双分支，stress ×8 平稳。

**剩余观察项**：shutdown 窗口 SLABDEAD（1/N，dump 在案：MnShutdownWorkers 内
slice 的 move-assign 触碰已 freed 的 dict 旧值——真实 rc=0 到 free 后仍被引用，
非过额释放；待下一批以 REFNODE slot= 戳定位别名面）。

## 2026-10-26 取证默认值落地 + canary 层首次抓到引用站点现行（四份 tide 现场）

**取证基建（1f6fa64）**：被动捕获层默认值跟随构建型——`AL_DEAD_REF`（金丝雀
死对象探针）、`AL_FRAME_REC`、`AL_OVERUNREF_TRACE`、`AL_SWEEPLIVE_SCAN` 在
ASan/Debug 构建默认开、release 关（env 显式覆盖）；`AL_SLAB_TRAP` 仅 ASan 默认
开（mprotect 淬火税 3.5x，Debug 由金丝雀层覆盖）；热路径探针改桶区间判定 + 直读
（slab 页永不 unmap），free-site 环去互斥锁，过放打印全局封顶 64。SPEC §24 已全量
对账（35459bc2）。Debug 取证税实测：closure churn stress 轮 84s→124s（修掉
vm_read_overwrite 逐操作系统调用后的净差），`[OVERUNREF]` 洪水（5.1M 行）由封顶
消除。

**四份 tide 新现场（canary 层现行捕获，无需任何环境变量）**：
- `al_crash_20261026T023654Z/024930Z/024941Z`（ref 侧）：kill 链
  `BustDeadRef ← GcRefDeadProbe ← GcRef ← Slot::MakeObject ←
  VM::InstCallMethodImm`（receiver 停靠时对象已亡）；claim 帧
  `TerminalBackend::_readRawBytes` / `AnsiLexer::_ParseParams`（atui）。37433 的
  受害者全历史：`ref(frame code=276 pc=24) → 三连 native unref →
  unref(frame code=276 pc=26, rc=1) → free(path=rc code=276 pc=26) →
  MakeObject(receiver) BUST`——**free 与 bust 同帧相邻指令**，pc=24 的一次 ref 与
  pc=26 的两次 destroy 之间即别名窗口。
- `al_crash_20261026T023615Z`（unref 侧）：kill 链
  `BustDeadUnref ← GcUnrefImpl ← SlotDestroySlow ← SlotStack::DestroyRange ←
  SlotStack::Clear ← VM::InstLoadLocalCallMethodImm(+10416 内联)`——融合指令的
  eval 栈清理销毁已死槽位；free 记录 `path=rc frame=native`（无帧 native burst，
  ring 尾为 `RegisterNewborn/TempRootGuard` 批量 pin 释放）。
- 机制面收敛：受害者为 per-iteration "list"（InputLoop 的 evs /
  _ParseParams 的 params），free 驱动与 bust 站点同帧相邻——**无引用别名在某处
  把 freed 世代装回帧槽位/eval 栈**（返回值交付、参数装配、FrameSlots 搬移三选一
  的台账悬案），`MakeObject` 停靠时踩空。今晨两份 dump（01:11Z CALLDEAD append /
  01:17Z SLABDEAD + pop-linkage 污染）同族——后者证明彼时 stale GcRef 曾绕过
  探针污染 freelist，金丝雀层默认开启后该缺口闭合（四份现场均在 ref/unref 站点
  当场归因）。

**树内形状镜像守卫**：`tests/gc/test_gc_list_method_receiver_park_churn.al`
（+ .env，threshold=64）——_ParseParams 语句级镜像（分支 append、insert(0,-1)、
return）× for-in × 循环体 send/timeout 双 park × 并发 churner × 每轮重赋值；
默认/单 worker/GC_THRESHOLD=1/stress 四条件全绿（纯 ALang 形状不复现，与台账
历史一致——缺口需 atui native 模块边界的 churn 形态）。

**ASan 下发版验证**：`build.sh -A` 全取证默认开（trap/poison/canary/frame-rec）
+ check_api 绿；tide e2e_mouse 11/11 通过（trap 层 page-not-accounted 诊断噪声
为良性 skip-notices）。注意：SIGKILL 中断的运行会截断 .alc 缓存，后续启动即
exit 137——清模块目录 .alc（tide/atui/freeaccess 均有 .al 源）恢复。

**Debug 构建预存在红（非本族）**：`tests/gc/test_gc_cycle_round_reclaim.al`
在 Debug 构建三轮一致失败（live set 391695 未回落到 O(1) 断言），stash 至
HEAD eab24605 同样失败——grace 池驻留面在 Debug 时序下的判定问题，release 门禁
绿；待以 mem_suite 方法复验后单独立单。

**下一步**：tide 真机交互（ASan 版）复现至下一 bust——trap+canary 全默认在场，
bust 即带杀手完整原生栈与 slot= 戳，直接定位无引用别名的确切安装站点；同步审计
`InstCallMethodImm` receiver 停靠与 `InstLoadLocalCallMethodImm` 融合清除的
槽位生命周期。

## 2026-10-26 根因定案与修复：atui 定时器堆跨协程数据竞争 + 语言层"命中变异常"

**字节码映射工具落地（7251a29）**：`AL_DUMP_CODE` 改到 Run 结束时转储（覆盖全部
3072 个 code），victim free 历史回放带 `fn=<函数名>`（VM::CurrentForDump 解析
code 索引）。由此把反复出现的 free 指纹（`ref@pc=24 → destroy×2@pc=26`）钉死到
**`App::After`（code[276]）与 `App::_NextDeadline`（code[279]）**——定时器堆形状。

**根因（atui 侧，8c47570 已修）**：`App._timers` 被**多协程无同步访问**——
`InputLoop`（worker）经 `_ScheduleFlush → _ArmFlushTimer → After →
this._timers.append` 与 `RunOnce`（main）经 `_FireDueTimers → _timers = keep`
（move-assign 销毁旧列表）竞争。worker 的 receiver 拷贝别名到刚被销毁的列表世代
= 全部 SLABDEAD/CALLDEAD/0x18 现场的来源。修复：`_timerMx = mutex()` 串行化全部
堆访问，回调锁外运行（可重入注册/取消）。

**语言层加固（7251a29）**：死对象命中默认转为**可捕获 RuntimeError**（ref 侧在
拷贝/停靠站点抛出；CALLDEAD/CALLWILD 接收者门同样抛出）——应用层数据竞争以语言级
异常呈现，进程不崩；unref 侧（析构上下文不可抛）扣减扣留 + 幻影单元泄漏（有界），
freelist 免腐蚀。`AL_DEAD_REF_ACTION=abort` 恢复旧行为；全量转储每进程一次。
**教训**：`AL_OVERUNREF_TRACE` 打印回退 env-only——stderr 在 pty 宿主应用中即终端
画面，默认打印污染渲染帧（e2e_boot 28 FAIL → 回退后 59/59）。

**验证**：e2e_mouse 11/11 ×3、e2e_boot 59/59（atui 修复 + ASan 全取证在场）；
gc 聚焦 39/40（唯一红 = 预存在的 debug 构建 cycle_round_reclaim）；环境变量对账
零缺口。**遗留**：`test_gc_cycle_round_reclaim`（Debug 构建预存在，stash 已证与
本族无关）；纯 ALang 形状守卫
`test_gc_list_method_receiver_park_churn.al` 持续在场（d44291f3）。

## 2026-10-26 终局：unlink 0x18 族 = sweep 期旁路注册漏洞（bbc8c85 已修）

**第三族根因（VM 侧，确定性逻辑缺口）**：`RegisterObject` 在 sweep 进行中走
parked 旁路（pendingRegistrations_），**对象 prev/next 未链接**（slab 旧内存，
新页为 0 → prev=null）。该对象若在同一轮内销毁，destroy 经 round-active claim
延迟进 EndSweep 的 drain——而 drain（gc.cc:876）**先于** pending splice（895）
执行：FreeObject 的全对象链摘除 `obj->prev->next = obj->next` 在 null prev 上
运行，写地址恰为 **0x18**。触发面 = native 调用 straggler（readRaw quiescent）
在 sweep 窗口醒来分配+销毁临时对象——tide/FA 每会话必命中。反汇编证据：故障
指令 `str x8, [x9+0x18]`（x9=NULL），claim 帧 TimerLoop/InputLoop pc=30。

**修复（bbc8c85）**：sweepGrace bit6 = kPendingRegFlag——RegisterObject parked
分支置位；FreeObject 见位跳过 unlink（未入链无可摘除）；EndSweep splice 跳过
已死亡条目（flag 已清）、splice 成功后清位。另：崩溃转储新增已加载模块映射段
（module[i]: slide + name）——dlopen 模块内的 backtrace 帧自此可归因（ut_app
SIGABRT 与 atui native abort 两起现场曾因该缺口无法定位）。

**验证闭环**：gc 聚焦套件 **40/40 ×3 全绿——预存在的 `cycle_round_reclaim`
Debug 红转绿**（它正是本漏洞的 live-count 面：sweep 期对象计数/链表状态错乱
导致 live set 不回落）；e2e_mouse 11/11 ×2。**更正**：此前台账的"6.9h/7.7h
长会话"归因有误——`created` 行的 steady 是**系统单调钟**（开机起算），非进程
年龄；`alang-tmp` 套件期的 3KB SIGABRT 小转储为故障注入/自检子进程的**按设计
崩溃**（非应用崩溃）。

## 2026-10-26 晚间：第四族 = 活协程永久持锁（异常退过临界区）+ 19:55 SIGABRT 身份更正

**第四族根因（VM 侧，e56532f7 已修）**：SLABDEAD 可捕获 RuntimeError（7251a29）
从 worker 的临界区内抛出（8810 现场：kill 帧 `SlotCopySlow ← RunCoroSlice`，
dump 时当前帧 `App::_TimerLock`，atui/app/app.al 的 `_timerMx` 定时器堆锁）。
异常退过持锁帧后**协程被上游 catch 存活**——死主回收（`MutexDetachParked`/
`owner->state==CORO_DONE` 惰性回收）只覆盖协程死亡，活主永不释放 → 此后全部
定时器操作 tryLock 失败（worker 自旋 10000 后抛 AtuiError；main 的
`_FireDueTimers` 静默 skip）→ 应用冻结。**修复**：PopFrame 释放
`ownedFrameDepth` 高于当前深度的 owned 条目（获取帧已弹出 = 永远到不了
unlock）——FIFO 转移给排队者或直接释放；同覆盖普通 return 忘 unlock 形态。
守卫测试 `test_co_mutex_unwind_release.al`（3 形态 ×3 轮全绿）。

**19:55 SIGABRT（14926）身份更正**：非 watchdog abort 落在受害者线程——
[ABORT] 帧（EndSweep+0x568 atomic load ← runCollection ← MnWorkerLoop）就是
崩溃线程，真身为 **ASan use-after-poison：EndSweep 排水触碰已释放槽位**。
stash 验证与当日改动无关 → 预存在缺陷，独立成案
**tofix_issue_207**（确定性子进程复现：wait-point child + 3 轮内约 1/3 命中）。

**19:59 挂死（8810）完整链**：`_timers` list 双线程并发 ref/unref（88 字节
list，rc 2↔4 弹跳，字节码帧 code=347/348/349 与 native SetListData/
SlotDestroySlow 并发）→ rc 归零释放 → 下一次 ref 踩尸 → SLABDEAD 抛出 →
异常退过 `_timerMx` 临界区 → 活协程永久持锁 → 定时器操作全数失败/自旋 →
GC barrier straggler（quorum 9/10，worker 4 信号不触达）→ watchdog。atui 侧
`_timers` 双线程无锁并发为何发生（`_timerMx` 在场）仍未定位——issue_207 之外
的悬置项；看门狗新增 suspend 兜底栈捕获 + per-exec nativeWaitDepth_ 诊断
（同提交 8f8c0d14），下次现场可直接读到 straggler 的确切位置。

**验证**：`--only coroutine,gc --double` 207/208（唯一红 = issue_207 预存在
flake，stash 已证与当日改动无关）；新守卫测试 3 轮全绿。

## 2026-10-27：第五族 = native waitPoint 泄漏 → barrier 计数溢出（15cb9637 已修）

今晨 tide 现场（97817）形态反转：`safepointCount_=10 waitPointCount_=8
totalWorkers_=10`（sp+wp=18 > 10，quorum 永不成立）→ "VM thread heartbeat
stall"。根因：`ExecutorNativeWaitEnd` 的 `collecting_` 早退**不释放** Begin 已
登记的 waitPointCount_——背靠背轮次下每次碰撞泄漏 +1；先超配（提前开收，未泊车
mutator 改堆 = SLABTRAP 账目洪泛），累积后谓词永久失效。修复 = End 以
`nativeWaitDepth_`（恰在 Begin 登记 wp 的同分支递增）为释放门，与任何在飞轮次
无关；轮内跳过 barrier 重入。风暴看护
`test_co_safepoint_wait_point_storm.al`（短括号×3000 + 轮次压力）双向验证：
回退修复即 124 挂死，修复在场则干净通过。SLABTRAP 洪泛随修复消失（16+/轮 → 0）。
