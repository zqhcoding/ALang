# Issue #129 — [原语/取消] cancel 落在 RUNNING→park 同切片窗口即丢失 + mutex 死主不转移 + wg.wait 非 coroutine 上下文 nullptr + sc.wait 持锁驱动

- **分类**: 协程运行时（取消时效 / 同步原语健壮性）
- **风险**: **高**（确定性红测：cancel 永久丢失 / 等待者永挂 / 嵌套 native 调用下 nullptr 崩溃 / 确定性死锁）
- **日期**: 2026-10-03
- **状态**: resolved（2026-10-10 蓝军验收通过（三守卫 ×3 模式 9/9）；原记录：A/B/D 修复带看护；C 再验证后以加固守卫闭环，见下）

## A. cancel 丢失于 RUNNING→park 同切片窗口（确定性红，3/3）

`cancel()` 仅在检查瞬间 `state==CORO_WAITING` 才 CoroForceWake（vm.cc:22165）；
所有 park 路径不复查 `cancelRequested`。原生调用（如 re 回溯 ~100ms）持切片期间
cancel 落地 → 同切片随后 recv park → 标志休眠 → 无发送者的会合 recv 永不完成：

```
test_co_cancel_park_window_race.al: AssertionError: cancel-in-window must interrupt the recv, got TimeoutError
```

修复方向：`CoroBlock`/`ApiCoroBlock*` 发布 WAITING 后复查标志并自 CoroForceWake
（复用 Dekker 握手；重派发切片起点完成注入与 detach）。SPEC 13.2.3"立即打断"。

## B. mutex 持有者死亡：已 park 等待者永挂 + 新锁者跳 FIFO（确定性红，3/3）

死主回收（vm.cc:4805-4808）仅清 locked/owner 且只在**新** lock()/tryLock() 到来时运行：
等待者无唤醒者（唯一唤醒路径是 unlock）→ 永挂；且清锁后新锁者插队。

```
test_co_mutex_owner_fault_waiters.al: TimeoutError: wait timed out   （r1 = win-host.wait(3000)）
```

修复方向：完成记账时释放死亡帧持有的互斥锁并执行 unlock 转移路径（队头等待者获
所有权+唤醒，FIFO 保持）；cancel 与所有权转移竞态（acquired&&owner==self 的 detach
不回滚）同修。

## C. wg.wait 非 coroutine 上下文：nullptr waiter 条目 + CoroBlock(nullptr) 解引用

`data->waiters.push_back(self)` 先于 `self != nullptr` 检查；pool 线程
回调（http chunkCb）中 nestedNativeDepth>0 → CoroBlock 抛出但 nullptr 条目已入队 →
下次 done() → `CoroUnblock(nullptr)` 读 `hf->state` 崩溃。channel/mutex/select 均有
self==nullptr 守卫，wg 独缺；`CoroBlock(nullptr)` 亦无入口守卫。

### 再验证与闭环（2026-10-05）

 立案时基于的 nullptr 前提在本机全部受支持回调路径上已不可复现——上下文处理
 在本单提交后经历多轮修复（native 完成路径统一、streaming resume 在协程切片内
 驱动 chunkCb），实测：

- chunkCb（pool 线程）：`E().currentCoro_` = 被恢复的外层协程（非空）；
  wg.wait 入队真实帧，CoroBlock 拒绝（nested）后 catch 擦除成功，无泄漏。
- http.serve 请求 handler：运行于 serve 协程切片（非空），wait 正常停泊/超时。
- 裸 `std::thread` + `api->CallFunction`：不构成有效载具——CallFunction 的
  局部派发依赖模块管理的池线程生命周期，非托管线程上链状态不保证（实测
  自旋挂起），已放弃该形态并从探针模块撤除。

静态缺口仍真实存在（无条件 push_back、CoroBlock/CoroUnblock 无空守卫），
按防御性加固修复：

1. `wg.wait`：counter>0 且 self==nullptr 时抛出可捕获 RuntimeError（不排队）。
2. `CoroBlock`：入口 `hf == nullptr` 守卫。
3. `CoroUnblock`：入口空帧拒绝（返回 1）。

契约守护：`tests/http/test_http_chunkcb_wg_wait_refusal.al`（chunkCb 上下文
拒绝契约 + 事后 done()/可用性，×3 轮绿）。自然 nullptr 载具在当前架构不存在，
无法先红；三处守卫为静态不变量修复。

## D. sc.wait 全程持 ScopeData::mu（确定性红，3/3）

`HandleScopeMethod`（vm.cc:4958）方法级持锁，wait 的逐子驱动在锁内 → 子协程
`sc.run()`（动态加任务，wg add 已保证的合法形态）确定性死锁：

```
test_co_scope_run_during_wait.al: TimeoutError: coScope wait timed out
```

修复方向：锁内仅拷贝 children + 校验，驱动在锁外；run-during-wait 转合法。

## 复现

```bash
output/bin/al tests/coroutine/test_co_cancel_park_window_race.al
output/bin/al tests/coroutine/test_co_mutex_owner_fault_waiters.al
output/bin/al tests/coroutine/test_co_scope_run_during_wait.al
```

## 关联

- 三个红测 + wg nullptr 待 pool 上下文用例（http chunkCb 载具）
