# tofix_issue_507 — fs.watch 背靠背两目录变更，第二个路径不再被第一个路径的重复通知遮蔽

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-17 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_507_fs_watch_back_to_back_pair_shadowed_20261217.md`

## 根因

Linux/Windows 的一次 `fs.writeFile` 在后端扇出成多条同路径 OS 通知（inotify 的
CREATE/MODIFY/CLOSE_WRITE；ReadDirectoryChangesW 的 ADDED+MODIFIED），macOS 快照差分只报一次。
共享投递层把第一条交给停泊等待者后，尾部同路径重复落进 `pendingPaths`（队列侧合并守卫只比较
`pendingPaths.back()`，看不见刚投递出去的路径）；下一次 `fs.waitChange` 按 watchIds 顺序扫描，
第一个目录的陈旧重复路径压过第二个目录的新鲜事件，`r2` 重复 `r1` 的路径，跨目录配对断言失败。

## 修复

`WatchEntry` 增加 `recentReports`（每路径最近一次真实报告时刻）。`BackendArrived` 在投递/入队前
做同路径合并窗口检查：150ms 窗口内的重复通知直接丢弃；锚点只在真实报告时刷新，窗口之后的同路径
再次写入照常报告；地图超 256 条做机会性过期收缩。语义即"一个路径每个窗口至多报告一次"，与
fs_watch.h 头注释的合并契约一致。三个平台后端共用这一层，macOS 行为不变。

## 验证记录（macOS arm64，release 构建，2026-12-17）

- `tests/fs/test_fs_watch_multi.al` 修复前在本机（与其他 fs 用例一致）通过，修复后 3 次连续
  通过——本机只能验证不回归，跨平台生效以 Linux/Windows 套件轮次为准。
- fs 类目聚焦套件 51/51（含 watch wait/dir snapshot/shutdown 与 SPEC watch 用例）。
- Linux/Windows 主机构建与套件轮次的验收记录待审计方执行（修复代码已随工作树同步到两主机）。

## 2026-12-19 重新送验

2026-12-19 审计方验收退回：150ms 合并窗口会永久丢弃窗口内最后一次写入，且窗口语义未入 SPEC（`issue_521_fs_watch_merge_window_data_loss_20261219.md`）。合并语义已按 #521 重做：同路径重复通知按 20ms 写入批次间隙合并（`SameBatchArrivalLocked`/`kBatchGapMs`），批次间仍各报一次，窗口语义写入 SPEC §16.7 中英文。修复记录见 `reviews/issues/tofix_issue_521.md`，本单待随 #521 一并由审计方重新验收。

## 审计方验收记录（2026-12-30）

守卫 `tests/fs/test_fs_watch_multi.al` 在 macOS 与 Linux 构建主机上直跑通过；合并语义已按 #521 改为批次间隙。
