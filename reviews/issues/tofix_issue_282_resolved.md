# tofix_issue_282 — native wait 结束撞 in-flight GC round：mid-round mutator × upvalue reaper 悬挂链双 free

- **状态**: **resolved（2026-11-16 蓝军审计验收）**
- **修复提交**: `ecf42914` fix(vm): block native wait ends on in-flight GC
  rounds; lock upvalue list（与本单 issue 文件同提交落盘，2026-11-11）
- **根因**（三层叠加，与单内「根因方向」逐条对应）:
  1. 漏洞 A：`ExecutorNativeWaitEnd` 对 in-flight round（`collecting_`）早退直接
     返回、不进屏障——native 收尾与恢复的字节码对一个正在 drain 的堆 mutate；
  2. 漏洞 B：`MnEnterSafepointIfRequested` 的 GcGuard 早退对 in-flight round
     同样放行（guard 只对 pending round 正确）；
  3. 防御面 C：`UpvaluePool::allUpvalues_` 全局侵入式链表 push（任意 worker
     线程闭包捕获）与 reaper unlink+delete（屏障内）无同步——经典交错产生悬挂
     `nextAll`，下轮 reap 双 free（libmalloc "pointer being freed was not
     allocated"，`DrainOnlyRound+0x114` 内联 reaper 走查，与下游 27.9h 崩溃转储
     逐字节吻合）。
- **修复内容**:
  1. `ExecutorNativeWaitEnd` 删除 `collecting_` 早退，无条件重入
     `MnEnterSafepointIfRequested`（arrival 循环的 collecting_ 门等 round drain，
     单 worker 模式依赖该到达计数）；
  2. GcGuard 到达区分 pending（defer，原语义）/in-flight（持 `sched_->mu_` 等
     `gcCv_` 至 drain；等待本身不触堆，guard 临时对象由 native-held refs
     注册表覆盖，rc/drain round 无 mark/sweep 无此暴露）；
  3. `UpvaluePool` 链表收进 `listMutex_`（NewUpvalue 锁外分配、锁内接线；
     `ReapDeadUpvalues` 两阶段：锁内 unlink 收集、锁外 delete 级联；
     `ReleaseAllOpen` 锁跨两趟且 cascade 不重入池，无自死锁；
     `ForEachUpvalue` 同锁）。
- **验证记录**:
  - 守卫 `tests/coroutine/test_co_safepoint_uvchurn.al`（与修复同提交落盘）
    ASan 构建直跑 PASS（2026-11-16 蓝军复跑 rc=0）；
  - 聚焦套件 coroutine 类目（含 stress/单 worker/强制并行模式轮）2026-11-16
    门禁全绿；
  - 下游 28h 形态的面由屏障双漏洞关闭——mid-round mutator 不再存在，
    链表竞争窗口即被锁收口（纵深防御两独立层）。
- **日期**: 2026-11-16（蓝军审计补建档案；修复与守卫落盘于 2026-11-11）
