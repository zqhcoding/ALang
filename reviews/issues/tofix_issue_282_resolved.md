# tofix_issue_282: native wait 结束撞上 in-flight GC round：mid-round mutator 与 upvalue reaper 悬挂链导致 double free

- **状态**: resolved（2026-11-16 审计方审计验收）
- **修复提交**: `ecf42914` fix(vm): block native wait ends on in-flight GC
  rounds; lock upvalue list（与本单 issue 文件在同一提交中入库，2026-11-11）
- **根因**（三层叠加，与单内「根因方向」逐条对应）:
  1. 漏洞 A：`ExecutorNativeWaitEnd` 对 in-flight round（`collecting_`）早退，直接
     返回且不进入屏障，导致 native 收尾与恢复后的字节码在堆正在 drain 时执行 mutate；
  2. 漏洞 B：`MnEnterSafepointIfRequested` 的 GcGuard 早退对 in-flight round
     同样放行（guard 只对 pending round 正确）；
  3. 防御缺口 C：`UpvaluePool::allUpvalues_` 全局侵入式链表 push（任意 worker
     线程闭包捕获）与 reaper unlink+delete（屏障内）没有同步。经典的交错执行产生
     悬挂的 `nextAll`，下一轮 reap 出现 double free（libmalloc "pointer being
     freed was not allocated"，`DrainOnlyRound+0x114` 内联 reaper 走查，与下游 27.9h 崩溃转储
     逐字节吻合）。
- **修复内容**:
  1. `ExecutorNativeWaitEnd` 删除 `collecting_` 早退，无条件重入
     `MnEnterSafepointIfRequested`（arrival 循环按 collecting_ 条件等待 round 完成 drain，
     单 worker 模式依赖该到达计数）；
  2. GcGuard 到达时区分 pending（defer，原语义）与 in-flight（持 `sched_->mu_` 等待
     `gcCv_` 直至 drain；等待本身不触碰堆；guard 临时对象由 native-held refs
     注册表覆盖；rc/drain round 没有 mark/sweep，不存在该暴露）；
  3. `UpvaluePool` 链表操作收拢到 `listMutex_` 之下（NewUpvalue 锁外分配、锁内接线；
     `ReapDeadUpvalues` 两阶段：锁内 unlink 收集、锁外 delete 级联；
     `ReleaseAllOpen` 锁跨两趟且 cascade 不重入池，无自死锁；
     `ForEachUpvalue` 同锁）。
- **验证记录**:
  - 守卫 `tests/coroutine/test_co_safepoint_uvchurn.al`（与修复同一提交入库）
    ASan 构建直跑 PASS（2026-11-16 审计方复跑 rc=0）；
  - 聚焦套件 coroutine 类目（含 stress/单 worker/强制并行模式轮）2026-11-16
    验证全绿；
  - 下游 28h 崩溃形态所依赖的两个漏洞由屏障修复关闭：mid-round mutator 不再存在，
    链表竞争窗口由锁收尾，这是两层独立的纵深防御。
- **日期**: 2026-11-16（审计方审计补建档案；修复与守卫提交于 2026-11-11）
