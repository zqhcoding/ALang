# 191 — [vm/gc] FA 会话死对象 unref / 双重销毁：原生返回列表引用收支失衡（三张脸：SLABDEAD / SLABDBL / NATIVEHELD）

## Category
VM / GC / 内存安全（模块 API 引用所有权 × 下游 FA 长会话）

## Risk
高 — ASan 取证构建下交互数秒至 60 分钟即触发：轻则受控 abort（检测器拦截），重则静默
use-after-free / freelist 野链。下游 FreeAccess 已压到"进入操作数秒即崩"。

## Date
2026-10-16（首次捕获）/ 2026-10-17（二次、三次捕获定案）

## Status
open（根因已定位：`UnrefChildSlots` 仅释放 string/bytes 子节点，object 子节点引用泄漏 → sweep 在持有者脚下强杀 rc≥1 的不可达子节点。防护面修复批次已落树（见 tofix_issue_191.md）；统一释放修复两落两撤（`0c4d2d61`）——迭代器容器与 generator 的非 owning Slot 别名契约审计通过后方可重落，generator 两测为 RED 判据；终验 = 下游复跑零 bust）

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
coroutine,gc,module 三类别。
