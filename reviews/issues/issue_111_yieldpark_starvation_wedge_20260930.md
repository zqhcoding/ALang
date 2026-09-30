# Issue #111 — [协程/高] #109 修复回归：yieldParked 排除饿死观察链再派发（全睡楔死，readyQueue 滞留可运行协程）

- **分类**: 协程运行时（调度回归 / 35aa2918 副作用）
- **风险**: **高**（套件随机楔死——受害者每轮漂移；蓝军全量双轮门禁被阻塞）
- **日期**: 2026-09-30
- **状态**: resolved（2026-09-30 蓝军验收通过，见 `tofix_issue_111_resolved.md`；排除规则改为所有权规则——
  refcount 区分"句柄持有→冻结"与"句柄丢弃→照常轮转"，2s 阀门 + 阻塞泵目标两类释放）

## 现象（macOS arm64 release @632ac998+，三轮全量套件三连楔死）

`bash tests/run.sh --double` 在协程类别随机测试处永久悬挂，受害者逐轮漂移：
`test_timer_heap_closure.al` → `test_result_mutual_cycle.al` → `test_channel_select_timeout_uaf.al`。
全部 standalone（四模式组合）复跑即时通过——仅套件上下文（长流程累积调度状态）触发。

**Watchdog 转储（US R2，楔死现场）**：

```
Coroutine #0 (mainCoro): State RUNNING  Call stack: (empty)
  VM Thread: Run → RunCoroUntilDone(+7720) → RunEventLoop → kevent   ← 永久泵
  （调用链：RunCoroSlice → InstLoadLocalCallMethodImm → InstCallMethodImm
    → HandleCoroMethod —— 即 .result/.wait 观察点在泵事件循环）
Coroutines in readyQueue_: 1        ← 有可运行协程滞留队列！
Worker Phases: 9 × idle-pop-wait    ← 全部 worker 闲置
```

**解读**：main 在观察点（.result）泵事件循环等待目标完成；目标协程滞留 readyQueue
永不被派发（9 个 worker 全闲、无 GC、无 safepoint）→ 全睡楔死。滞留协程疑为
`yieldParked`（#109 修复引入的标记）——被观察链应当驱动的目标若带 yieldParked，
其再派发被轮转排除误伤（assists/观察泵/worker pop 三条再派发路径至少一条被截断）。

## 复现

```bash
bash tests/run.sh --double   # 随机楔死于协程类别某一测试（30s 测试超时未生效，
                             # al 进程存活于 kevent 泵；sample/watchdog 可取证）
```

单测复现：`test_channel_select_timeout_uaf.al`（楔死现场）/
`test_result_mutual_cycle.al` / `test_timer_heap_closure.al`——standalone 均即时通过，
需套件累积上下文；建议红队以 `AL_CO_SCHED_STRESS=on` + 全量轮加速命中
（docs/agents/co_mn_debugging.md 排查手册）。

## 修复方向（供红队参考）

yieldParked 排除只应影响"main yield 后的轮转次序"（#109 的目标：不让 yield 停泊者
抢在让出者之前），不得作用于：①观察者驱动的 assist/`MnWaitForResult` 唤醒路径；
②worker 的全局队列 pop；③`CoroUnblock` 直投。三条路径中至少其一当前被排除误伤。
驗證門禁：全量双轮连跑 3 次零楔死 + 24 语料 × 6 模式矩阵。

## 关联

- #109（yieldParked 引入提交 35aa2918）
- 蓝军验收受阻项：全量套件（本单修复前无法完成）

## 复现用例（已落盘）

- **结构化守卫**：`tests/coroutine/test_yieldpark_wedge_repro.al` —— 复刻三个受害者测试的公共形状
  （yield 停泊链的 .result 观察链 20 深 × 40 轮 + 定时器闭包 + select 超时churn）。楔死命中时表现为
  挂起（runner 超时判红）；修复后四模式完整通过（已验 standalone 绿——与受害者测试一致，
  可靠触发需套件累积上下文）。
- **可靠触发**：`bash tests/run.sh --double`（协程类别随机命中，30s 测试超时未生效，
  al 进程滞留 kevent 泵；`AL_VM_WATCHDOG=on` + USR2 抓转储）。

## 蓝军验收（2026-09-30）

- 门禁：全量套件 3 连跑（27 个调度轮）零楔死；8 victim/守卫 × 4 模式 × 3 轮 = 96/96；楔死本体消除。
- **验收期新发现回归面**：冻结阀门/阻塞泵释放与观察者驱动的竞窗 → double-run 守卫 abort
  （default ~12%，修复前构建 0/30 对照）→ **立 #114 open 跟踪**。
