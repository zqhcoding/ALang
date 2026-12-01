# Issue #420: [vm/gc·高] M:N 并行下 native 终结器内联执行引发锁序反转：VM 线程持全局锁取容器锁、worker 持容器锁取全局锁，互等至 watchdog abort

- **分类**: VM 运行时（GC 终结器派发 × M:N 并行调度 × 模块属性锁序）
- **风险**: 高（宿主长连接应用必现挂死，唯一恢复手段是杀进程）
- **日期**: 2026-12-01
- **状态**: resolved（2026-12-01，并行锁启用时 native 终结器改为排队到终结器 drain，drain 在无锁安全点完成派发；守卫 tests/socket/test_socket_finalize_mn_parallel_store.al）

## 现象（宿主应用实测，watchdog 转储）

macOS arm64 实机，宿主应用（WebSocket 长连接 + 定时器负载，M:N 并行）运行约 25 分钟后 VM 线程心跳停摆 32 秒，watchdog dump 并 abort。两条线程栈互等：

- VM 线程：`MirrorMainModuleVar` → `SlotDestroySlow` → `GcUnrefImpl` → `FinalizeOrDefer` → `RunNativeFinalizer` → `SocketTcpFinalize`（模块侧）→ `ApiGetAttr` → `ContainerGuard`（recursive_mutex::lock 阻塞）。
- worker 1（唯一在跑的 worker）：`RunCoroSlice` → `InstCallMethodImm` → `InstCallMethod` → `std::mutex::lock` 阻塞。

## 根因

树内文档锁序是固定的 container-then-globals（InstCallMethod 的派发查找两把都持，按容器锁→全局锁顺序）。VM 线程路径违反该顺序：

1. 模块级 store（`do_hot_StoreLocal` 模块分支）在 `SyncModuleAttr` / `MirrorMainModuleVar` 内持 `globalVarsMutex_` 期间覆写 slot，被置换的旧 slot 引用归零。
2. `FinalizeOrDefer` 的 native form 分支在**同一把锁的作用域内**内联执行 `RunNativeFinalizer`（socket 容器的 `__finalize`）。
3. 终结器走模块 API（`ApiGetAttr`）→ `ContainerGuard` 要 `containerMutex_`——被 worker 的派发查找持有；worker 随后要 `globalVarsMutex_`——被 VM 线程持有。AB-BA 互等。

附带证据：dump 中事件循环有一个 stale timer（wakeup lost 标记），是 VM 线程停摆的果而非因。

## 修复

- `FinalizeOrDefer` native form 分支：`ModuleAttrLocksEngaged()`（= `mnParallel_ || poolMembers>0`，与 `LockGlobalVars` 的启用谓词一致）为真时改走 `EnqueueFinalizeEntry` 排队，返回 false 把级联停在队列的保留单元后。drain 点（slice 入口、调度器、call 尾部）均在无锁安全点；drain 的完成级联经 `CallFinalizer` 派发 native 终结器（`kFinalizeRanFlag` 保证一次）。
- 完成级联的 flag 分支补复活守卫：`CallFinalizer` 后引用计数大于 0 则返回 false 取消销毁，与内联路径契约一致。
- 单 worker 且无池成员时（锁不启用）保持原内联路径，行为不变。

## 审计留档：fast-throw 传输 × 全局锁的潜在泄漏（未修，当前不可达）

`TrThrow` 的 fast-transport 分支用 `longjmp` 直跳 dispatch 落地垫，跳过所有未登记 `lockLedger_` 的 C++ 析构；`lockLedger_` 只登记 `containerMutex_`（`ContainerGuard`）。若未来在 `LockGlobalVars` 作用域内出现 TrThrow 源，全局锁会被永久泄漏。当前不可达的依据：

- 全局锁作用域内现有代码只有 `InternName` 与 attrs `Find/Insert`（分配走 GC，不抛 ALang 异常）；
- slot 析构触发的终结器（本单修复后）在并行下全部排队，不再在锁内运行用户代码；
- 原生模块调用在 `CppRegionGuard` 区域内（`cppRegionDepth_ > 0`），TrThrow 走 C++ 传输，析构正常执行。

维护约束：向全局锁作用域内引入任何可抛 ALang 异常的代码之前，需先把 `globalVarsMutex_` 接入 lock ledger（或维持本约束不变）。

## 复现与守卫

- 复现载体：`tests/socket/test_socket_finalize_mn_parallel_store.al`（+.env 钉 `AL_CO_MN=2`、`AL_VM_WATCHDOG_TIMEOUT=10`）——主协程模块级 store 反复覆写 udpBind 容器丢最后一个引用，worker 协程并发跑方法派发路径。
- 竞态窗口为纳秒级，统计触发概率低；现场证据以宿主 watchdog 转储为准（栈签名见上），守卫用于回归行为（churn + worker 全部完成、退出码 0）。
- 验证：`--only socket,gc,coroutine` 七轮全绿（282×3 模式轮 + stress/gc 轮）。
