# tofix_issue_236: burst 分配导致堆棘轮增长，watchdog 误判为卡死（开发方处置）

（单据 issue_236_burst_alloc_heap_ratchet_watchdog；原与 #194 同号，重号整理时另立新号）

### 根因（定案，见 issue 单）
1. 自适应 GC 阈值按 `liveCount × growthFactor_(2.0)` 棘轮式增长。持续 burst（短时间内
   大量分配）下，每轮允许 ~6.8M 个未回收对象，堆因此可以棘轮到 GB 量级：
   57MB 的输入文件对应 6.2GB RSS。
2. sweep 由 quorum 中最后到达的执行器在 safepoint 屏障内执行，其余执行器此时停车，
   所以心跳停摆是设计上的必然。sysmon 不了解 GC 的状态，于是把慢 sweep 当成卡死，
   升级抢占 4 轮之后调用 DumpAndAbort。
3. 附带问题：nudge 探针在 collect 进行期间依据 gcPendingFlag_ 记录错误的进度；
   `static_cast<int>(liveCount * growthFactor_)` 在 growthFactor 较大时发生 int 溢出。

### 修复（本会话开发方已提交，未单独成一次提交，随批次合入）
- `AdjustThreshold()`：自适应阈值钳制到 `AL_GC_MAX_THRESHOLD`（默认 4M 对象；
  `AL_GC_THRESHOLD` 固定模式不受影响）。先钳制再转 int，同时修掉了溢出。
- sysmon 心跳增加对 collect 的感知：collect 进行期间改用 collector 的进度计数器替代
  心跳判据（mark drain、sweep walk、free loop 每 1024 个对象记一次 tick）。
  计数器冻结 120s 才判定为 wedge（线程卡住不再推进）并 abort。
  nudge 探针在 collect 期间不再记录进度。

### 验证
- 守卫 `tests/gc/test_gc_burst_threshold_cap.al` 返回 rc=0
  （`PASS burst threshold cap: passes=3 rows=240000`，使用 ratchet pin 环境变量与精确计数）。
- 本会话 `--only gc --fresh` 聚焦回归全部通过。


## 状态

tofix（等待审计方验收）
