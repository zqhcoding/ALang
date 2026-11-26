# Issue #126 — [协程/记账] DONE 收尾记账缺口：stdin 注册表不清除、assist 完成不唤醒 waiter、单线程清扫缺 StdoutTeardown

- **分类**: 协程运行时（完成路径记账一致性）
- **风险**: **高**。stdin 悬空条目会造成 UAF（use-after-free，释放后使用），观察者协程会永久挂起，stdout 写者死亡会楔死调度器
- **日期**: 2026-10-03
- **状态**: resolved（2026-10-10 蓝军验收通过（守卫 ×3 模式 + 全量套件绿）。原记录：修复 `36bf54b1`：统一 FinishCoro 记账，cancel 注入 teardown 清单，stdin/stdout/resultWait/park 状态在全部路径清理完毕；守护 test_co_stdin_cancel_parked(_child) ×3 轮绿）

## 现象

### A. cancel 的 stdin reader 留悬空注册表条目（UAF / 唤醒被窃）

4 个 stdin park 点（readLine/input/readRaw/>:input，vm.cc:11304/11949/12141/15080）
只 push `stdinBlockedCoros_`；cancel 注入列表（20823-20841）与 FinishCoro/单线程清扫
都没有做 stdin erase。cancel 后句柄释放 → 帧 RC 释放 → 下一次 feedInput/StdinReadyCallback
会对已释放内存 CoroUnblock（或者打到槽位复用后的无关协程，窃取或污染其唤醒）。
以下 stress 场景为红（投递完整性被破坏）：

```
assert(out.find("PASS: stdin cancel registry clean") >= 0) 失败（子进程 line-N 丢失/错配）
```

### B. assist 循环驱动目标至 DONE 不做任何记账

worker assist loop（vm.cc:22530-22547）把目标跑完后：其他 resultWaiters 永远不会被唤醒
（MnParkForResult 没有定时器 → 永久挂起），调度器 spawn 引用泄漏，未观察故障计数被跳过。
以下 stress 场景为红：

```
test_co_mn_assist_complete_wakes_waiters.al: TimeoutError: wait timed out  （rb = b.wait(5000)）
```

对比：worker pop 路径经过 `FinishCoro`（7725）完成全部记账；单线程清扫只完成一部分。

### C. 单线程 DONE 清扫缺 StdoutTeardown；FinishCoro 不 detach 原语 waiter

- legacy 清扫（22657-22668/22905-22915）没有 `StdoutTeardown`（并行侧有）：
  cancel 的满缓冲 stdout 写者死亡后，level-triggered watch 一直挂起，stdoutLock 永不归还
- `FinishCoro` 不调用 Channel/Mutex/Wg waiter detach：已死协程的 waiter 条目残留，
  channel handoff 对死接收者"成功"投递（值被静默丢弃，pin 泄漏）
- waiter 唤醒契约不统一：FinishCoro 用 `CoroUnblock(waiter, nullptr)`（要求上下文匹配，
  携带外层 native ctx 的 waiter 会被拒绝 → 永久挂起），WakeResultWaiters 用直接 CAS

## 修复方向

DONE 的收尾记账收敛为单一 helper，供 worker FinishCoro、两处 legacy 清扫、assist 完成这四处共用：
select/wg/stdout teardown、stdin erase、原语 waiter detach、resultWaiter 直接 CAS
唤醒、未观察计数、retainedClosure 释放、GcUnref；cancel 注入列表补上 stdin/stdout/result-wait。

## 复现

```bash
AL_CO_SCHED_STRESS=on output/bin/al tests/coroutine/test_co_stdin_cancel_parked.al     # 红
AL_CO_SCHED_STRESS=on output/bin/al tests/coroutine/test_co_mn_assist_complete_wakes_waiters.al
```

## 关联

- `test_co_stdin_cancel_parked.al`（+ child）stress 下为红；`test_co_mn_assist_complete_wakes_waiters.al` stress 下为红
