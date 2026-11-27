# tofix_issue_257: cycle 候选捕获移到递减之前：screen/flag/pin 直到入队全程持有引用

- **状态**: tofix（2026-11-05 修复已提交，待审计方验收）
- **登记日期**: 2026-11-05
- **关联**: `issue_257_worker_cycle_candidate_screen_race_20261103.md`；竞争复现用例
  `tests/coroutine/test_co_channel_select_object_handoff.al`（TSan ×8 协议）

## 根因与修复

`GcUnrefImpl` 的候选捕获（`CanBeCycleMember` 形状筛查、置 `sweepGrace`、
refcount pin、入队）原先在 `fetch_sub` **之后**执行。此时本线程的递减已经落地
（rc ≥ 1，对象存活），但**另一线程对最后一份引用的并发递减**可能在同一窗口进入
destroy 级联（`CallFinalizer`/`UnrefChildSlots` 写）和 `FreeObject`/slab 复用。
TSan 报出两种形态：

1. screen 无锁读 × destroy 写（`CanBeCycleMember` × `UnrefChildSlots`）；
2. flag/pin 原子 RMW × `SlabAllocator::Free`，属 UAF 级。并且 `fetch_add==0` 仲裁
   在槽位被复用后失效，可能把 flag 污染或偷 pin 落到该槽位的新占位对象上。

修复：**捕获整体移到递减之前**。这时本线程仍持有正要释放的引用，rc ≥ 1，
对象不可能被并发释放（destroy 需要 rc==0）。筛查读、flag RMW、pin、入队全部
落在安全区内；递减之后不再有任何 header 触碰。关键不变量仍然保持：

- 只要 `flag⇒pin 在场` 成立，floor 分支（`prevRc==2` + flag）下的 rc 就恰好是本
  引用加 pin 单位，不存在并发摧毁者，claim CAS 始终消耗 pin 单位；
- 捕获前置使取快照时本引用尚未递减，轮次快照因此偏保守（多读到一个外部引用），
  条目仍按代际校验退役；
- `rcBefore.load()==1` 时跳过捕获，纯递减直达 `prevRc==1` 快速销毁路径，
  `a2d19f0e`/`fa0a2b8f` 的无环快速路径（screen=NO，无 pin 无入队）不受影响；
- 竞争双递减（本线程与对方各持一 ref）的线性化序不变：恰好一方见 `prevRc==1`。

`CanBeCycleMember` 的「残留竞争注记」改写为生命周期论证。同一对象内容的并发
变更仍按 SPEC 13.5 归用户责任，最坏情况是候选资格延迟一轮。

## 验证

- **TSan（配方见 docs/agents/tsan.md，macOS arm64）**：守卫
  `test_co_channel_select_object_handoff.al` 跑 ×8，**全部 rc=0、零报告**
  （修复前 HEAD 为 4/4 rc=139，每轮 2-3 份报告）。mn_chaos、mn_sleep_churn、
  select_churn_scaled、channel_rc_churn_soak、yieldpark_wedge 五点抽测，
  全部 rc=0 且零报告。
- release 重建（全量构建、非 -i）后：gc+coroutine **222/222 × 2 轮**；
  **mem_suite 29/29**（pin 计数敏感区无回归）；两个守卫直跑也全部通过。
- TSan 会话期间改的 CMake 门补丁已还原（CMakeLists.txt 未提交入库），release 二进制已
  按规程全量恢复。

## 遗留

- tsan.md Findings #2（memdbg forensics ring 自竞争，问题在诊断仪而非解释器逻辑）
  维持 open，与本单无关。
- #233 的残留并行重复候选问题（工单关联项）待审计方复验时一并观察。
