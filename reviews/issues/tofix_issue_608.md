# tofix_issue_608 — 延迟销毁队列的判空在互斥量内读取（#608）

- **状态**: tofix（2026-12-31 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_608_deferred_destroy_queue_unlocked_read_20261231.md`

## 修复内容

`lang/c/vm/gc_collector.h` 声明、`lang/c/vm/gc_destroy.cc` 定义 `GcCollector::HasDeferredDestroys()`；`DrainPipelinesToFixpoint`
与退出排空循环的退出判断改用它，不再无锁读取 `deferredFrees_`。

## 守卫

`tests/gc` 类目（回归覆盖）。

## 验证记录（2026-12-31）

- macOS arm64：`tests/gc` 类目四轮通过。
