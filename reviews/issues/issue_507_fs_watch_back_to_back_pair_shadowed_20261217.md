# 507 — [modules/fs/高] fs.watch 背靠背两目录变更时第二个路径被第一个路径的重复通知遮蔽

- **类别**: 原生模块正确性（fs 文件变更通知）
- **风险**: 高（多目录监听的等待语义违约：两次变更只送达一个目录的事件，第二个 `fs.waitChange` 返回重复路径）
- **日期**: 2026-12-17
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-17 开发方修复，待审计方验收）

## 实测行为

`tests/fs/test_fs_watch_multi.al` 场景"a back-to-back pair delivers the second path"（161 行断言）在
Linux 与 Windows 全轮次失败（见 `docs/agents/baselines.md` 2026-12-16/17 两条基线记录），macOS 通过。
失败形态：两个目录背靠背各写一个新文件后，第一次 `waitChange` 送达第一个路径（通过），第二次
`waitChange` 返回的仍是第一个目录的路径，断言的跨目录配对不成立。

## 根因

一次 `fs.writeFile`（open(O_CREAT|O_TRUNC) + write + close）在 Linux inotify 上产生同路径的
IN_CREATE/IN_MODIFY/IN_CLOSE_WRITE 三个通知，Windows ReadDirectoryChangesW 产生
FILE_ACTION_ADDED + FILE_ACTION_MODIFIED 多个通知；macOS kqueue 快照差分每个新文件只报一次。

共享投递层（`modules/fs/fs_watch.cc` 的 `BackendArrived`）把第一个通知交给停泊的等待者后，尾部
同路径重复通知落进 `pendingPaths`——队列侧合并守卫只比较 `pendingPaths.back()`，与"刚投递出去的
路径"无关。下一次 `fs.waitChange` 按 watchIds 列表顺序扫描各队列（`WaiterStart`），第一个目录的
陈旧重复路径排在第二个目录的新鲜事件之前被取走，`r2` 重复 `r1` 的路径。macOS 后端一次写只产生
一次报告，不存在陈旧重复，所以两种送达顺序都能通过。

重复通知与投递在同一批 read()/同一缓冲内落地（微秒级），远早于 VM 恢复协程并到达第二次
`fs.waitChange`，因此 Linux/Windows 每轮必现。

## 修复

`WatchEntry` 增加 `recentReports`（每路径最近一次真实报告时刻，registry 锁内维护）。
`BackendArrived` 在投递/入队之前先做同路径合并窗口检查：窗口内（150ms）重复到达的同路径通知
直接丢弃，不再进入投递或 `pendingPaths`；锚点只在真实报告时刷新，被抑制的重复不刷新，所以窗口
之后的同路径再次写入照常报告。一次 OS 可见写入的多条通知只报告第一条，一个路径不会遮蔽别的
路径的事件。长生命周期监听的地图按窗口过期做机会性收缩。

## 守卫

`tests/fs/test_fs_watch_multi.al`（既有）的背靠背场景即守卫：修复前 Linux/Windows 每轮失败，
修复后 macOS 本地 3 次运行与 fs 类目聚焦套件 51/51 通过。

## 复现命令

```
output/bin/al tests/fs/test_fs_watch_multi.al
# Linux/Windows 修复前打印 FAIL: a back-to-back pair delivers the second path 并以非零退出
```
