# tofix_issue_257 — cycle 候选捕获移到递减前：screen/flag/pin/入队全程持引用

- **状态**: tofix（2026-11-05 修复落树，待蓝军验收）
- **登记日期**: 2026-11-05
- **关联**: `issue_257_worker_cycle_candidate_screen_race_20261103.md`；竞争面
  `tests/coroutine/test_co_channel_select_object_handoff.al`（TSan ×8 协议）

## 根因与修复

`GcUnrefImpl` 的候选捕获（`CanBeCycleMember` 形状筛查 → `sweepGrace` 置位 →
refcount pin → 入队）原在 `fetch_sub` **之后**执行。本线程的递减已落地（rc ≥ 1
存活），但**另一线程对最后一单位引用的并发递减**可同窗进入 destroy 级联
（`CallFinalizer`/`UnrefChildSlots` 写）与 `FreeObject`/slab 复用——TSan 两形态：

1. screen 无锁读 × destroy 写（`CanBeCycleMember` × `UnrefChildSlots`）；
2. flag/pin 原子 RMW × `SlabAllocator::Free`（UAF 级，且 `fetch_add==0` 仲裁
   在槽位被复用后失效——可能给新生儿污染 flag/偷 pin）。

修复：**捕获整体移到递减之前**。此刻本线程仍持有正要释放的引用，rc ≥ 1，
对象不可能被并发释放（destroy 需 rc==0）——筛查读、flag RMW、pin、入队全部
落在安全区；递减后不再有任何 header 触碰。关键不变量保持：

- `flag⇒pin 在场` ⇒ floor 分支（`prevRc==2` + flag）时 rc 恰为本引用 + pin，
  无并发摧毁者，claim CAS 恒消耗 pin 单位；
- 捕获前置使本引用未递减 → 轮次快照保守（多读一个外部引用），条目照旧
  代际校验退役；
- `rcBefore.load()==1` 时跳过捕获 → 纯递减直达 `prevRc==1` 快速销毁路径，
  `a2d19f0e`/`fa0a2b8f` 的无环快速路径（screen=NO 无 pin 无入队）不受影响；
- 竞争双递减（本线程 + 对方各持一 ref）线性化序不变：恰一方见 `prevRc==1`。

`CanBeCycleMember` 的「残留竞争注记」改写为生命周期论证（同对象内容并发
变更仍按 SPEC 13.5 归用户，最坏延迟一拍候选资格）。

## 验证

- **TSan（本配方 docs/agents/tsan.md，macOS arm64）**：守卫
  `test_co_channel_select_object_handoff.al` ×8 **全 rc=0、零报告**
  （修复前 HEAD 4/4 rc=139、每轮 2-3 份报告）；mn_chaos / mn_sleep_churn /
  select_churn_scaled / channel_rc_churn_soak / yieldpark_wedge 五点抽测
  全 rc=0 零报告。
- release 重建（全量非 -i）后：gc+coroutine **222/222 × 2 轮**；
  **mem_suite 29/29**（pin 会计敏感区无回归）；两守卫直跑绿。
- TSan 会话 CMake 门补丁已还原（CMakeLists.txt 未入树），release 二进制已
  按规程全量恢复。

## 遗留

- tsan.md Findings #2（memdbg forensics ring 自竞争，取证仪非解释器逻辑）
  维持 open，与本单无关。
- #233 残留并行重复候选面（工单关联项）待蓝军复验时一并观察。
