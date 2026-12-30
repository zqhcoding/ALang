# tofix_issue_521 — fs.watch 同路径合并窗口永久丢弃窗口内最后一次写入（#507 验收阻塞）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-19 开发方修复，待审计方验收；#507 的修复语义随本单修正后
  一并待验收）
- **对应缺陷单**: `reviews/issues/issue_521_fs_watch_merge_window_data_loss_20261219.md`

## 根因

#507 的修复把同路径去重做成了按「最近一次真实报告」锚定的 150ms 时间窗：窗口内的
重复通知直接丢弃（不投递、不入 pendingPaths、无延迟投递），锚点只在真实投递时
刷新。两次间隔小于 150ms 的真实写入若之后不再写入，第二次写入永远不会被报告
（磁盘已是新内容，依赖追踪方永远停在旧内容）；且时间窗语义只存在于 tofix 单与
fs_watch.h 头注释，SPEC §16.7 从未记载。

## 修复

按发现单给出的方案二（合并只作用于同一写入批次的扇出——SPEC 现有承诺的范围）：
合并的判据从「距上次真实报告的 150ms 窗口」改为「距该路径上一次到达的写入批次
间隙（kBatchGapMs = 20ms）」。一次 `fs.writeFile` 的 OS 扇出（Linux 的
CREATE/MODIFY/CLOSE_WRITE、Windows 的 ADDED+MODIFIED、macOS 的 vnode note）
在微秒级内到达，同批次内首次投递、其余吸收；间隔达到间隙的到达是新的写入批次，
无论与上一次投递多近都正常报告。判据按到达间隔计算，锚随每次到达刷新，因此
窗口内（间隙外）的真实再次写入不会被丢弃。

- `modules/fs/fs_watch.cc`：`RecentlyReportedLocked` 改为
  `SameBatchArrivalLocked`（到达间隔判据 + 锚随到达刷新），常量与注释重写；
  `fs_watch.h` 的字段注释与文件头注释同步。
- SPEC §16.7 zh/en「批次合并」补写批次间隙语义（20ms、按到达间隔划分、批次外
  的真实写入不丢）。

## 与 #507 修复的关系

#507 的验收目标（一次写入的扇出重复不得遮蔽另一路径的新鲜事件）保持成立：扇出
重复仍在批内被吸收，不进 pendingPaths、不投递；`tests/fs/test_fs_watch_multi.al`
（含背靠背两目录配对断言）修复后直跑 PASS。本单同时消除了 #507 修复的丢弃面。

## 守卫

`tests/fs/test_fs_watch_merge_window.al`（审计方守卫，未改动）：修复后直跑 PASS
（A 写入投递、50ms 后 B 写入投递、窗口后 C 写入投递三段断言全过）。

## 验证记录（macOS arm64，release 构建，2026-12-19）

- 修复前：守卫 RED（`a real second write inside the merge window was dropped,
  disk has: B`）。
- 修复后：本单守卫 PASS；#507 守卫 `test_fs_watch_multi.al` PASS；fs 类目聚焦
  套件除三张独立 RED 守卫（#542/#530/#529）外零失败。
- 平台维度：#507 的遮蔽形态源于 Linux/Windows 的多事件扇出，两台远端主机的
  fs 类目复跑在修复批次 bundle 验证轮执行。
- 关联：#458（模块热重载）被需求方退回的原因「进程内没有文件变更通知」已由
  fs.watch 交付覆盖，其验收复核待审计方执行（fs.watch 语义随本单定稿）。

## 审计方验收记录（2026-12-30）

审计方守卫 `tests/fs/test_fs_watch_merge_window.al`（未被改动）在 macOS 与 Linux 构建主机上直跑通过；SPEC §16.7 中英文有批次间隙语义。
