# tofix_issue_107 — stress 下 park-registry 双协程 ping-pong double-run 守卫 abort

- **根因（实证定位，非立项时候选）**: 入队路径缺失 parkTeardown/deferredWake 握手。停放序列为
  `parkTeardown=true → ForceState(WAITING) →（栈仍在停放线程 exec 内）→ 切片收尾 swap-back → parkTeardown=false →
  flush 消费 deferredWake 入队`。唤醒者（CoroUnblock）的 CAS `WAITING→READY` 在 teardown 窗口内即可成功，
  此时状态已可认领（READY），但栈尚未存回。CoroUnblock 自身有握手（查到 parkTeardown 置位就推迟入队），
  但其余入队/派发路径绕过了握手：
  ① MnWorkerLoop 切片后的重入队（原 `sched_->Enqueue` 直推）。这次重入队可能被任意延迟：pop 与其后
  检查之间可以被抢占，stress 的强制 yield 放大该窗口；重读的帧状态反映的是后一个周期。若那时帧正处于
  新一次 park teardown（已被唤醒者 CAS 成 READY、栈仍被持有），IsQueued 因前一条目刚被弹出而判否，随后
  推入新条目，弹出者认领，带着空栈进入 slice，double-run 守卫 abort；
  ② WakeResultWaiters（结果等待唤醒）CAS 后直接 EnqueueRunnable，不经过握手。
  诊断证据：fatal 时 `parkTeardown=1 deferredWake=1 sliceActive=1`（栈在停放线程 exec、帧已 READY）、
  两个 exec 各持一协程 currCoro/depth=2、bt=MnWorkerLoop pop；全部 ENQ 追踪显示条目入队时栈=32（安全）。
  由此证明致命条目来自延迟重入队，它在 teardown 窗口内二次推入。
- **修复**: ① 握手集中进 `VM::EnqueueRunnable`（deferredWake 发布 + parkTeardown 检查 + exchange 消费；
  seq_cst 与 flush 的 clear-then-exchange 构成 Dekker 对，入队不丢不重）；② MnWorkerLoop 切片后重入队改走
  EnqueueRunnable（不再裸推 sched_ 队列）；③ 协调器轮转泵的 dispatchable 判定增加 `!parkTeardown`，
  按状态派发不再接受处于 teardown 窗口的 READY；④ worker pop 卫生检查对 parkTeardown 帧同样 drop，
  作为陈旧条目的保底处理，重入队由 flush 负责。
- **验证**: 原 3/3 SIGABRT 复现（`AL_CO_SCHED_STRESS=on` park-registry ping-pong）修复后 5/5 PASS；
  守卫 `test_co_park_registry_dedup.al` 恢复 stress 全模式（此前加的 SKIP 门禁已移除）——stress ×3 /
  parallel ×2 / single ×1 全部通过；主套件三轮全部通过（1056/1056 + 单worker 1042/1042 + stress 210/210）；
  benchmark 53 项正确性全匹配。
- **状态**: resolved
