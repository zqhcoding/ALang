# Issue #126 — [协程/记账] DONE 收尾记账缺口：stdin 注册表不清除、assist 完成不唤醒 waiter、单线程清扫缺 StdoutTeardown

- **分类**: 协程运行时（完成路径记账一致性）
- **风险**: **高**（stdin 悬空条目 UAF / 观察者永挂 / stdout 写者死亡楔死调度器）
- **日期**: 2026-10-03
- **状态**: resolved（2026-10-10 蓝军验收通过（守卫 ×3 模式 + 全量套件绿）；原记录：修复 `36bf54b1`：统一 FinishCoro 记账 + cancel 注入 teardown 清单，stdin/stdout/resultWait/park 状态全路径清账；守护 test_co_stdin_cancel_parked(_child) ×3 轮绿）

## 现象

### A. cancel 的 stdin reader 留悬空注册表条目（UAF / 唤醒被窃）

4 个 stdin park 点（readLine/input/readRaw/>:input，vm.cc:11304/11949/12141/15080）
只 push `stdinBlockedCoros_`；cancel 注入列表（20823-20841）与 FinishCoro/单线程清扫
均无 stdin erase。cancel 后句柄释放 → 帧 RC 释放 → 下一次 feedInput/StdinReadyCallback
对已释放内存 CoroUnblock（或击中槽位复用的无辜协程，窃走/污染唤醒）。
stress 下红（投递完整性破坏）：

```
assert(out.find("PASS: stdin cancel registry clean") >= 0) 失败（子进程 line-N 丢失/错配）
```

### B. assist 循环驱动目标至 DONE 不做任何记账

worker assist loop（vm.cc:22530-22547）把目标跑完后：其他 resultWaiters 永不唤醒
（MnParkForResult 无定时器 → 永挂）、调度器 spawn 引用泄漏、未观察故障计数跳过。
stress 红：

```
test_co_mn_assist_complete_wakes_waiters.al: TimeoutError: wait timed out  （rb = b.wait(5000)）
```

对比：worker pop 路径经 `FinishCoro`（7725）完成全部记账；单线程清扫只做部分。

### C. 单线程 DONE 清扫缺 StdoutTeardown；FinishCoro 不 detach 原语 waiter

- legacy 清扫（22657-22668/22905-22915）无 `StdoutTeardown`（并行侧有）：
  cancel 的满缓冲 stdout 写者死亡后 level-triggered watch 挂起、stdoutLock 永不归还
- `FinishCoro` 不调用 Channel/Mutex/Wg waiter detach：死帧 waiter 条目残留，
  channel handoff 对死接收者"成功"投递（值静默丢失 + pin 泄漏）
- waiter 唤醒契约分裂：FinishCoro 用 `CoroUnblock(waiter, nullptr)`（上下文匹配，
  携带外层 native ctx 的 waiter 被拒 → 永挂），WakeResultWaiters 用直接 CAS

## 修复方向

DONE 记账收敛为单一 helper（worker FinishCoro / 两处 legacy 清扫 / assist 完成四处共用）：
select/wg/stdout teardown + stdin erase + 原语 waiter detach + resultWaiter 直接 CAS 唤醒
+ 未观察计数 + retainedClosure 释放 + GcUnref；cancel 注入列表补 stdin/stdout/result-wait。

## 复现

```bash
AL_CO_SCHED_STRESS=on output/bin/al tests/coroutine/test_co_stdin_cancel_parked.al     # 红
AL_CO_SCHED_STRESS=on output/bin/al tests/coroutine/test_co_mn_assist_complete_wakes_waiters.al
```

## 关联

- `test_co_stdin_cancel_parked.al`（+ child）stress 红；`test_co_mn_assist_complete_wakes_waiters.al` stress 红
