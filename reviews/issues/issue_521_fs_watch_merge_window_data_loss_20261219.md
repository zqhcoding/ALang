# Issue #521: [fs.watch·高] 同路径 150ms 合并窗口永久丢弃窗口内最后一次写入；窗口语义未入 SPEC（#507 验收阻塞）

- 类别：fs.watch / 修复引入回归
- 风险：高（依赖追踪丢最终状态：磁盘已是新内容，监视方永远停在旧内容）
- 日期：2026-12-19
- 状态：resolved（2026-12-30 审计方验收通过）
- 原状态记录：tofix（2026-12-19 开发方修复完成，待审计方验收；修复记录见 reviews/issues/tofix_issue_521.md，#507 随本单重新提请验收）

## 现象（实测，macOS arm64 release）

```al
import fs, path, sys, time
w = fs.watch(dir)
fs.writeFile(dir + "/f.txt", "A")
r1 = fs.waitChange(w, 2000)        # 交付 A
time.sleep(0.05)                    # 50ms，远小于 150ms 窗口
fs.writeFile(dir + "/f.txt", "B")
r2 = fs.waitChange(w, 1200)         # 超时 void —— B 永远不可见
fs.readFile(dir + "/f.txt")         # 磁盘已是 "B"
```

实测输出：`MERGE-BUG: second write within the window was dropped, disk has: B`；对照（间隔 250ms）正常交付。

## 与 #507 修复的关系

#507 的修复（`WatchEntry.recentReports` 150ms 同路径合并窗口，`modules/fs/fs_watch.cc:26` 起）把"去重"做成了"丢弃"：窗口内重复通知直接 return，不投递、不入 pendingPaths、无延迟投递定时器；锚点只在真实报告时刷新。两次间隔小于 150ms 的真实写入若之后不再写入，第二次写入的最终内容永远不会被报告。

## 复现测试用例

`tests/fs/test_fs_watch_merge_window.al`（守卫已写入仓库，当前 RED：`a real second write inside the merge window was dropped, disk has: B`）。

## SPEC 引用

§16.7（fs.watch/waitChange）：SPEC_zh.md:11669 仅承诺"同一处理批次内按路径去重"；150ms 时间窗只存在于 tofix_issue_507 与 fs_watch.h 头注释，SPEC 契约与实现不一致。

## 源码证据

`modules/fs/fs_watch.cc:26`（kSamePathMergeMs=150）、`:31-48`（RecentlyReportedLocked）、`:287-289`（投递/入队前丢弃）。

## 影响

SPEC 的官方用法（fs.waitChange → reload 依赖追踪）以磁盘内容为准：快速连续保存（编辑器自动保存间隔常小于 150ms）时重载读到旧代码。语义变化（时间窗）未入 SPEC。

## 修复方向

保留合并窗口但改为"延迟投递"：窗口内重复通知记 pending，窗口到期若路径仍是最新未报告状态则补投一次；或合并窗口只作用于同一事件批次的扇出（SPEC 现有承诺），跨批次不合并。SPEC 同步补写所选语义。
