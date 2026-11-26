# tofix_issue_167 — mutex 死主 FIFO 交接越序（red 方处置）

- **状态**: tofix（待蓝军验收）
- **处置日期**: 2026-10-16
- **结论（归因反转）**: 互斥锁 FIFO 交接实现本身是正确的，它严格按到达（park）序交付。
  被守卫断言破坏的是「spawn 顺序 = 到达顺序」这一前提，该前提在 M:N 并行调度器下不成立。
  守卫按 #140 先例（不变量在并行语义下不可满足 → 测试重设计）重写，同时补强了
  原头注声称但从未测到的「fresh caller 不得跳队」检查点。

## 根因（COROTRACE 实证）

失败轮 `AL_CO_STATE_TRACE=1` 逐行解码（守卫 4 等待者，期望 [1,2,3,4]，实测 [1,3,2,4]）：

- spawn 派发竞争：w2（id=5）与 w3（id=4）的首切片被不同 worker 认领。w3 的切片
  先启动（trace 行 16 vs 22），先执行 `m.lock()`，先 park。
- park 序：w1 → w3 → w2 → w4（trace 行 15/19/24/27 的 `->3`）。
- 交接序与 park 序严格一致：owner 死亡 → MutexTransferOwnership 交 w1 →
  w1 unlock 交 w3 → w3 unlock 交 w2 → w2 交 w4。获取序 [1,3,2,4] 就是
  park 序，锁的 FIFO 机制没有任何越序。

M:N 语义下独立 spawn 的协程首切片无顺序契约（本地队列分发 + work stealing），
park 序 ≠ spawn 序是合法并行行为（对标 Go：goroutine 启动序不决定 Mutex.Lock 到达序）。

## 控制实验（release，默认并行轮）

| 实验 | 结果 |
|---|---|
| 原守卫（并发 spawn）采样 40 | 13/40 失败（[1,3,2,4]/[1,4,3,2]/[1,4,2,3]，均 = park 序） |
| 顺序 spawn-确认-park 阶梯（probe2）30 轮 | 0/30 失败 |
| 追加 fresh caller 中途入队（probe3）30 轮 | 0/30 失败（获取序 [1,2,3,4,5]，不跳队） |
| 单 worker / stress 轮（原守卫） | 全部通过。串行化使 park 序等于 spawn 序，与单据观察一致 |

## 处置内容
- **SPEC 引用**: `A_LANG_SPECIFICATION.md` §13.13.1（互斥锁 FIFO 交接契约）。守卫重写后按到达序固定，实现无需改动即满足该条。

1. **守卫重写** `tests/coroutine/test_co_mutex_dead_owner_fifo_breadth.al`：
   用顺序 spawn-确认-parked 阶梯把到达序固定为 [1,2,3,4]（每等待者确认 park 后才 spawn
   下一个），断言死主交接严格 FIFO；新增 fresh caller 中途入队段（必须最后获取）。
   头注同步说明「并发 spawn 下 park 序 ≠ spawn 序」的语义边界。
2. **实现加固** `lang/c/vm/core/sync/lock.cc`：已入队等待者的 lock()/tryLock()
   不再走 DONE-owner 回收捷径（回收等于立即持有，会插队到所有先 park 者之前）；该回收
   仅服务尚未入队的新到者。这是防御性改动：原回收窗口（owner DONE 与 MutexDetachParked
   之间）需要虚假唤醒才可达，本会话 trace 中观察到一次无害的无关 worker 唤醒
   （重 park 保持队列位置），加固消除了它可能插队的隐患。
3. 验证：重写守卫 40 轮默认并行 0 失败 + 单 worker/stress PASS；加固定值后 30 轮
   0 失败；全量套件三轮（1148/1126/249）全部通过 + benchmark 54/54 正确性全过。

## 保留观察项（非阻塞）

- trace 中的无关 worker 一次性唤醒（ctx=0x0 类）来源未逐点归因；其重 park 路径
  保持队列位置、无序影响。若后续再现，可用 `AL_CO_TRACE=1` 的 unblock 行（含
  caller 地址）直接定位唤醒源。
