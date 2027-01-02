# tofix_issue_608 — 延迟销毁队列的判空在互斥量内读取（#608）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-31 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_608_deferred_destroy_queue_unlocked_read_20261231.md`

## 修复内容

`lang/c/vm/gc_collector.h` 声明、`lang/c/vm/gc_destroy.cc` 定义 `GcCollector::HasDeferredDestroys()`；`DrainPipelinesToFixpoint`
与退出排空循环的退出判断改用它，不再无锁读取 `deferredFrees_`。

## 守卫

`tests/gc` 类目（回归覆盖）。

## 验证记录（2026-12-31）

- macOS arm64：`tests/gc` 类目四轮通过。

## 审计方验收记录（2027-01-02）

修复经代码审读确认：延迟销毁队列的判空改在互斥量内调用 `HasDeferredDestroys()`。Linux x86_64 ThreadSanitizer 构建上
`tests/gc/test_gc_closure_container_churn.al` 在压力调度环境下退出码 0、没有数据竞争报告；`tests/gc` 类目在三平台套件运行的每一轮
通过。
