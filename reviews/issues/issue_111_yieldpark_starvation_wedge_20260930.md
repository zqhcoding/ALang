# Issue #111: [协程/高] #109 修复回归：yieldParked 排除规则饿死观察链的再派发（全部线程等待导致挂死，readyQueue 里仍有可运行协程）

- **分类**: 协程运行时（调度回归 / 35aa2918 副作用）
- **风险**: **高**（全量套件随机出现挂死，被卡住的用例每轮都不同；审计方全量双轮验收检查被阻塞）
- **日期**: 2026-09-30
- **状态**: resolved（2026-09-30 审计方验收通过，见 `tofix_issue_111_resolved.md`；排除规则改为按所有权判断：
  refcount 区分"句柄被持有→冻结"与"句柄已丢弃→照常轮转"两类情况，并在 2s 超时和观察者阻塞等待这两类场景释放目标）

## 现象（macOS arm64 release @632ac998+，三轮全量套件连续三次挂死）

`bash tests/run.sh --double` 在协程类别的随机测试处永久悬挂，每轮被卡住的用例都不同：
`test_timer_heap_closure.al` → `test_result_mutual_cycle.al` → `test_channel_select_timeout_uaf.al`。
这些用例单独运行（四种模式组合）都能立即通过，只有在全量套件的上下文里（前面流程累积下来的调度状态）才触发。

**Watchdog 转储（US R2，挂死时的现场输出）**：

```
Coroutine #0 (mainCoro): State RUNNING  Call stack: (empty)
  VM Thread: Run → RunCoroUntilDone(+7720) → RunEventLoop → kevent   ← 永久泵
  （调用链：RunCoroSlice → InstLoadLocalCallMethodImm → InstCallMethodImm
    → HandleCoroMethod —— 即 .result/.wait 观察点在泵事件循环）
Coroutines in readyQueue_: 1        ← 有可运行协程滞留队列！
Worker Phases: 9 × idle-pop-wait    ← 全部 worker 闲置
```

**解读**：main 线程停在观察点（.result），在事件循环里等待目标协程完成；目标协程留在
 readyQueue 中始终不被派发，9 个 worker 全部空闲，也没有 GC 或 safepoint 在运行，于是所有线程都在等待，进程挂死。
 留在队列里的协程疑为带 `yieldParked` 标记（#109 修复引入）的那一类：观察链应当驱动的目标如果带
 yieldParked，它的再派发就被轮转排除规则误伤（assists/观察泵/worker pop 三条再派发路径至少一条被截断）。

## 复现

```bash
bash tests/run.sh --double   # 随机楔死于协程类别某一测试（30s 测试超时未生效，
                             # al 进程存活于 kevent 泵；sample/watchdog 可取证）
```

单测复现：`test_channel_select_timeout_uaf.al`（挂死现场）/
`test_result_mutual_cycle.al` / `test_timer_heap_closure.al`——单独运行都能即时通过，
需要套件累积的上下文才触发；建议开发方设置 `AL_CO_SCHED_STRESS=on` 并跑完整轮套件，提高命中概率
（排查手册见 docs/agents/co_mn_debugging.md）。

## 修复方向（供开发方参考）

yieldParked 排除只应影响"main yield 后的轮转次序"（#109 的目标：不让 yield 停泊者
抢在让出者之前），不得作用于：①观察者驱动的 assist/`MnWaitForResult` 唤醒路径；
②worker 的全局队列 pop；③`CoroUnblock` 直投。三条路径中至少其一当前被排除误伤。
验收门禁：全量双轮连跑 3 次零挂死 + 24 语料 × 6 模式矩阵。

## 关联

- #109（yieldParked 引入提交 35aa2918）
- 审计方验收受阻项：全量套件（本单修复前无法完成）

## 复现用例（已写入仓库）

- **结构化守卫**：`tests/coroutine/test_yieldpark_wedge_repro.al` —— 复刻三个受影响测试的共同结构
  （yield 停泊链上的 .result 观察链 20 层 × 40 轮 + 定时器闭包 + select 超时反复创建并丢弃对象）。挂死命中时表现为
  进程不退出（runner 超时判红）；修复后四种模式全部通过（已验证单独运行通过——与受影响测试一致，
  可靠触发需要套件累积上下文）。
- **可靠触发**：`bash tests/run.sh --double`（协程类别随机命中，30s 测试超时未生效，
  al 进程停在 kevent 泵上不退出；`AL_VM_WATCHDOG=on` + USR2 抓取转储）。

## 审计方验收（2026-09-30）

- 验收检查：全量套件连跑 3 次（27 个调度轮）零挂死；8 个受影响用例与守卫用例 × 4 模式 × 3 轮 = 96/96；挂死本体已消除。
- **验收期新发现的回归**：冻结与阻塞等待两类释放路径和观察者驱动之间存在竞态窗口，两轮连跑时守卫用例 abort
  （default 模式约 12%，修复前构建 0/30 作为对照）→ **另立 #114 跟踪**。
