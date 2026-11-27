# Issue #167: [runtime/M:N·高] 互斥锁持有者死亡后交接的 FIFO 序可抖动：parked 等待者唤醒序可越序（守卫偶发红）

- **分类**: 协程运行时：mutex 停车队列与并行调度的唤醒顺序
- **风险**: **高**（SPEC 13.13.1 承诺的严格 FIFO 顺序偶发被破坏。守卫
  `test_co_mutex_dead_owner_fifo_breadth` 以 ~0-37% 的环境相关概率偶发失败，
  是门禁稳定性的隐患。这不是本波修复引入的：三方同窗二分证实基线同样复现）
- **日期**: 2026-10-10
- **状态**: resolved（2026-11-07 审计方验收：原因归属更正为 park 序不等于 spawn 序，并对 lock.cc 做了回收加固；重写后的守卫 test_co_mutex_dead_owner_fifo_breadth.al 在 coroutine 聚焦套件 4 轮全绿）


## 现象（实测，release，默认并行运行时）

`tests/coroutine/test_co_mutex_dead_owner_fifo_breadth.al`：4 个等待者
park 在一把被占用的锁上，持有者死亡（fault）后锁按 FIFO 交接。断言捕获到的
越序形态：

```
AssertionError: strict FIFO acquisition order, got [1, 2, 4, 3]
AssertionError: strict FIFO acquisition order, got [1, 4, 3, 2]
AssertionError: strict FIFO acquisition order, got [1, 4, 2, 3]
```

`order` 列表在持锁的临界区内追加（lock → sleep(0.05) → append → unlock）。
互斥锁保证临界区互斥，所以 append 顺序就是获取顺序。观测到的形态即获取顺序
越序。

## 抖动率与环境敏感性（同窗交错采样）

| 批次 | 二进制 | 抖动 |
|---|---|---|
| x30 交错 | 基线 df6cdf25 | 0/30 |
| x50 交错 | 当前树 | 17/50 |
| x50 交错 | 基线（同批后半） | 50/50 PASS |
| x40 交错 | #163-only worktree | 15/40 |
| x40 交错 | 基线（同批） | 40/40 PASS |
| x25 三方交错 | 基线 / #163-no-reset / 当前 | **5/25 / 6/25 / 8/25** |

- 单批结果不可信：基线自身在不同批次间就从 0/40 漂移到 5/25，与负载和热态相关。
- 最后一次的三方同窗交错显示三方统计结果无法区分。这是既有竞态，不是某次改动引入的。
- 同一测试在单 worker 轮与 stress 轮全部通过（抖动只见于默认并行轮）。

## 排除记录（2026-10-10 排障过程）

- **字节码完全一致**：基线与当前树分别用 `al -c` 编译守卫，输出 diff 只有运行期
  输出行，编译产物逐字节相同。
- **零 Upvalue 指令**：守卫源码没有类，也没有闭包自由变量（`extern order` 编译为
  StoreGlobal），#163/#164 涉及的 upvalue/capture 路径在该程序中不可达。
- **COROTRACE 现场排查**：失败记录显示每次 `m.lock()` 停车者的唤醒由两类
  unblock 组成（ctx=0x0 的内部一次性唤醒，以及带 ctx 的交接唤醒），交接的
  时间顺序表面上是 FIFO。越序在列表内容层面暴露出来，要定位还需要更深入的
  事件与线程对应关系记录（现有 trace 没有线程 id 列）。
- 复现不需要任何环境变量。打开 `AL_CO_SCHED_STRESS=on` 反而使抖动率降为 1/15。

## 根因方向（建议）

- `HandleMutexMethod` 的交接路径（unlock 或持有者死亡后的 detach）把下一等待者
  EnqueueRunnable 之后，唤醒的消费顺序与 in-slice claim 的仲裁窗口之间存在
  越序可能；也可能 parked 队列本身在某条路径上被乱序摘除。
- 排查记录的缺口：COROTRACE 的 unblock 行没有线程 id，无法回答「哪个 worker 消费
  了哪个唤醒」。补上 tid 列后重跑失败场景，可以定位乱序消费点。

## 危害

- 并行运行时下，SPEC 13.13.1 承诺的严格 FIFO 顺序按概率被破坏，不可依赖。
- 守卫偶发失败会干扰门禁（本波处置 #165 期间就因此误判过一轮）。

## 复现命令

```bash
# 默认并行、多次采样（约 10-35% 概率命中，负载越高越易现）：
for i in $(seq 1 30); do output/bin/al tests/coroutine/test_co_mutex_dead_owner_fifo_breadth.al > /dev/null 2>&1 || echo "FAIL at $i"; done
```

## 看护用例

`tests/coroutine/test_co_mutex_dead_owner_fifo_breadth.al` 即本单的常驻
看护（套件三轮默认执行，出现越序即断言失败）。复现具有概率性（调度竞态），
没有确定性最小用例。修复验证以该守卫加采样统计为准（修复后连续 N 轮零
FAIL）。
