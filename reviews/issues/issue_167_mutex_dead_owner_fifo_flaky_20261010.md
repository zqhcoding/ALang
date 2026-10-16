# Issue #167 — [runtime/M:N·高] 互斥锁死主交接的 FIFO 序可抖动：parked 等待者唤醒序可越序（守卫偶发红）

- **分类**: 协程运行时（mutex 停车队列 × 并行调度唤醒序）
- **风险**: **高**（SPEC 13.13.1 严格 FIFO 承诺被偶发破坏；守卫
  `test_co_mutex_dead_owner_fifo_breadth` 以 ~0-37% 的环境相关概率抖红，
  门禁稳定性隐患；非本波修复引入——三方同窗二分证实基线同样复现）
- **日期**: 2026-10-10
- **状态**: tofix（2026-10-16 red 方处置：归因反转——锁的 FIFO 交接正确，越序 = park 序
  ≠ spawn 序的合法并行行为；守卫按到达序钉定重写并补 fresh-caller 不跳队检查点；
  另加固 lock()/tryLock() 的已入队等待者不走 DONE-owner 回收。处置记录与控制实验见
  `tofix_issue_167.md`，待蓝军验收）

## 现象（实测，release，默认并行运行时）

`tests/coroutine/test_co_mutex_dead_owner_fifo_breadth.al`：4 个等待者
park 在被持锁上，主死（fault）后按 FIFO 交接。断言捕获到越序形态：

```
AssertionError: strict FIFO acquisition order, got [1, 2, 4, 3]
AssertionError: strict FIFO acquisition order, got [1, 4, 3, 2]
AssertionError: strict FIFO acquisition order, got [1, 4, 2, 3]
```

`order` 列表在持锁临界区内追加（lock → sleep(0.05) → append → unlock），
互斥保证临界区互斥，故 append 序 = 获取序——观测形态即**获取序越序**。

## 抖动率与环境敏感性（同窗交错采样）

| 批次 | 二进制 | 抖动 |
|---|---|---|
| x30 交错 | 基线 df6cdf25 | 0/30 |
| x50 交错 | 当前树 | 17/50 |
| x50 交错 | 基线（同批后半） | 50/50 PASS |
| x40 交错 | #163-only worktree | 15/40 |
| x40 交错 | 基线（同批） | 40/40 PASS |
| x25 三方交错 | 基线 / #163-no-reset / 当前 | **5/25 / 6/25 / 8/25** |

- 单批结果不可信：基线自身批次间从 0/40 漂移到 5/25（负载/热态相关）。
- 最后的同窗三方交错显示三方统计不可区分——**既有竞态**，非某次改动引入。
- 单 worker 与 stress 轮中同一测试全绿（抖动只见于默认并行轮）。

## 排除记录（2026-10-10 排障过程）

- **字节码完全一致**：基线与当前树对守护卫 `al -c` 输出 diff 仅运行期
  输出行（编译产物逐字节相同）。
- **零 Upvalue 指令**：守卫源无类、无闭包自由变量（`extern order` 编译为
  StoreGlobal），#163/#164 的 upvalue/capture 路径在该程序中不可达。
- **COROTRACE 取证**：失败现场显示每次 `m.lock()` 停车者的唤醒由两类
  unblock 组成（ctx=0x0 的内部一次性唤醒与带 ctx 的交接唤醒），交接
  时间序表面 FIFO；越序在列表内容层面显形，需要更深的事件-线程对应
  取证（现有 trace 无线程 id 列）。
- 复现无需任何环境变量；`AL_CO_SCHED_STRESS=on` 反而降低抖动率（1/15）。

## 根因方向（建议）

- `HandleMutexMethod` 交接（unlock/死主 detach）把下一等待者
  EnqueueRunnable 后，唤醒的消费顺序与 in-slice claim 的仲裁窗口存在
  越序可能；或 parked 队列本身在某路径被乱序摘除。
- 取证缺口：COROTRACE unblock 行无线程 id，无法对应「哪个 worker 消费
  了哪个唤醒」——补 tid 列后重跑失败现场可定位乱序消费点。

## 危害

- SPEC 13.13.1 的严格 FIFO 承诺在并行运行时下不可依赖（概率性）。
- 守卫抖红干扰门禁（本波 #165 处置期间即误伤一轮判定）。

## 复现命令

```bash
# 默认并行、多次采样（约 10-35% 概率命中，负载越高越易现）：
for i in $(seq 1 30); do output/bin/al tests/coroutine/test_co_mutex_dead_owner_fifo_breadth.al > /dev/null 2>&1 || echo "FAIL at $i"; done
```

## 看护用例

`tests/coroutine/test_co_mutex_dead_owner_fifo_breadth.al` 即本单的常驻
看护（套件三轮默认执行，越序即断言失败）。复现具概率性（调度竞态），
无确定性最小用例——修复验证以该守卫 + 采样统计（修复后连续 N 轮零
FAIL）为准。
