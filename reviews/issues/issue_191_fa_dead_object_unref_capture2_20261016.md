# 191 — [vm/gc] FA 会话死对象 unref / 双重销毁：原生返回列表引用收支失衡（三张脸：SLABDEAD / SLABDBL / NATIVEHELD）

## Category
VM / GC / 内存安全（模块 API 引用所有权 × 下游 FA 长会话）

## Risk
高 — ASan 取证构建下交互数秒至 60 分钟即触发：轻则受控 abort（检测器拦截），重则静默
use-after-free / freelist 野链。下游 FreeAccess 已压到"进入操作数秒即崩"。

## Date
2026-10-16（首次捕获）/ 2026-10-17（二次、三次捕获定案）

## Status
resolved（2026-10-27 蓝军终验通过：mem_suite 29/29 双平台门禁 key_member FAIL→PASS；tofix 档案 2026-10-28 已 rename _resolved——本状态行与台账行状态头 2026-11-11 蓝军审计对齐补录）——别名契约审计已完成并按结论落地：
`6b6d2638` rc 销毁路径统一 GcUnref 全部 GC 子节点（callable 槽的定义模块弱边跳过，
moduleCache_ 根基不受偷取）；`f2987f88` CreateIterator 对全部容器种类 pin、每个
iterator teardown 释放（所有权契约反转，非 owning back-ref 时代结束）；调度器队列
插入统一 queuePinned gate。聚焦 coroutine,gc,module 三轮全绿（220/220 级）。
终验 = 下游 FA 复跑零 bust，待下游会话执行；残余 inline-cache 失效窗口的
修复方向见 tofix_issue_191.md 尾节（mx3）。

## Observed behavior (measured)

三份下游取证（error.log 2026-10-16、error1/error2.log 2026-10-17，要点内嵌如下，原始文件不入树）：

1. **SLABDEAD**（error.log，60 分钟会话）：`unref on freed object obj=0x7728644d6b10
   loadedCount=0x620c6812`。受害节点（cls=list，bucket 4/208B）free 后 +0 qword
   `0x7728620c6810 → 0x7728620c6812`——freelist next 低位 dword 被原子 +2：**free 之后
   仍有 2 次 GcRef 打进已死节点**，随后 1 次 GcUnref 触发 bust；同毫秒 pop-linkage bust
   （next 已成野链）。FRAMEREC 解码：busting unref 落在 stdin 泵（code 234）
   `ForInAdvance`（inst 0x2b）——对已死列表世代的循环源 Slot 每迭代一次 GcRef+GcUnref。
2. **NATIVEHELD**（error1.log）：`GcTraceNativeHeldRefs → MarkPush` use-after-poison——
   原生持有注册表中出现已释放对象条目：**模块 API 句柄未 ReleaseObject 而对象已被
   rc 提前销毁**。
3. **SLABDBL**（error2.log，~10 秒会话）：`double free ptr=0x77d71331b010 bucket=4`——
   同一节点**背靠背两次 rc 销毁**（frees 环相邻、无中间 slab 操作）；写入者转储
   `vm frame: coro=3 fn=TerminalBackend::_readRawBytes (code 458)`（atui stdin 泵）。
   同窗 `[NATIVEHELD]` dangle ×3。

三张脸同一根因：**对象在多个持有者在场时 refcount 提前归零**（生命周期少一次 GcRef /
多一次 GcUnref）——第一任"最后持有者"销毁后，其余持有者的拷贝/unref 全部落到 freed
节点上（+2 指纹、SLABDBL、悬空句柄皆为其投影）。

## Impact

下游 pty/TUI 应用在原生模块交互（读字节 → 事件列表 → for-in 派发）路径上随机崩溃；
无检测器构建为静默堆损坏。

## Root-cause direction

引用收支失衡收敛在两条链上（详见 tofix_issue_191.md 逐项核对面）：

1. 模块 API 交接 pin 配对：`ConvertVmSlotToLangSlot`（+1，注册）→
   `ConsumeLangSlotGCRef`（结果 pin -1，含 isNewObject 身份豁免）→
   `CleanupLangSlotArgs`（参数 pin -1）→ `ApiReleaseObject`（仅命中
   gRetainedCallResults 才 unref 的历史遗留条件）——同一份引用被双重释放或漏释放。
2. 容器插入引用核算：listData/dictData 各插入点（append/concat/SetData/构建指令）对
   Slot 拷贝的 GcRef 配平——容器与源 Slot 双持有者却只记一份引用即产生 SLABDBL 形态。

## Reproduction / monitoring

```
# 下游复现（现已压到数秒级）
AL_SLAB_TRAP=1 AL_FRAME_REC=1 AL_SWEEPLIVE_ECHO=8 ../alang/output/bin/al main.al 2>errorN.log
# 判读：[SLABDBL]/[SLABDEAD]/[NATIVEHELD] 任一出现即命中本单；零出现 + q 正常退出 = 终验通过
```

守卫（已落盘）：`tests/coroutine/test_co_park_swap_invariant.al`、
`tests/coroutine/test_co_mn_chaos.al`（stress+GC1，已转绿）；终验另跑聚焦

## 2026-10-19 第四/五击：第七批次后的 rc 路径过度释放（受害者定位到 App._timers）

第七批次（宽限收集 + 孤儿 pin + 岛屿裁定）落树并经 FA soak 4/4、2/2 零 bust 后，
同日两次新捕获（01:14 error.log / 01:48 error1.log，40/72 分钟会话）重现 SLABDEAD：

- **受害者**：`App._timers`（atui 定时器堆 list，bucket 4）。两次 FRAMEREC 尾 64 指令
  **逐指令一致**：`InputLoop → _ScheduleFlush → _ArmFlushTimer → After →
  _PublishTimerDeadline → _NextDeadline`，末条 `ForInAdvance(0x2b)`。
- **指纹**：致命 unref 来自**无帧原生上下文**（`path=rc frame=native code=0`，同一毫秒
  worker 正带完整帧执行 `After` —— 释放者另一线程）；该原生块 4 ref / 5 unref（净 -1），
  free 后 `LoadAttr(+1)`/`ForInAdvance(ref,unref)` 落死节点 bust。loadedCount=1/2 两次
  均与"free 后陈旧 ref 计数"自洽。
- **跷跷板**：arm 时原生块 +1（5R/4U，第二次捕获恰在 builtin timer id=12105
  deadline 前 5ms）；致命块 -1 发生在 ~800ms 迟到的批量 teardown（定时器堆积
  12076-12097 一齐到期）。指向 builtin 定时器/coro 交接层的引用收支。
- **机制定案，站点未名**：REFREC 原生条目全部匿名（code=0），事件循环 teardown /
  coro park-resume / channel pin / 模块 API cleanup 无法区分 —— 取证盲区。
- **新取证（本次落树）**：REFREC 增加原生站点标签（`NativeRefSite`：iterator、sweep、
  module-api pin/release、channel、coro 生命周期、event-loop、ReleaseAll），frameless
  条目此后打印 `native site=N` —— 下一次捕获直接指认过度释放站点。
- **次要观察**：`[SWEEPKEEP]` 保留路径首次实战触发（island rooted outside mark roots，
  裁定正常）；16 个 `AppEvent rc=2` 于 4429699 被 sweep 以闭合岛裁定收掉（live evCh
  channel 缓冲下的事件，裁定正确性存疑，挂观察）。
- **自动化复现**：FA e2e smoke（pty 脚本驱动，330s/轮）已用于循环复现
  （`AL_REF_REC=1 AL_SLAB_TRAP=1 AL_FRAME_REC=1 AL_SWEEPLIVE_ECHO=8 AL_MEM_DEBUG=1`），
  不再依赖手工交互会话。

## 2026-10-19 自动化复现与杀手形态定案（REFREC caller 链）

e2e smoke 循环（AL_VM_WATCHDOG=off）约 7-30 分钟/次稳定命中 SLABDEAD。REFREC 扩展
三级调用者地址（RA0/RA1/RA2）+ 每节点 last-op 表后，决定性形态：

- **杀手是 Slot 引用机器本身**：`ref` 全部出自 out-of-line `GcRef`（Slot 拷贝路径），
  `unref` 全部出自 out-of-line `Slot::SlotDestroySlow`（Slot 析构路径）——即原生某处
  在批量拷贝/析构 Slot。
- **死亡批次形状**（受害节点 ref 环）：`ref,ref,unref,unref | ref,ref,unref,unref |
  ref,ref,unref,unref,unref` —— 前两轮平账、第三轮 **2 构造 3 析构（净 -1）**：一个
  Slot 拷贝被双重析构（struct-copy 双析构族，`d8b268b7` 修过一批，仍有漏网）。
- **节点终账**（node-op summary）：refOps=228 / unrefOps=321；lastRef = hash-map
  emplace（Slot 存入 attrs 类容器），lastUnref = **析构级联内的 SlotDestroySlow**
  （RA(1) 仍落在 helper 内 = rc 级联递归，RA(2) 下一批捕获定位真实销毁者）。
- 崩溃线程均在 stdin 泵/事件批量派发（`AnsiLexer::Feed` / `_readRawBytes`，coro=3/8），
  ev 环满屏 timer pop/del 批次 —— 与"事件批组装/拆包的 Slot 批量拷贝"高度耦合。
coroutine,gc,module 三类别。
