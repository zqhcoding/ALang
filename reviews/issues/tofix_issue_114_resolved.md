# tofix_issue_114 — yieldParked 冻结阀门释放 × 观察者驱动竞态 double-run abort

- **根因（与 #107 同族同根因）**: 入队路径缺失 parkTeardown/deferredWake 握手（详见 `tofix_issue_107_resolved.md`）。
  本单形状为 default 模式 ~12% 随机命中：观察链（.result 结果等待）经 MnParkForResult 停放观察者、
  WakeResultWaiters 完成唤醒——CAS `WAITING→READY` 在 teardown 窗口内成功后**直接 EnqueueRunnable**
  （无握手）→ 帧以 READY + 栈未存回状态入队 → 弹出者认领进入 → double-run 守卫 abort
  （转储特征 state=4/DONE|1、stack=0、lastRunner 异线程与该序列吻合——print 时刻的状态为竞态读取）。
  #111 的冻结阀门（kYieldParkFreezeMs 释放）与阻塞泵派发只是把帧重新送进这些无握手路径的放大器，
  非根因本体。
- **修复**: 同 #107——握手集中进 `VM::EnqueueRunnable`（WakeResultWaiters 等全部入队路径继承），
  泵派发与 pop 卫生同步收紧。
- **验证**: `probe_double_run_hunt.al` 四模式（parallel/single/stress/single+stress）× 40 轮聚合
  **0 命中**（立案时 default ~12%）；wedge 复发用例 + 关键协程守卫（result_mutual_cycle/anonymous_forms/
  wg_wait_timeout/shutdown_result_wedge）三模式全绿；主套件三轮全绿（1056 + 1042 + 210，0 失败）。
- **状态**: resolved
