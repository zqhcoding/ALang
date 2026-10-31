# tofix_issue_236 — burst 分配堆棘轮 × watchdog 误杀（red 方处置）

（单据 issue_236_burst_alloc_heap_ratchet_watchdog；原与 #194 同号，重号整理时另立新号）

### 根因（定案，见 issue 单）
1. 自适应 GC 阈值按 `liveCount × growthFactor_(2.0)` 棘轮，持续 burst 下每轮
   容忍 ~6.8M 垃圾 → 堆棘轮至多 GB（57MB 文件 → 6.2GB RSS）。
2. sweep 由 quorum 内最后到达的执行器在 safepoint 屏障内运行，其余执行器停车
   ——心跳停摆是设计使然；sysmon 无 GC 感知 ⇒ 慢 sweep 被当作卡死，升级抢占
   4 轮后 DumpAndAbort。
3. 附带：nudge 探针在 collect in-flight 期间按 gcPendingFlag_ 误记账；
   `static_cast<int>(liveCount * growthFactor_)` 大 growthFactor 下 int 溢出。

### 修复（本会话红方落树，未单列提交——随批次合入）
- `AdjustThreshold()`：自适应阈值钳制在 `AL_GC_MAX_THRESHOLD`（默认 4M 对象；
  `AL_GC_THRESHOLD` 固定模式不受影响）；先钳后转 int（顺带修溢出）。
- sysmon 心跳 collect 感知：collect in-flight 期间以 collector 进度计数器
  （mark drain / sweep walk / free loop 每 1024 对象一 tick）替代心跳判据；
  计数器冻结 120s 才判 wedge abort。nudge 探针 collect 期不记账。

### 验证
- 守卫 `tests/gc/test_gc_burst_threshold_cap.al`：rc=0
  （`PASS burst threshold cap: passes=3 rows=240000`，ratchet pin env + 精确计数）。
- 本会话 `--only gc --fresh` 聚焦回归全绿。


## 状态

tofix（等待蓝军验收）
