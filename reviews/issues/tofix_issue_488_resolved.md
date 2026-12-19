# tofix_issue_488 — upvalue 创建计入 GC 触发量

- **状态**: tofix（2026-12-16 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_488_upvalue_alloc_gc_trigger_20261216.md`

## 修复

`UpvaluePool::NewUpvalue` 与 `NewUpvaluePtrArray`（`lang/c/vm/coro_types.h`）在分配时调用
`GcCollector::OnAlloc()`，与容器分片分配同一条触发记账。闭包密集而容器分配稀少的程序从此也能
推动回收轮次，已丢弃闭包的失效 upvalue（及其捕获值）在轮次的重收阶段释放。

触发请求的节奏仍受回收请求的最小间隔约束（`HandleGcThreshold` 的 pacing），密集触发在同一间隔
内合并为一次请求——本修复解决的是"从不触发"，不是"每次分配触发一次"。

## 守卫

`tests/gc/test_gc_upvalue_alloc_trigger.al`（新增）：子进程以 30 万次"创建并丢弃只捕获整数参数的
闭包"搅动——该形状不分配任何容器分片对象，修复前搅动窗口内的回收轮次为 0（轮次只在启动期出现），
修复后由 upvalue 分配推动出多轮（实测搅动窗口内 2 轮）。父进程固定触发阈值并让子进程周期性真实
停泊（零时长 sleep 不停泊），统计 CHURN-START 与 CHURN-END 之间 `AL_GC_STATS` 的轮次行数并断言；
按窗口计数是为了让启动期轮次不参与判定，负载与时序不影响信号。

## 验证记录（macOS arm64，release 构建，2026-12-16）

- 修复前：守卫失败，实测 1 轮（启动期），闭包-only 搅动从不触发回收请求。
- 修复后：守卫通过（搅动窗口内实测 2 轮，连续三次运行通过）；gc 与 functions 聚焦套件除一个与本改动无关的既有时长型失败
  （stress 轮预算）外全部通过。
