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
