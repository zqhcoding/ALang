# tofix_issue_111: yieldParked 排除规则使观察链饿死，目标不再派发（全睡楔死）

- **根因**: #109 修复（35aa2918）的排除规则是"main yield 后的那一轮 pass 跳过 yield 停泊协程"。
  当 main 在循环中反复 yield 时，每一轮 pass 都是 main-yield 后的 pass，排除因此变成永久排除，
  yield 停泊协程彻底退出轮转。套件累积调度状态下，观察链（.result 链 20 深 × 40 轮）所依赖的
  某个 yield 停泊目标被排除后永不再派发：观察者（main）在 HandleCoroMethod 泵事件循环永久等待，
  目标停留在 readyQueue_ 中，9 个 worker 全部空闲。这就是全睡楔死（watchdog 转储与审计方三个受害者
  用例 test_timer_heap_closure / test_result_mutual_cycle / test_channel_select_timeout_uaf 逐轮漂移一致）。
- **修复（c094e749）**: 弃用按 pass 的排除，改为所有权规则：readyQueue_ 恰好持有协程的 1 个引用。
  - `refcount == 1`（用户句柄已全部丢弃）：这是 fire-and-forget 工作者（进度依赖轮转）或废弃协程
    （只能跑完才可回收），照常轮转（保持旧语义，mem_coro_abandon 的回收契约成立）；
  - `refcount >= 2`（句柄仍被持有）：冻结，由观察者决定何时驱动。parked-at-yield 观察
    （"suspended"）在所有平台、所有 stress 抢压下确定性成立（#109 固化的测试语义保留）；
  - 两类释放防护，防止楔死与泄漏：泵目标处于 BLOCKED（轮转是唯一推进源，如 waitGroup worker）时
    立即派发；`kYieldParkFreezeMs`（2s）阀门释放"持有但永不观察"的句柄。
- **验证**（macOS arm64 release，c094e749）:
  - 单轮全量套件（tests/run.sh，用户裁定此后单轮验证）：主套件 1057/1057、stress 轮 1043/1043、
    SPEC 379/379、ut 207/207、cache 与 bytecode-dump 全 PASS，零楔死（修复前同样形态三连楔死）。
  - 24 语料 × 6 模式矩阵：143/144。唯一失败 test_audit_states[stress] 复跑 5/5 绿，属 audit 类
    用例在 stress 下的抖动，不是回归。
  - 协程类目 119 测试 × 4 模式：476 次运行中 2 例偶发失败（result_mutual_cycle[parallel] /
    native_yield_race[stress]），复跑全绿，其余全过。
  - `tests/gc/mem_suite` 29/29（coro_abandon 的回收契约经 refcount 规则成立）。
  - 固定旧行为的守卫：test_co_block（#109）、test_yieldpark_wedge_repro、state_matrix、waitgroup、
    timer 的三个用例 × 4 模式全绿。
- **状态**: resolved（2026-09-30 审计方验收通过：验证 3 连跑零楔死、victim 96/96；残留 #114 跟踪）

## 审计方验收（2026-09-30，macOS arm64 release，c25c3d10）

- 验证：全量套件 3 连跑（每轮主 1055、单 worker 1041、stress 209，含 SPEC/ut/mem_suite/cache/
  bytecode-dump）零楔死全绿；8 个 victim/守卫测试 × 4 模式 × 3 轮 = 96/96。
- 楔死本体（所有协程都在睡、事件循环停在 kevent 上）消除，watchdog 不再出现 readyQueue_ 有积压而
  worker 全闲的形态。
- 验收期新发现的回归：double-run 守卫 abort（default 形态约 12%，parent 0/30 对照），已立 #114 open。
- **状态: resolved（残留 #114 跟踪）**
