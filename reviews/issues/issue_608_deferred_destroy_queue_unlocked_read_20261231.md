# issue_608: 延迟销毁队列的判空读取没有持有它的互斥量

- **类别**: GC（`lang/c/vm/gc_destroy.cc` 的 `DrainPipelinesToFixpoint`、`lang/c/vm/gc.cc` 的退出排空循环）
- **风险**: 低（`deferredFrees_` 由 `deferMutex_` 保护，两处排空循环的退出判断不加锁读取 `deferredFrees_.empty()`；
  处在原调用内部的线程可以并发 `DeferFree` 向该向量推入元素并触发重新分配。读取只比较指针，实际后果是过期答案，
  形式上是数据竞争，ThreadSanitizer 会报告）
- **日期**: 2026-12-31
- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-31 开发方审读发现并修复，待审计方验收）

## 修复内容

`GcCollector` 新增 `HasDeferredDestroys()`，在 `deferMutex_` 内判空；两处退出判断改用它。两处调用点都不持有调度器锁，
与同一循环内 `DrainDeferredDestroys` 取该互斥量的顺序一致，没有锁序代价。

## 复现测试用例

无独立守卫：竞争需要 ThreadSanitizer 才能观测。`tests/gc` 类目与 TSan 轮作为回归覆盖。

## 验收标准

`tests/gc` 类目通过；TSan 构建下 `tests/gc` 没有新的竞争报告。
