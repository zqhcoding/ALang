# Issue #129 — [原语/取消] cancel 落在 RUNNING→park 同一切片窗口即丢失；mutex 持有者死亡后所有权不转移；wg.wait 在非 coroutine 上下文入队 nullptr 并解引用；sc.wait 全程持锁驱动子协程

- **分类**: 协程运行时（取消时效 / 同步原语健壮性）
- **风险**: 高。四项都有确定性红测：cancel 永久丢失；等待者永久挂起；嵌套 native 调用下 nullptr 崩溃；确定性死锁
- **日期**: 2026-10-03
- **状态**: resolved。2026-10-10 蓝军验收通过：3 个守卫 ×3 模式，9/9 全部通过。原记录：A/B/D 已修复并各带守护用例；C 再验证后以加固守卫完成收尾，见下文

## A. cancel 丢失于 RUNNING→park 同一切片窗口（确定性红，3/3）

`cancel()` 只有在检查瞬间 `state==CORO_WAITING` 成立时才调用 CoroForceWake
（vm.cc:22165）；所有 park 路径都不会复查 `cancelRequested`。
原生调用（如 re 回溯 ~100ms）持有切片期间 cancel 到达，只被记录下来；
同一切片随后在 recv 处 park，标志再也不会被复查，
没有发送者的会合 recv 因此永不完成：

```
test_co_cancel_park_window_race.al: AssertionError: cancel-in-window must interrupt the recv, got TimeoutError
```

修复方向：`CoroBlock`/`ApiCoroBlock*` 发布 WAITING 状态后复查标志，命中就对自己调用
CoroForceWake（复用 Dekker 握手；注入与 detach 在重派发的切片起点完成）。
依据是 SPEC 13.2.3 的"立即打断"。

## B. mutex 持有者死亡：已 park 的等待者永久挂起，新加锁者跳过 FIFO（确定性红，3/3）

死亡持有者的回收（vm.cc:4805-4808）只清 locked/owner，且只在新的 lock()/tryLock()
到达时才运行。已 park 的等待者没有任何唤醒者（唯一的唤醒路径是 unlock），
于是永久挂起；并且清锁之后，新到达的加锁者会插队。

```
test_co_mutex_owner_fault_waiters.al: TimeoutError: wait timed out   （r1 = win-host.wait(3000)）
```

修复方向：在完成记账时释放死亡帧持有的互斥锁，并走 unlock 的所有权转移路径
（队头等待者获得所有权并被唤醒，保持 FIFO 顺序）；
cancel 与所有权转移的竞态（acquired&&owner==self 的 detach 不回滚）一并修复。

## C. wg.wait 在非 coroutine 上下文：nullptr waiter 条目 + CoroBlock(nullptr) 解引用

`data->waiters.push_back(self)` 先于 `self != nullptr` 检查执行。在 pool 线程
回调（http chunkCb）中 nestedNativeDepth>0，CoroBlock 会抛出，但 nullptr 条目
已经入队；下一次 done() 调用 `CoroUnblock(nullptr)` 时读 `hf->state` 崩溃。
channel/mutex/select 都有 self==nullptr 守卫，只有 wg 缺少；`CoroBlock(nullptr)`
也没有入口守卫。

### 再验证与收尾（2026-10-05）

  立案时依据的 nullptr 前提，在本机当前所有受支持的回调路径上已无法复现。
  上下文处理在本单提交之后经历了多轮修复（native 完成路径统一、
  streaming resume 在协程切片内驱动 chunkCb）。实测结果：

- chunkCb（pool 线程）：`E().currentCoro_` 是被恢复的外层协程（非空）；
  wg.wait 入队的是真实帧，CoroBlock 因 nested 拒绝后，catch 将条目擦除成功，无泄漏。
- http.serve 请求 handler：运行于 serve 协程切片（非空），wait 正常停泊或超时。
- 裸 `std::thread` + `api->CallFunction`：不构成有效载体。CallFunction 的
  局部派发依赖模块管理的池线程生命周期，在非托管线程上链状态不保证
  （实测自旋挂起）。该形态已放弃，并从探针模块撤除。

静态缺口确实仍然存在（无条件 push_back、CoroBlock/CoroUnblock 无空值守卫），
按防御性加固修复：

1. `wg.wait`：counter>0 且 self==nullptr 时抛出可捕获的 RuntimeError（不排队）。
2. `CoroBlock`：增加入口守卫 `hf == nullptr`。
3. `CoroUnblock`：入口拒绝空帧（返回 1）。

契约守护用例：`tests/http/test_http_chunkcb_wg_wait_refusal.al`，验证 chunkCb
上下文拒绝契约以及事后 done()/再等待的可用性，×3 轮全绿。
当前架构下不存在自然的 nullptr 载体，无法先写出红测；
三处守卫针对的是静态代码就能看出的缺口，属防御性修复。

## D. sc.wait 全程持有 ScopeData::mu（确定性红，3/3）

`HandleScopeMethod`（vm.cc:4958）在整个方法期间持锁，wait 的逐子驱动也在锁内。
于是子协程调用 `sc.run()`（动态添加任务，是 wg add 已保证的合法形态）时，
必然发生死锁：

```
test_co_scope_run_during_wait.al: TimeoutError: coScope wait timed out
```

修复方向：锁内只拷贝 children 并做校验，驱动过程移到锁外；run-during-wait 因此成为合法形态。

## 复现

```bash
output/bin/al tests/coroutine/test_co_cancel_park_window_race.al
output/bin/al tests/coroutine/test_co_mutex_owner_fault_waiters.al
output/bin/al tests/coroutine/test_co_scope_run_during_wait.al
```

## 关联

- 三个红测，另有一个 wg nullptr 用例待 pool 线程上下文构造（计划以 http chunkCb 为载体）
