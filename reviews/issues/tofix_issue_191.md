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

## 待收口（根因配对面，下一批次）

1. `ConsumeLangSlotGCRef`（结果 pin，isNewObject 身份豁免）× `CleanupLangSlotArgs`
   （参数 pin）× `ApiReleaseObject`（仅命中 retainer 集才 unref 的历史遗留条件）——
   对 atui `_readRawBytes` 返回链逐点配平，消除双重释放/漏释放。
2. 容器插入点（listData/dictData 的 append/concat/SetData/构建指令）Slot 拷贝 GcRef
   配平审计——SLABDBL 形态的最后来源。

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
