# tofix_issue_529 — fs.walk/scanDir 搅动滞留爬坡（#529）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-22 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_529_walk_churn_retention_ramp_20261219.md`

## 根因

两个独立成因，分别对应单据的两个现象。

1. **无界爬坡（约 28 到 36 对象/轮）**：原生迭代器的 `next` 回调在 `VM::AdvanceIterator`
   里被直接调用，运行在任何原生调用作用域之外。回调为产出值一路构造的中间值
   （`fs.walk` 每个条目的 `dirs`、`files` 两个列表和路径字符串）由 `NewContainer` 和
   `MakeString` 登记进当前作用域的 handout 登记，而"当前作用域"在这里是最外层的作用域：
   没有任何代码去扫它。这些中间值各自带着创建引用（`GcRef`）和 native-held 登记项，
   进程运行期间永不释放，显式 `gc.collect` 也不触及（登记项让它们在标记阶段可达）。
   产出值本身（条目列表）的创建引用由调用方的 `ConsumeIteratorProducedRef` 释放，但它在
   登记表里留下的条目同样永不清理。
2. **显式 collect 不收敛到一次调用内**：`gc.collect` 是原生调用，请求在调用的 `GcGuard`
   之下登记，到达被推迟到"下一个无守卫的 cadence 窗口"。派发循环每 64 条指令才检查一次
   这个窗口，所以 `gc.collect("full")` 返回后紧接的下一条语句看到的是回收开始前的堆。
   每次到达只跑一轮，一轮之后线程回到 ALang 代码，后续轮次要等下一个窗口，中间夹着
   用户代码。一次 full 回收在 rc 模式下需要 2 到 3 轮（grace/verdict 与子对象释放级联），
   因此单次 `gc.collect` 之后总有约两千多个对象处于轮次之间。

## 修复

1. `VM::AdvanceIterator` 的原生迭代器分支为每次 `next` 回调打开一个独立的作用域
   （`LangSlotScopeGuard`）。回调结束后由新增的 `CleanupIteratorAdvanceHandouts` 扫掉这次
   推进登记的全部 handout，唯独保留产出对象或迭代器的创建引用——它仍由调用方在值入栈
   之后经 `ConsumeIteratorProducedRef` 释放，原有约定不变。产出的字符串、bytes 和函数引用
   在转换时已经给 VM 值各自的资源，照常随扫描释放。回调抛异常时同样先扫描再外抛。
2. `RequestExplicitCollect` 登记请求时置位当前执行器的 `explicitCollectArriveCheck_`；
   派发循环在下一个指令边界消费这个标志并调用 `MnArriveExplicitCollect`，此时 collect
   语句的结果已经在操作数栈上。`MnArriveExplicitCollect` 改为循环到达：只要显式回收的
   收敛环节还在续排下一轮（`gcExplicit_ && gcRequested_`），就继续停留在屏障里跑下一轮，
   到达终态（completed 或 truncated）才返回。其它类型的请求（自动轮）不在此等待，仍交给
   cadence 窗口，避免在带限速的轮次上空转。GcGuard、嵌套原生帧或容器锁出现时照旧推迟，
   标志保持待处理。
3. 显式回收到达终态之前的两处配套修正（聚焦回归中发现）：
   - `RequestExplicitCollect` 与一个已在等待的请求合并时，清掉继承来的限速标志
     （`gcBacklogPaced_`）。cycle 模式下候选积压的续排轮是限速的，显式请求合并进去之后若
     保留这个标志，到达会被派发入口按 100 毫秒的轮间隔反复推迟，语句级到达随之空转。
   - 显式回收的收敛判定不再把候选缓冲区里原有的条目算作"仍有进展"。显式轮不消费候选
     缓冲区（显式 cycle 轮以根标记的未标记集合为种子），缓冲区非空时每一次
     `gc.collect` 都会跑满 8 轮并报告 `truncated`。现在只把本轮自己新排入的条目
     （闭包遍历超出访问预算时的推迟重排）算作进展。

## 守卫

`tests/gc/test_gc_walk_churn_retention.al`（审计方守卫，未改动）由 RED 转绿。

## 验证记录（macOS arm64，release 构建，2026-12-22）

- 守卫直跑 3 次：`walk churn live growth over 400 rounds: -360`，PASS。
- 同一形状的探针（未入库）在 100、400、1600、3200 轮下单次 `gc.collect("full")` 之后的
  live 增量均为 0；修复前 400 轮为 11178。
- 不含原生迭代器的纯 ALang 嵌套列表搅动探针：修复前单次 collect 之后残留 2200 到 2800
  个对象、需要 2 到 4 次调用才排空；修复后 `lastCollect` 为
  `{state: completed, rounds: 2}`，live 回到基线。
- `gc.rcAudit()`：corrupt=0；unaccounted 仅 1 个 heapFrame（主协程帧的根记账，与本单无关）。
- cycle 模式下显式回收的耗时：`tests/gc/test_gc_weak_container_stress.al` 在修复前（显式回收
  实际未执行）全程 14 毫秒；修复初版 41.5 秒（416 次 `gc.collect` 每次 100 毫秒，状态
  `truncated`、8 轮），对应上文第 3 条的两处问题；修正后 11 毫秒，
  `lastCollect` 为 `{state: completed, rounds: 1}`。rc 与 full 模式下空闲堆的单次
  `gc.collect` 均为 1 轮 completed。
- 聚焦回归（25 个相关类别加 SPEC 套件，`bash tests/run.sh --only ... --spec --fresh`，7 轮）：
  ALang 套件 1052/1052，单工作进程轮 1052/1052，强制并行轮 1051/1051，压力轮 233/233，
  GC 压力轮 90/90，cycle 轮 90/90，full 轮 90/90；SPEC 套件 464/464 两轮。无失败，
  无跨轮不一致。

## 审计方验收记录（2026-12-30）

审计方守卫 `tests/gc/test_gc_walk_churn_retention.al` 未被改动，rc、cycle、full 三种模式直跑通过，ASan 下通过。
