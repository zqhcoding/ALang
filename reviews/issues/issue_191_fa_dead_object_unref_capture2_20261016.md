# 191: [vm/gc] FA 会话死对象 unref / 双重销毁：原生返回列表的引用收支失衡（三种崩溃形态：SLABDEAD / SLABDBL / NATIVEHELD）

## Category
VM / GC / 内存安全（模块 API 的引用所有权，结合下游 FA 长会话场景）

## Risk
高 — 在 ASan（AddressSanitizer）插桩的排查构建下，交互数秒至 60 分钟即触发：轻则受控 abort（检测器拦截），重则静默的 use-after-free（释放后使用）或 freelist 悬空链。下游 FreeAccess 已压到"进入操作数秒即崩"。

## Date
2026-10-16（首次捕获）/ 2026-10-17（二次、三次捕获定论）

## Status
resolved（2026-10-27 审计方终验通过：mem_suite 29/29 双平台验证 key_member 由 FAIL 转 PASS；tofix 档案 2026-10-28 已 rename 为 _resolved；本状态行与台账的状态头于 2026-11-11 由审计方审计对齐补录）。别名契约审计已完成并按结论实施：
`6b6d2638` 将 rc 销毁路径统一改为 GcUnref 全部 GC 子节点（callable 槽的定义模块弱边跳过，
moduleCache_ 根基不受偷取）；`f2987f88` 让 CreateIterator 对全部容器种类做 pin（GC 暂存固定，
防止回收），并在每个 iterator teardown（析构清理）时释放。所有权契约反转，非 owning back-ref
时代结束。调度器队列插入统一走 queuePinned gate（准入门检查）。
聚焦 coroutine,gc,module 三轮全部通过（220/220 级）。
终验 = 下游 FA 复跑零 bust（检测命中），待下游会话执行；残余 inline-cache（内联缓存）失效窗口的
修复方向见 tofix_issue_191.md 尾节（mx3）。

## Observed behavior (measured)

三份下游现场排查记录（error.log 2026-10-16、error1/error2.log 2026-10-17，要点内嵌如下，原始文件不入树）：

1. SLABDEAD（error.log，60 分钟会话）：`unref on freed object obj=0x7728644d6b10
   loadedCount=0x620c6812`。受害节点（cls=list，bucket 4/208B）在 free 之后 +0 位置的
   qword 由 `0x7728620c6810 → 0x7728620c6812`，即 freelist next 指针低位 dword 被原子 +2：
   free 之后仍有 2 次 GcRef 打进已死节点，随后 1 次 GcUnref 触发 bust；同一毫秒
   pop-linkage bust（next 指针已损坏）。FRAMEREC 解码显示 busting unref 落在 stdin 泵
   （code 234）的 `ForInAdvance`（inst 0x2b）：对已死列表世代的循环源 Slot 每迭代一次
   GcRef+GcUnref。
2. NATIVEHELD（error1.log）：`GcTraceNativeHeldRefs → MarkPush` 处报 use-after-poison
   （访问被检测器涂黑的已释放内存）：原生持有注册表中出现已释放对象条目，即模块 API
   句柄未 ReleaseObject，而对象已被 rc 提前销毁。
3. SLABDBL（error2.log，~10 秒会话）：`double free ptr=0x77d71331b010 bucket=4`，
   同一节点背靠背两次 rc 销毁（frees 环相邻、无中间 slab 操作）；写入者转储为
   `vm frame: coro=3 fn=TerminalBackend::_readRawBytes (code 458)`（atui stdin 泵）。
   同一窗口内 `[NATIVEHELD]` dangle（悬空引用）×3。

三种崩溃形态是同一根因：对象在多个持有者在场时 refcount 提前归零（生命周期内少了一次
GcRef 或多了一次 GcUnref）。第一任"最后持有者"销毁对象后，其余持有者的拷贝和 unref
全部落到已释放节点上。+2 指纹、SLABDBL、悬空句柄都是该根因的不同表现。

## Impact

下游 pty/TUI 应用在原生模块交互路径（读字节 → 事件列表 → for-in 派发）上随机崩溃。
无检测器构建下表现为静默的堆损坏。

## Root-cause direction

引用收支失衡集中在两条链上（详见 tofix_issue_191.md 的逐项核对记录）：

1. 模块 API 交接的 pin 配对：`ConvertVmSlotToLangSlot`（+1，注册）→
   `ConsumeLangSlotGCRef`（结果 pin -1，含 isNewObject 身份豁免）→
   `CleanupLangSlotArgs`（参数 pin -1）→ `ApiReleaseObject`（历史遗留条件：仅命中
   gRetainedCallResults 时才 unref）。同一份引用被双重释放或漏释放。
2. 容器插入的引用核算：listData/dictData 各插入点（append/concat/SetData/构建指令）的
   Slot 拷贝 GcRef 配平。容器与源 Slot 是双持有者却只记一份引用，即产生 SLABDBL 形态。

## Reproduction / monitoring

```
# 下游复现（现已压到数秒级）
AL_SLAB_TRAP=1 AL_FRAME_REC=1 AL_SWEEPLIVE_ECHO=8 ../alang/output/bin/al main.al 2>errorN.log
# 判读：[SLABDBL]/[SLABDEAD]/[NATIVEHELD] 任一出现即命中本单；零出现 + q 正常退出 = 终验通过
```

守卫（已入库）：`tests/coroutine/test_co_park_swap_invariant.al`、
`tests/coroutine/test_co_mn_chaos.al`（stress（加压循环）+GC1，现已通过）；终验另跑聚焦

## 2026-10-19 第四次与第五次捕获：第七批次后的 rc 路径过度释放（受害者定位到 App._timers）

第七批次（宽限收集 + 孤儿 pin + 岛屿裁定）合入仓库并经 FA soak（长时间浸泡复现）4/4、2/2
轮零 bust 后，同日出现两次新捕获（01:14 error.log / 01:48 error1.log，40/72 分钟会话），
重现 SLABDEAD：

- 受害者：`App._timers`（atui 定时器堆 list，bucket 4）。两次的 FRAMEREC 尾 64 条指令
  逐指令一致：`InputLoop → _ScheduleFlush → _ArmFlushTimer → After →
  _PublishTimerDeadline → _NextDeadline`，末条为 `ForInAdvance(0x2b)`。
- 指纹：致命 unref 来自无帧原生上下文（`path=rc frame=native code=0`，同一毫秒
  worker 正带完整帧执行 `After`，即释放者来自另一线程）。该原生块 4 ref / 5 unref（净 -1），
  free 之后 `LoadAttr(+1)`/`ForInAdvance(ref,unref)` 落在已死节点上触发 bust。loadedCount=1/2
  两次均与"free 后陈旧 ref 计数"的说法自洽。
- 收支摆动：arm 时原生块 +1（5R/4U，第二次捕获恰在 builtin timer id=12105
  deadline 前 5ms）；致命块 -1 发生在 ~800ms 迟到的批量 teardown（定时器堆积
  12076-12097 一齐到期）。指向 builtin 定时器/coro 交接层的引用收支。
- 机制已有结论，站点未定名：REFREC 原生条目全部匿名（code=0），事件循环 teardown、
  coro park-resume、channel pin、模块 API cleanup 相互无法区分，属于现场排查的盲区。
- 新的排查手段（本次合入仓库）：REFREC 增加原生站点标签（`NativeRefSite`：iterator、sweep、
  module-api pin/release、channel、coro 生命周期、event-loop、ReleaseAll），frameless
  （无帧）条目此后打印 `native site=N`，下一次捕获即可直接指认过度释放站点。
- 次要观察：`[SWEEPKEEP]` 保留路径首次在实际运行中触发（island rooted outside mark roots，
  裁定正常）；16 个 `AppEvent rc=2` 于 4429699 被 sweep 按闭合岛裁定回收（这些是 live evCh
  channel 缓冲下的事件，裁定正确性存疑，列入观察）。
- 自动化复现：FA e2e smoke（端到端冒烟测试，pty 脚本驱动，330s/轮）已用于循环复现
  （`AL_REF_REC=1 AL_SLAB_TRAP=1 AL_FRAME_REC=1 AL_SWEEPLIVE_ECHO=8 AL_MEM_DEBUG=1`），
  不再依赖手工交互会话。

## 2026-10-19 自动化复现与杀手形态定论（REFREC caller 链）

e2e smoke 循环（AL_VM_WATCHDOG=off）约 7-30 分钟/次稳定命中 SLABDEAD。REFREC 扩展
三级调用者地址（RA0/RA1/RA2）加每节点 last-op 表后，出现决定性形态：

- 杀手是 Slot 引用机器本身：`ref` 全部出自 out-of-line（非内联）的 `GcRef`（Slot 拷贝路径），
  `unref` 全部出自 out-of-line 的 `Slot::SlotDestroySlow`（Slot 析构路径），即原生某处
  在批量拷贝、析构 Slot。
- 死亡批次形状（受害节点 ref 环）：`ref,ref,unref,unref | ref,ref,unref,unref |
  ref,ref,unref,unref,unref`。前两轮 ref/unref 配平，第三轮 2 构造 3 析构（净 -1）：一个
  Slot 拷贝被双重析构。这属于 struct-copy（结构体拷贝）双析构一类缺陷，`d8b268b7`
  修过一批，仍有遗漏。
- 节点最终收支（node-op summary）：refOps=228 / unrefOps=321；lastRef = hash-map
  emplace（Slot 存入 attrs 类容器），lastUnref = 析构级联内的 SlotDestroySlow
  （RA(1) 仍落在 helper 内，即 rc 级联递归；RA(2) 待下一批捕获定位真实销毁者）。
- 崩溃线程均在 stdin 泵/事件批量派发（`AnsiLexer::Feed` / `_readRawBytes`，coro=3/8），
  ev 环形缓冲里全是 timer pop/del 批次，与"事件批组装、拆包时的 Slot 批量拷贝"高度耦合。
coroutine,gc,module 三类别。
