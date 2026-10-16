# 191 — [vm/gc] FA dead-object unref 二次捕获：受害节点 free 后仍被 2 次 GcRef + 1 次 GcUnref，同毫秒 pop-linkage 连带破损

## Category
VM / GC / 内存安全（下游 FA 会话取证捕获）

## Risk
高 — ASan 取证构建下长会话（60.3 分钟）交互中受控 abort（rc=139）。检测器拦截前
的表现是静默 use-after-free：GcRef 直接 fetch_add 进已 free 节点的 freelist 链接
qword 低位、GcUnref fetch_sub 同一 qword，freelist 被改写成野链后由 pop 分发。

## Date
2026-10-16

## Status
tofix（三笔修复已落树待下游验收：`b1d2051f` 根壳完成语义、`7fb386b3` 原生持有注册表、
`15673ed9` 死对象转储全量 free 历史回放）

## Observed behavior (measured)

下游 FreeAccess 会话（stdin 泵协程 + ~10 路 5ms 重复定时器 + pty 输入），crash 记录
created=2026-10-16T13:48:51Z（steady 3618733ms ≈ 会话开始后 60.3 分钟）：

```
[SLABDEAD] unref on freed object: obj=0x7728644d6b10 loadedCount=0x00000000620c6812
[CRASH]  0000: 0x00007728620c6812     <- freelist 链接 qword（低位 0x...812 非 8 对齐）
[CRASH]  0008: 0x5afec0debaadf00d     <- free 态 canary 完好
[CRASH]  0030: "list"                 <- 受害对象 className（Object，reqSize 208，bucket 4）
[CRASH]  bust=pop-linkage bucket=4 node=0x00007728620c6812 t=3618733ms
[CRASH] vm frame: coro=3 hf=0x77286b5ac610 state=1 fn=AnsiLexer::Feed (pc=50, stale-by-design)
```

决定性推理链：

1. `loadedCount` = 节点 +0 的 int32 refcount 读数 0x620c6812，而转储 +0 全 qword 为
   `0x00007728620c6812` —— 高 32 位 `0x00007728` 是堆地址前缀：free 时写入的
   freelist next 本是一个 8 对齐真节点指针 `0x7728620c6810`，其**低位 dword 被原子
   +2**。GcRef 只做 `fetch_add(1)`（int32、+0 偏移），即 **free 之后有 2 次 GcRef
   落在了已释放节点上**（stale Slot 拷贝）。
2. pop-linkage bust（同毫秒）命中的 node 恰是该被改写的"next"：某次 cache-pop 走进
   该链时 `CacheLinkSane` 因低位 `0x2`（非 8 对齐）失败，与 SLABDEAD 同窗双爆，本转储
   抢得 CrashDumpBegin 头部。
3. recent-frees 环（最近 16 次释放，全部 path=rc）内：受害节点出现 **3 次**、
   0x285ba10 出现 5 次、0x1ab0010 出现 2 次，全部 t=3618733ms —— 与最终 unref 同一
   毫秒内同一小图（list+dict 簇）被反复走 rc 销毁。结合 (1)，指向"同一批 Slot 的
   拷贝/销毁在对象死后仍在跑"的重复 teardown / 陈旧持有形态。
4. 转储无 [FRAMEREC] 段 → 会话未开 `AL_FRAME_REC`，精确定址指令缺证（已由
   `15673ed9` 补齐：死对象转储现在回放受害节点全量 64 槽 free 历史 + 建议配方带
   FRAMEREC）。
5. GC 面无异常：受害节点不在 sweep-live 环（其 16 槽记录于 72ms 前，均非受害节点），
   可见窗口内的释放全部 path=rc；sweep 杀伤（class 1）若有也已在环窗外。

## Root-cause direction（与本次落树的修复对应）

- **重复 teardown / never-DONE 协程**（根壳顶置重派发循环，见 issue 189 定案）：
  函数帧返回恰逢 deadline/budget 断点时，协程带着耗尽根壳（instsCount=0）重新
  park，观察者反复重派发，每轮切片的 var 同步/栈交换对同一批 Slot 反复 GcRef，
  模块全局 pin 每轮泄漏 —— 与 (1)(3) 的形态吻合。修复 `b1d2051f`：根壳顶置即在
  slice 末尾按 DONE 完成并捕获返回值。
- **原生持有对 sweep 不可见**（class 1 遗留）：模块 API 侧 ConvertVmSlotToLangSlot /
  ApiMake* 的裸 GcRef 无任何根注册，注释承诺的 native-retained flag 已随共享
  retainer 注册表重构被撤销；仅调用结果有可见性。修复 `7fb386b3`：共享计数注册表
  + GcMarkRoots 快照 + 释放/teardown 摘除。
- 取证面 `15673ed9`：死对象转储回放受害节点全量 free 历史（path + 时间戳），
  下次捕获可自分类 class 1 / class 2。

## Reproduction / monitoring

```
# 下游复跑（ASan 取证构建默认开检测层；建议显式带 FRAMEREC 与回显上限）
AL_FRAME_REC=1 AL_SWEEPLIVE_ECHO=8 AL_MODULE_PATH=<atui-native-lib> $AL_BIN main.al
# 判读：[CRASH] victim free history 列出该节点全部 free（path=rc/sweep + t）；
#       [FRAMEREC] 现在会给出 busting unref 的精确定址。
```

## Notes

- 本单承接同日 `issue_189_fa_dead_object_unref_list_20261016.md`（编号与 park-swap
  189 撞号的历史档），以其分类判据为基础落定二次捕获的分析。
- 关联守护：`tests/coroutine/test_co_park_swap_invariant.al`、
  `test_co_mn_chaos.al`（stress+GC1 下已转绿）。
