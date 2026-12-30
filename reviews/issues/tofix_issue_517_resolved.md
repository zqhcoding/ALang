# tofix_issue_517 — cycle 模式批次滞留：延迟销毁条目被陈旧 freed 集永久误跳

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-20 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_517_cycle_mode_batch_strand_wrapper_datachild_20261218.md`

## 取证会话结论（根因收口）

滞留分支定位为 `GcCollector::EndSweep` 延迟销毁排空的"已清扫成员跳过"：排空以
`sweepBuffer_`（本轮孤岛成员）为 O(1) 成员集，但 `sweepBuffer_` 只在轮次实际回收孤岛时重建
（`RunTrialDeletion` 的回收尾），排空独轮（drain-only）、诊断轮、孤岛被保守丢弃的轮次都沿用
上一轮内容。一个 rc=0 的延迟销毁对象若复用了陈旧集合里某个早已释放成员的槽位地址，其销毁被
指针匹配永久跳过——条目从队列删除且无重试路径。该对象从此以 rc=0 形态滞留，其元素槽的引用
单位永不释放；被它持有的环因此多出一条真实外部边，试探删除的判定（数学正确）把环判活，无
自愈路径。取证同时确认：

- 方向 2 不成立：数据子节点的持有边**有**进入试探删除的遍历与 rc 数学
  （`ForEachGcChild` 对 Object 包装层的 listData/dictData/setData 以 `refHeld=true` 遍历计数），
  本批实测环判定为 `mathDead` 方向正确；环滞留是上面那条真实外部边（滞留节点的元素单位）所致，
  不是包装层可见性缺口。
- 方向 3 成立：跳过类出口（swept/probe/stale/rcNonZero）此前都没有重试路径，一条被误跳即永久
  滞留。

## 修复（`lang/c/vm/gc_destroy.cc`）

1. **freed 集逐轮收敛**：`EndSweep` 末尾清空 `sweepBuffer_`——集合只含本轮成员，无回收面轮次
   留空而不是携带上一轮内容，跨轮地址复用不再撞上陈旧票据。
2. **swept 跳过加活性证伪**：命中集合的条目先过 MemDebug 阴影探针与代次 belt（FreeObject 每次
   释放递增槽位代次，复用经 placement-new 保留递增值，代次匹配即"自 defer 起从未释放"= 活对象），
   活对象条目**重排回队列**等下一轮排空，不再丢弃；代次失配（本轮真被回收）才按原语义跳过。
3. **普查可见**：`AL_GC_STATS=sweep` 的 `[DRAINDBG]` 行新增 `sweptAlive` 计数（被重排的活条目数）。

## 守卫

`tests/gc/test_gc_cycle_batch_strand.al`（新增）：子进程固定 `AL_GC_MODE=cycle
AL_GC_THRESHOLD=5000`，四批"列表持闭包、闭包捕获列表"环（每批 1500，采样 6 弱引用），批尾
`gc.collect("cycle")` 后**最多 6 轮沉降**（搅动 + 显式 collect 重采样，归零即过），断言零采样环
存活于全部沉降轮。沉降循环是语义必需：kept 列表的原始数据子节点经延迟管线释放，显式 collect
可能在管线未达该条目时返回，此刻环的最后一次外部单位在途（实测 `alive0=6 → 沉降一轮后 0`），
这不是滞留；永久滞留面在全部沉降轮后仍非零。

## 验证记录（macOS arm64，release 构建，2026-12-20）

- 修复前 A/B（stash 实测，3 跑全同态）：第 0 批健康，第 1/2/3 批滞留——13 个采样环跨全部沉降轮
  存活（`aliveAfterSettle=6/1/6`），与缺陷单"第 0 批健康、第 1 批滞留、至进程结束不回收"同态。
- 修复后 3 跑全绿（`aliveAfterSettle=0` 全批）。
- gc 类目聚焦套件（主轮 + 单 worker + 强制并行 + stress + cycle + full 六轮）：除 #529 独立
  红守卫外零失败，本守卫六轮全绿。
- 取证会话（`gc.retainers` 两步协议）所见滞留环持有面：环自身闭包 upvalue 边 + 检查函数自身
  合法引用（模块全局/根结构）——无真实外部持有者，与"滞留节点元素单位是唯一真实外部边"的
  结论一致。

## 待审计方

- Linux/Windows 主机的 gc 类目复跑在修复批次 bundle 验证轮执行。

## 审计方验收记录（2026-12-30）

守卫 `tests/gc/test_gc_cycle_batch_strand.al` 在 rc、cycle、full 三种模式下直跑通过，ASan 下同样通过。cycle 进程模式下显式环回收不工作是独立缺陷，另立 #584。
